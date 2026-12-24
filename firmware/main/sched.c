#include "sched.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "board.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "feeds.h"
#include "fetch.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "ical.h"
#include "net.h"
#include "picture.h"
#include "prefs.h"
#include "screens.h"
#include "settings.h"
#include "tz.h"

static const char *TAG = "sched";
#define BUF (2048 * 1024)  // the biggest thing fetched is a calendar
#define ESPN "https://site.api.espn.com/apis/site/v2/sports/soccer/"
#define HOLIDAYS "https://calendar.google.com/calendar/ical/en.%s%%23holiday%%40group.v.calendar.google.com/public/basic.ics"

enum { J_PLACE, J_TEAM, J_WEATHER, J_FIXTURES, J_RESULTS, J_BOARD, J_TABLE, J_HOLIDAYS, J_CALENDAR, J_PLANES, J_N };
static const char *const NAME[J_N] = {"place", "team", "weather", "fixtures", "results", "board", "table", "holidays", "calendar", "planes"};

static model_t W;                     // what we know so far; only this task (and sched_feed) writes it
static SemaphoreHandle_t s_lock;      // around W
static char *s_buf;
static struct { int64_t due, ok; int fails, code; } J[J_N];
static TaskHandle_t s_task;
static char s_league[24];             // where the next game is played
static feed_route_t s_route;
static double s_plat = NAN, s_plon = NAN;
static bool s_backup_planes, s_feeding;
static int64_t s_told;                // start of the event we last reminded you about
static int s_era;                     // goes up when you change what is asked for: what's still coming in is for the old one
#define NOWHERE 999999
static int s_east = NOWHERE;          // seconds east of UTC where the weather is from

static int64_t up(void) { return esp_timer_get_time() / 1000000; }
static int64_t utc(void) { return time(NULL); }
static bool clock_ok(void) { return utc() > 1700000000; }
static const char *zone(void) {
    static char own[24];
    const char *z = tz_posix(g_set.tz);
    if (z || s_east == NOWHERE) return z ? z : "UTC0";
    int a = abs(s_east) / 60;            // not in the list: as far from UTC as the weather service says it is today
    snprintf(own, sizeof(own), "LOC%s%d:%02d", s_east > 0 ? "-" : "", a / 60, a % 60);
    return own;
}
static int64_t midnight(void) {
    int64_t wall = utc() + W.tz_offset;
    return tz_to_utc(wall - wall % 86400, zone());
}

// Google's public holiday calendar for where you are; NULL when there's none we know.
static const char *holidays(void) {
    static const struct { const char *zone, *country; } H[] = {
        {"Europe/Dublin", "irish"}, {"Europe/London", "uk"}, {"Europe/Belfast", "uk"}, {"Europe/Paris", "french"}, {"Europe/Berlin", "german"},
        {"Europe/Madrid", "spain"}, {"Europe/Rome", "italian"}, {"Europe/Amsterdam", "dutch"}, {"Europe/Lisbon", "portuguese"}, {"Europe/Warsaw", "polish"},
        {"Asia/Kolkata", "indian"}, {"Asia/Calcutta", "indian"}, {"Asia/Tokyo", "japanese"}, {"Asia/Singapore", "singapore"},
        {"Australia/Sydney", "australian"}, {"Australia/Melbourne", "australian"}, {"Pacific/Auckland", "new_zealand"}, {"America/Sao_Paulo", "brazilian"},
        {"America/Toronto", "canadian"}, {"America/New_York", "usa"}, {"America/Chicago", "usa"}, {"America/Denver", "usa"}, {"America/Phoenix", "usa"}, {"America/Los_Angeles", "usa"},
    };
    for (size_t i = 0; i < sizeof(H) / sizeof(H[0]); i++)
        if (!strcmp(H[i].zone, g_set.tz)) return H[i].country;
    return NULL;
}

static volatile bool s_time_came;
static void on_time(struct timeval *tv) { s_time_came = true; }  // runs on the network task: keep it tiny
static void keep_time(void) {
    static bool first = true;
    s_time_came = false;
    board_rtc_set(utc());
    ESP_LOGI(TAG, "clock set from the internet");
    if (first) J[J_HOLIDAYS].due = J[J_CALENDAR].due = 0;  // the date may have been wrong until now
    first = false;
}

static void escape(const char *in, char *out, size_t n) {  // for a web address
    size_t k = 0;
    for (; *in && k + 4 < n; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("-_.~", c)) out[k++] = (char)c;
        else k += snprintf(out + k, n - k, "%%%02X", c);
    }
    out[k] = 0;
}

static bool my_game_near(void) {  // on now, or starting within 15 minutes, or it should have started
    const match_t *m = W.fb_match.valid ? &W.fb_match : &W.fb_next;
    if (!m->valid || !strcmp(m->state, "post")) return false;
    int64_t d = m->start - utc();
    return !strcmp(m->state, "in") || (d < 900 && d > -3 * 3600);
}

// Where job j gets its data; false when there's nothing to do for it now.
static bool address(int j, char *u, size_t n) {
    double lat = g_set.lat_e4 / 1e4, lon = g_set.lon_e4 / 1e4;
    char e[130];
    switch (j) {
        case J_PLACE:
            if (g_set.place_ok) return false;
            escape(g_set.town, e, sizeof(e));
            return snprintf(u, n, "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=1", e), g_set.town[0];
        case J_TEAM:
            if (g_set.team_id[0]) return false;
            escape(g_set.team, e, sizeof(e));
            return snprintf(u, n, "https://site.web.api.espn.com/apis/common/v3/search?query=%s&type=team&limit=10", e), g_set.team[0];
        case J_WEATHER:
            return snprintf(u, n, "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                "&current=temperature_2m,apparent_temperature,weather_code,wind_speed_10m,is_day&hourly=precipitation_probability&forecast_hours=6"
                "&daily=sunrise,sunset,temperature_2m_max,temperature_2m_min,weather_code,precipitation_probability_max&forecast_days=4&timezone=auto", lat, lon), g_set.place_ok;
        case J_FIXTURES: return snprintf(u, n, ESPN "all/teams/%s/schedule?fixture=true", g_set.team_id), g_set.team_id[0];
        case J_RESULTS: return snprintf(u, n, ESPN "all/teams/%s/schedule", g_set.team_id), g_set.team_id[0];
        case J_BOARD: return snprintf(u, n, ESPN "%s/scoreboard", s_league[0] ? s_league : g_set.team_league), g_set.team_id[0] && (s_league[0] || g_set.team_league[0]);
        case J_TABLE: return snprintf(u, n, "https://site.api.espn.com/apis/v2/sports/soccer/%s/standings", g_set.team_league), g_set.team_league[0];
        case J_HOLIDAYS: return g_prefs.holidays && clock_ok() && holidays() && snprintf(u, n, HOLIDAYS, holidays()) > 0;
        case J_CALENDAR: return snprintf(u, n, "%s", g_set.ics), clock_ok() && g_set.ics[0];
        case J_PLANES:
            return snprintf(u, n, s_backup_planes ? "https://api.adsb.lol/v2/point/%.4f/%.4f/%d" : "https://opendata.adsb.fi/api/v3/lat/%.4f/lon/%.4f/dist/%d", lat, lon, (int)g_prefs.radius), g_set.place_ok;
    }
    return false;
}

static int every(int j) {  // seconds until it's worth asking again
    switch (j) {
        case J_WEATHER: return 600;
        case J_FIXTURES: case J_RESULTS: return 1800;
        case J_BOARD: return my_game_near() ? 30 : 600;
        case J_TABLE: return W.fb_match.valid ? 1800 : 3 * 3600;
        case J_HOLIDAYS: return 86400;
        case J_CALENDAR: return 600;
        case J_PLANES: return app_screen() == S_PLANES ? 20 : 180;
        default: return 3600;
    }
}

static void goals(const match_t *a, const match_t *b) {
    if (!a->valid || !b->valid || strcmp(a->home_id, b->home_id) || a->start != b->start || a->home_score < 0) return;
    int h = b->home_score - a->home_score, w = b->away_score - a->away_score;
    if (h <= 0 && w <= 0) return;
    bool mine = (h > 0) == !strcmp(b->home_id, g_set.team_id);
    if (mine ? !g_prefs.pop_goal : !g_prefs.pop_against) return;
    char t[48], s[96];
    snprintf(t, sizeof(t), "GOAL! %s", h > 0 ? b->home_name : b->away_name);
    snprintf(s, sizeof(s), "%s %d - %d %s", b->home_name, b->home_score, b->away_score, b->away_name);
    app_banner(mine ? "goal" : "goal_against", t, s);
}

static bool take(int j, char *text) {  // with s_lock held
    static ical_event_t ev[8];
    switch (j) {
        case J_PLACE: {
            feed_place_t p;
            if (!feed_place(text, &p)) return false;
            g_set.lat_e4 = lround(p.lat * 1e4), g_set.lon_e4 = lround(p.lon * 1e4);
            snprintf(g_set.tz, sizeof(g_set.tz), "%s", p.tz);
            g_set.place_ok = true;
            settings_save();
            J[J_WEATHER].due = J[J_PLANES].due = J[J_HOLIDAYS].due = 0;
            return true;
        }
        case J_TEAM: {
            feed_team_t t;
            if (!feed_team(text, g_set.team, &t)) return false;
            snprintf(g_set.team_id, sizeof(g_set.team_id), "%s", t.id);
            snprintf(g_set.team_league, sizeof(g_set.team_league), "%s", t.league);
            snprintf(g_set.team_name, sizeof(g_set.team_name), "%s", t.name);
            settings_save();
            for (int k = J_FIXTURES; k <= J_TABLE; k++) J[k].due = 0;
            return true;
        }
        case J_WEATHER: {
            char z[40];
            if (!feed_weather(text, &W, z, sizeof(z))) return false;
            if (z[0] && strcmp(z, g_set.tz)) {
                snprintf(g_set.tz, sizeof(g_set.tz), "%s", z);
                settings_save();
            }
            if (W.tz_offset != s_east) {
                bool listed = tz_posix(g_set.tz);
                s_east = W.tz_offset;
                if (!listed) J[J_CALENDAR].due = J[J_HOLIDAYS].due = 0;   // their times were for another clock
            }
            return true;
        }
        case J_FIXTURES: {
            char was[24];
            snprintf(was, sizeof(was), "%s", s_league);
            if (!feed_fixtures(text, false, &W, s_league, sizeof(s_league))) return false;
            if (strcmp(was, s_league)) J[J_BOARD].due = 0;
            return W.fb_ok = true;
        }
        case J_RESULTS: return feed_fixtures(text, true, &W, NULL, 0) && (W.fb_ok = true);
        case J_BOARD: {
            match_t was = W.fb_match;
            if (!feed_scoreboard(text, g_set.team_id, utc(), W.tz_offset, &W)) return false;
            goals(&was, &W.fb_match);
            if (was.valid && !strcmp(was.state, "in") && strcmp(W.fb_match.state, "in"))  // just finished
                J[J_RESULTS].due = J[J_TABLE].due = J[J_FIXTURES].due = up() + 60;
            return true;
        }
        case J_TABLE: return feed_table(text, g_set.team_id, &W);
        case J_HOLIDAYS: {
            if (!strstr(text, "BEGIN:VCALENDAR")) return false;
            int n = ical_expand(text, midnight(), midnight() + 120 * 86400LL, zone(), ev, 8);
            W.n_holidays = 0;
            for (int i = 0; i < n && W.n_holidays < 3; i++) {
                snprintf(W.holidays[W.n_holidays].title, sizeof(W.holidays[0].title), "%.39s", ev[i].title);
                W.holidays[W.n_holidays++].start = ev[i].start;
            }
            return true;
        }
        case J_CALENDAR: {
            if (!strstr(text, "BEGIN:VCALENDAR")) return false;
            int n = ical_expand(text, utc(), midnight() + 7 * 86400LL, zone(), ev, 6);
            for (int i = 0; i < n; i++) {
                snprintf(W.events[i].title, sizeof(W.events[0].title), "%s", ev[i].title);
                snprintf(W.events[i].location, sizeof(W.events[0].location), "%s", ev[i].location);
                W.events[i].start = ev[i].start, W.events[i].end = ev[i].end, W.events[i].all_day = ev[i].all_day;
            }
            W.n_events = n;
            return true;
        }
        case J_PLANES: {
            if (!feed_planes(text, &W, &s_plat, &s_plon)) return false;
            W.pl_radius = (int)g_prefs.radius;
            snprintf(W.pl_source, sizeof(W.pl_source), "%s", s_backup_planes ? "adsb.lol" : "adsb.fi");
            feed_apply_route(&W, &s_route, s_plat, s_plon);
            return true;
        }
    }
    return false;
}

static void publish(void) {
    W.tz_offset = clock_ok() ? tz_offset(utc(), zone()) : W.tz_offset;
    W.cal_configured = g_set.ics[0], W.holidays_on = g_prefs.holidays && holidays();
    W.cal_failed = g_set.ics[0] && !J[J_CALENDAR].ok && J[J_CALENDAR].fails > 1;
    bool lost_town = !g_set.place_ok && J[J_PLACE].code == 200, lost_team = !g_set.team_id[0] && J[J_TEAM].code == 200;
    snprintf(W.place_note, sizeof(W.place_note), "%s", lost_town ? "Couldn't find that town. Hold the screen to change it." : "");
    snprintf(W.fb_note, sizeof(W.fb_note), "%s", !g_set.team[0] ? "Hold the screen to choose one." : lost_team ? "Couldn't find that team. Hold the screen to change it." : "");
    app_feeds(&W);
}

static void route(void) {  // who flies where: asked once per callsign
    char cs[12], u[80];
    snprintf(cs, sizeof(cs), "%s", W.pl_near.callsign);
    if (!cs[0] || !strcmp(cs, s_route.callsign) || strspn(cs, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != strlen(cs)) return;
    snprintf(u, sizeof(u), "https://api.adsbdb.com/v0/callsign/%s", cs);
    int code = fetch_https(u, s_buf, BUF, NULL);
    if (code != 200 && code != 404) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memset(&s_route, 0, sizeof(s_route));
    if (code == 200) feed_route(s_buf, &s_route);
    snprintf(s_route.callsign, sizeof(s_route.callsign), "%s", cs);
    feed_apply_route(&W, &s_route, s_plat, s_plon);
    publish();
    xSemaphoreGive(s_lock);
}

static void job(int j) {
    char u[560];
    if (!address(j, u, sizeof(u))) {
        J[j].due = up() + 5;  // waiting for something else (the town, the clock)
        return;
    }
    int era = s_era, len = 0, code = fetch_https(u, s_buf, BUF, &len);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (era != s_era) {                 // you changed it meanwhile: ask again for the new one
        J[j].due = 0;
        xSemaphoreGive(s_lock);
        return;
    }
    bool ok = code == 200 && take(j, s_buf);
    J[j].code = code;
    if (ok) {
        J[j].fails = 0, J[j].ok = up(), J[j].due = up() + every(j);
        publish();
    } else {
        int wait = 15 << (J[j].fails < 6 ? J[j].fails : 6);  // 15 s, 30 s, ... 16 minutes
        if (code == 429 && wait < 600) wait = 600;
        J[j].fails++, J[j].due = up() + wait;
        if (j == J_PLANES) s_backup_planes = !s_backup_planes;
        if (j == J_PLACE || j == J_TEAM || j == J_CALENDAR) publish();
        ESP_LOGW(TAG, "%s failed (%d, %d bytes); again in %d s", NAME[j], code, len, wait);
    }
    xSemaphoreGive(s_lock);
    if (ok && j == J_PLANES) route();
}

// -- pictures -----------------------------------------------------------------------
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static char s_art[400];               // the cover to fetch, "" when there's nothing to do
static int s_art_tries;
static int64_t s_art_due;
static struct { char id[12]; int64_t due; int tries; } s_crest[CRESTS];  // the same places as in screens.c
static uint32_t *s_pic;               // room for one finished picture

uint32_t sched_art(const char *url) {  // called by the Google Home task
    uint32_t h = 2166136261u;
    for (const char *p = url; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    static uint32_t last;
    if (!url[0] || strlen(url) >= sizeof(s_art)) return 0;
    if (h == last) return h;
    last = h;
    taskENTER_CRITICAL(&s_mux);
    strcpy(s_art, url);
    s_art_tries = 0, s_art_due = 0;
    taskEXIT_CRITICAL(&s_mux);
    if (s_task) xTaskNotifyGive(s_task);
    return h;
}

static void art(void) {
    static char u[sizeof(s_art)];
    if (!s_art[0] || s_art_due > up() || !net_online()) return;
    taskENTER_CRITICAL(&s_mux);
    strcpy(u, s_art);
    taskEXIT_CRITICAL(&s_mux);
    int len = 0, code = fetch_https(u, s_buf, BUF, &len);
    pic_t p;
    bool ok = code == 200 && pic_open((uint8_t *)s_buf, len, ART, &p);
    if (ok) {
        uint32_t h = 2166136261u;
        for (const char *c = u; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
        pic_square(&p, ART, s_pic);
        pic_close(&p);
        app_art(h, s_pic, pic_tint(s_pic, ART));
    } else ESP_LOGW(TAG, "cover failed (%d, %d bytes)", code, len);
    taskENTER_CRITICAL(&s_mux);
    if (!strcmp(u, s_art)) {  // else another song started meanwhile
        if (ok || ++s_art_tries >= 4) s_art[0] = 0;
        else s_art_due = up() + 5 * s_art_tries;
    }
    taskEXIT_CRITICAL(&s_mux);
}

static bool crest(void) {  // fetch one crest we need but don't have; false when there's nothing to do
    const char *want[6 + 5];
    int n = 0;
    const match_t *m[] = {&W.fb_match, &W.fb_next, &W.fb_last};
    for (int i = 0; i < 3; i++)
        if (m[i]->valid) want[n++] = m[i]->home_id, want[n++] = m[i]->away_id;
    for (int i = 0; i < W.fb_table_n; i++) want[n++] = W.fb_table[i].id;
    for (int i = 0; i < n; i++) {
        const char *id = want[i];
        if (!id[0] || strspn(id, "0123456789") != strlen(id)) continue;
        int at = -1, spare = -1;
        for (int k = 0; k < CRESTS; k++) {
            if (!strcmp(s_crest[k].id, id)) at = k;
            bool used = false;
            for (int q = 0; q < n; q++) used |= !strcmp(s_crest[k].id, want[q]);
            if (!used) spare = k;
        }
        if (at < 0) {
            if (spare < 0) continue;
            at = spare;
            memset(&s_crest[at], 0, sizeof(s_crest[at]));
            snprintf(s_crest[at].id, sizeof(s_crest[at].id), "%s", id);
        }
        if (s_crest[at].due > up()) continue;
        char u[120];
        snprintf(u, sizeof(u), "https://a.espncdn.com/combiner/i?img=/i/teamlogos/soccer/500/%s.png&w=%d&h=%d", s_crest[at].id, CREST * 2, CREST * 2);
        int len = 0, code = fetch_https(u, s_buf, BUF, &len);
        pic_t p;
        if (code == 200 && pic_open((uint8_t *)s_buf, len, CREST, &p)) {
            pic_square(&p, CREST, s_pic);
            pic_square(&p, CREST_S, s_pic + CREST * CREST);
            pic_close(&p);
            app_crest(at, s_crest[at].id, s_pic, s_pic + CREST * CREST);
            s_crest[at].due = INT64_MAX;
        } else {
            s_crest[at].due = up() + (code == 404 || code == 200 ? 86400 : 60 << (s_crest[at].tries < 5 ? s_crest[at].tries++ : 5));
            ESP_LOGW(TAG, "crest failed (%d, %d bytes)", code, len);
        }
        return true;
    }
    return false;
}

static void remind(void) {
    if (!clock_ok()) return;
    for (int i = 0; i < W.n_events; i++) {
        int64_t d = W.events[i].start - utc();
        if (W.events[i].all_day || d <= 0 || d > g_prefs.remind_min * 60 || W.events[i].start <= s_told) continue;
        s_told = W.events[i].start;
        app_event(s_told);
    }
}

static void task(void *arg) {
    int64_t minute = 0;
    bool sntp = false, planes = false;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
        if (utc() / 60 != minute && !s_feeding) {  // clocks may have changed, events may have started
            minute = utc() / 60;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            publish();
            remind();
            xSemaphoreGive(s_lock);
        }
        if (s_time_came) keep_time();
        if (!net_online()) continue;
        if (!sntp) {
            esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            c.sync_cb = on_time;
            sntp = esp_netif_sntp_init(&c) == ESP_OK;
        }
        bool look = app_screen() == S_PLANES;
        if (look && !planes && J[J_PLANES].ok + 20 < up() && !J[J_PLANES].fails) J[J_PLANES].due = 0;  // just opened that screen
        planes = look;
        if (my_game_near() && J[J_BOARD].due > up() + 30 && !J[J_BOARD].fails) J[J_BOARD].due = up() + 30;
        for (int j = 0; j < J_N && net_online(); j++)
            if (art(), J[j].due <= up()) job(j);
        art();
        while (net_online() && crest()) art();
    }
}

bool sched_calendar(const char *link) {
    if (strlen(link) >= sizeof(g_set.ics)) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strcpy(g_set.ics, link);
    s_era++, settings_touch();
    memset(&J[J_CALENDAR], 0, sizeof(J[0]));
    W.n_events = 0;
    publish();
    xSemaphoreGive(s_lock);
    sched_online();
    return true;
}

bool sched_town(const char *town) {
    if (!town[0] || strlen(town) >= sizeof(g_set.town)) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strcpy(g_set.town, town);
    g_set.place_ok = false, s_east = NOWHERE;
    s_era++, settings_touch();
    memset(&J[J_PLACE], 0, sizeof(J[0])), memset(&J[J_WEATHER], 0, sizeof(J[0])), memset(&J[J_PLANES], 0, sizeof(J[0])), memset(&J[J_HOLIDAYS], 0, sizeof(J[0]));
    W.weather_ok = W.pl_ok = W.pl_near.valid = false, W.pl_n = W.pl_count = W.n_holidays = 0;
    publish();
    xSemaphoreGive(s_lock);
    sched_online();
    return true;
}

bool sched_team(const char *team) {
    if (strlen(team) >= sizeof(g_set.team)) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strcpy(g_set.team, team);
    g_set.team_id[0] = g_set.team_name[0] = g_set.team_league[0] = s_league[0] = 0;
    s_era++, settings_touch();
    for (int j = J_TEAM; j <= J_TABLE; j++)
        if (j != J_WEATHER) memset(&J[j], 0, sizeof(J[0]));
    W.fb_ok = W.fb_live = W.fb_match.valid = W.fb_next.valid = W.fb_last.valid = false, W.fb_n = W.fb_table_n = 0;
    publish();
    xSemaphoreGive(s_lock);
    sched_online();
    return true;
}

void sched_prefs(void) {               // how far to look for planes, holidays or not
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_era++, J[J_PLANES].due = J[J_HOLIDAYS].due = 0;
    if (!g_prefs.holidays) W.n_holidays = 0;
    publish();
    xSemaphoreGive(s_lock);
    sched_online();
}

static void *big(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

void sched_start(void) {
    cJSON_Hooks h = {.malloc_fn = big, .free_fn = free};
    cJSON_InitHooks(&h);
    s_lock = xSemaphoreCreateMutex();
    s_buf = big(BUF);
    s_pic = big(ART * ART * 4);
    assert(s_buf && s_pic);
    W.tz_offset = clock_ok() ? tz_offset(utc(), zone()) : 0;
    xTaskCreatePinnedToCore(task, "sched", 10 * 1024, NULL, 3, &s_task, 0);
}

void sched_online(void) {
    if (s_task) xTaskNotifyGive(s_task);
}

void sched_feed(const char *kind, char *text) {
    s_feeding = true;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int j = 0; j < J_N; j++)
        if (!strcmp(kind, NAME[j])) {
            bool ok = take(j, text);
            publish();
            printf("FEED %s %s\n", kind, ok ? "ok" : "failed");
        }
    xSemaphoreGive(s_lock);
    s_feeding = false;
}

int sched_report(char *out, int n) {
    int k = 0;
    for (int j = 0; j < J_N && k < n; j++)
        k += snprintf(out + k, n - k, "%s:%d/%s%lld ", NAME[j], J[j].code, J[j].ok ? "ok-" : "never", J[j].ok ? (long long)(up() - J[j].ok) : 0);
    return k;
}
