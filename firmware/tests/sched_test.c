// Runs the real scheduler (main/sched.c) through a simulated 30 hours in a second:
// first start, a match with goals, a calendar reminder, an outage, a rate limit.
#define _DARWIN_C_SOURCE
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static long fake_time(void);
#define time(x) fake_time()
#include "../main/sched.c"
#undef time

int64_t shim_us;
int shim_verbose;
settings_t g_set = {.town = "Dublin", .team = "Barcelona"};
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

#define T0 1799225400LL  // 6 Jan 2027, 08:50 in Dublin
#define KICK (T0 + 11 * 3600 + 600)
static int64_t s_end;
static jmp_buf s_out;
static bool s_online, s_clock;
static int s_scr, s_saved, s_rtc, s_count[J_N], s_429;
static int64_t s_dead0, s_dead1;  // the weather service is down between these
static struct { char kind[20], title[48], body[96]; int64_t t; } s_b[20];
static int s_nb;
static model_t s_seen;

static int64_t now_s(void) { return T0 + shim_us / 1000000; }
static long fake_time(void) { return s_clock ? now_s() : 100; }
static void hours(double h) { s_end = shim_us + (int64_t)(h * 3600e6); if (!setjmp(s_out)) task(NULL); }
void shim_wait(unsigned ms) { shim_us += ms * 1000LL; if (shim_us >= s_end) longjmp(s_out, 1); }
bool net_online(void) { return s_online; }
bool settings_save(void) { s_saved++; return true; }
void settings_touch(void) { s_saved++; }
bool board_rtc_set(int64_t t) { s_rtc++; return t > 0; }
int app_screen(void) { return s_scr; }
void app_feeds(const model_t *m) { s_seen = *m; }
static int s_covers, s_crests_got, s_pic_asked;
static uint32_t s_cover_id;
void app_art(uint32_t id, const uint32_t *px, uint32_t tint) { CHECK(px[0] >> 24 == 255 && tint); s_covers++, s_cover_id = id; }
void app_crest(int slot, const char *id, const uint32_t *l, const uint32_t *s) { (void)l, (void)s; CHECK(slot >= 0 && slot < CRESTS && id[0]); s_crests_got++; }
static int file(const char *n, char *o, int max, int *len) {
    char p[80];
    snprintf(p, sizeof(p), "build-host/pics/%s", n);
    FILE *f = fopen(p, "rb");
    int k = f ? (int)fread(o, 1, max, f) : 0;
    if (f) fclose(f);
    if (len) *len = k;
    return k ? 200 : 404;
}
void app_banner(const char *k, const char *t, const char *b) {
    if (s_nb >= 20) return;
    snprintf(s_b[s_nb].kind, 20, "%s", k), snprintf(s_b[s_nb].title, 48, "%s", t), snprintf(s_b[s_nb].body, 96, "%s", b);
    s_b[s_nb++].t = now_s();
}
static int64_t s_ev[8], s_evt[8]; static int s_nev;
void app_event(int64_t start) { if (s_nev < 8) s_evt[s_nev] = now_s(), s_ev[s_nev++] = start; }
int esp_netif_sntp_init(const esp_sntp_config_t *c) {
    struct timeval tv = {.tv_sec = now_s()};
    s_clock = true;
    c->sync_cb(&tv);
    return 0;
}

static void iso(int64_t t, char *o) { time_t x = t; struct tm g; gmtime_r(&x, &g); strftime(o, 30, "%Y-%m-%dT%H:%MZ", &g); }
static int game(char *o, int n, int64_t start, const char *state, const char *clock, int h, int a) {
    char d[30];
    iso(start, d);
    return snprintf(o, n, "{\"leagues\":[{\"slug\":\"esp.1\"}],\"events\":[{\"date\":\"%s\",\"league\":{\"slug\":\"esp.1\"},\"competitions\":[{\"status\":{\"displayClock\":\"%s\",\"type\":{\"state\":\"%s\"}},"
        "\"competitors\":[{\"homeAway\":\"home\",\"score\":\"%d\",\"team\":{\"id\":\"88\",\"abbreviation\":\"ESP\",\"shortDisplayName\":\"Espanyol\"}},"
        "{\"homeAway\":\"away\",\"score\":\"%d\",\"team\":{\"id\":\"83\",\"abbreviation\":\"BAR\",\"shortDisplayName\":\"Barcelona\"}}]}]}]}", d, clock, state, h, a);
}

int fetch_https(const char *u, char *o, int n, int *len) {
    CHECK(s_online);
    shim_us += 800000;  // a download takes a moment
    int64_t t = now_s();
    int min = (int)((t - KICK) / 60);
    int code = 200;
#define IS(s) strstr(u, s)
    o[0] = 0;
    if (IS("teamlogos/soccer/500/")) return s_pic_asked++, IS("/88.png") ? 404 : file("rgba.png", o, n, len);
    if (IS("covers.example/ok")) return file("cover.jpg", o, n, len);
    if (IS("covers.example/")) return s_pic_asked += 1000, 500;
    if (IS("geocoding")) s_count[J_PLACE]++, snprintf(o, n, IS("Nowhere%20Town") ? "{}" : "{\"results\":[{\"name\":\"Dublin\",\"latitude\":53.33306,\"longitude\":-6.24889,\"timezone\":\"Europe/Dublin\"}]}");
    else if (IS("search?query")) s_count[J_TEAM]++, snprintf(o, n, "{\"items\":[{\"id\":\"83\",\"sport\":\"soccer\",\"defaultLeagueSlug\":\"esp.1\",\"displayName\":\"Barcelona\"}]}");
    else if (IS("open-meteo.com/v1/forecast")) {
        s_count[J_WEATHER]++;
        CHECK(IS("latitude=53.3331&longitude=-6.2489"));
        if (t > s_dead0 && t < s_dead1) return -1;
        snprintf(o, n, "{\"timezone\":\"Europe/Dublin\",\"utc_offset_seconds\":0,\"current\":{\"temperature_2m\":9.2,\"weather_code\":2},\"daily\":{\"time\":[]}}");
    } else if (IS("schedule?fixture=true")) s_count[J_FIXTURES]++, game(o, n, t < KICK ? KICK : KICK + 7 * 86400, "pre", "0'", 0, 0);
    else if (IS("/schedule")) s_count[J_RESULTS]++, min > 115 ? game(o, n, KICK, "post", "90'", 1, 2) : game(o, n, KICK - 5 * 86400, "post", "90'", 0, 3);
    else if (IS("scoreboard")) {
        char c[8];
        s_count[J_BOARD]++;
        snprintf(c, sizeof(c), "%d'", min);
        game(o, n, KICK, min < 0 ? "pre" : min < 115 ? "in" : "post", c, min >= 60, (min >= 23) + (min >= 88));
    } else if (IS("standings")) s_count[J_TABLE]++, snprintf(o, n, "{\"standings\":{\"entries\":[{\"team\":{\"id\":\"83\",\"abbreviation\":\"BAR\",\"shortDisplayName\":\"Barcelona\"},\"stats\":[{\"name\":\"rank\",\"value\":1},{\"name\":\"points\",\"value\":51}]}]}}");
    else if (IS("irish%23holiday")) s_count[J_HOLIDAYS]++, snprintf(o, n, "BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART;VALUE=DATE:20270201\nDTEND;VALUE=DATE:20270202\nSUMMARY:St Brigid's Day\nEND:VEVENT\nEND:VCALENDAR\n");
    else if (IS("private.ics")) s_count[J_CALENDAR]++, snprintf(o, n, "BEGIN:VCALENDAR\nBEGIN:VEVENT\nDTSTART:20270106T140000Z\nDTEND:20270106T150000Z\nSUMMARY:Dentist\nLOCATION:Main Street\nEND:VEVENT\nEND:VCALENDAR\n");
    else if (IS("adsb.fi") || IS("adsb.lol")) {
        s_count[J_PLANES]++;
        if (IS("adsb.fi") && s_429 > 0) s_429--, code = 429;
        else snprintf(o, n, "{\"ac\":[{\"flight\":\"RYR20JH \",\"alt_baro\":8500,\"dst\":4.2,\"dir\":50,\"track\":90,\"lat\":53.4,\"lon\":-6.2,\"gs\":220}]}");
    } else if (IS("adsbdb")) snprintf(o, n, "{\"response\":{\"flightroute\":{\"callsign\":\"RYR20JH\",\"airline\":{\"name\":\"Ryanair\"},\"origin\":{\"iata_code\":\"LPL\",\"municipality\":\"Liverpool\",\"latitude\":53.33,\"longitude\":-2.85},"
        "\"destination\":{\"iata_code\":\"DUB\",\"municipality\":\"Dublin\",\"latitude\":53.42,\"longitude\":-6.27}}}}");
    else CHECK(!"unknown address");
    if (len) *len = (int)strlen(o);
    return code;
}

int main(int argc, char **argv) {
    prefs_reset();
    shim_verbose = argc > 1;
    strcpy(g_set.ics, "https://example.com/private.ics");
    sched_start();
    hours(.05);  // no Wi-Fi yet: nothing may be fetched
    for (int j = 0; j < J_N; j++) CHECK(!J[j].code);
    s_online = true;
    hours(.015);  // under a minute after joining, every screen has something
    CHECK(s_rtc == 1 && s_clock);
    for (int j = 0; j < J_N; j++) if (!J[j].ok) printf("  not fetched: %s\n", NAME[j]), fails++;
    CHECK(s_seen.weather_ok && s_seen.temp == 9 && s_seen.fb_ok && s_seen.fb_table_n == 1 && s_seen.pl_ok);
    CHECK(s_seen.fb_match.valid && s_seen.fb_match.start == KICK && !strcmp(s_seen.fb_match.league, "LaLiga"));
    CHECK(s_seen.n_events == 1 && !strcmp(s_seen.events[0].title, "Dentist") && s_seen.n_holidays == 1);
    CHECK(!strcmp(s_seen.pl_near.from, "LPL") && !strcmp(s_seen.pl_near.to, "DUB"));
    CHECK(s_count[J_PLACE] == 1 && s_count[J_TEAM] == 1 && !strcmp(g_set.tz, "Europe/Dublin"));

    s_dead0 = now_s() + 3600, s_dead1 = s_dead0 + 3 * 3600;  // three hours without the weather service
    int w = s_count[J_WEATHER];
    hours(4.01);
    CHECK(s_count[J_WEATHER] - w < 26);          // it backed off instead of hammering
    CHECK(s_seen.weather_ok);                    // and kept showing the last forecast
    hours(.5);
    CHECK(J[J_WEATHER].fails == 0);

    s_429 = 1;                                   // told to slow down: wait, then use the other service
    s_scr = S_PLANES;
    int p = s_count[J_PLANES];
    hours(.25);
    CHECK(J[J_PLANES].fails == 0 && !strcmp(s_seen.pl_source, "adsb.lol"));
    CHECK(s_count[J_PLANES] - p <= 18);
    p = s_count[J_PLANES];
    hours(.1);
    CHECK(s_count[J_PLANES] - p >= 14 && s_count[J_PLANES] - p <= 19);  // every 20 s while you look
    s_scr = S_HOME;

    int b = s_count[J_BOARD];
    hours(9);                                    // the match
    printf("match: %d scoreboard checks\n", s_count[J_BOARD] - b);
    CHECK(s_count[J_BOARD] - b > 200 && s_count[J_BOARD] - b < 320);
    int goals = 0;
    for (int i = 0; i < s_nb; i++) {
        printf("  %+.1f h  %s: %s / %s\n", (s_b[i].t - KICK) / 3600.0, s_b[i].kind, s_b[i].title, s_b[i].body);
        goals += !strncmp(s_b[i].kind, "goal", 4);
    }
    CHECK(goals == 3 && s_nb == 3);
    CHECK(s_nev == 1 && s_ev[0] - s_evt[0] > 500 && s_ev[0] - s_evt[0] <= 600);  // told once, ten minutes before
    CHECK(!strcmp(s_b[0].kind, "goal") && !strcmp(s_b[0].title, "GOAL! Barcelona") && s_b[0].t - KICK < 24 * 60);
    CHECK(!strcmp(s_b[1].kind, "goal_against") && !strcmp(s_b[1].title, "GOAL! Espanyol"));
    CHECK(!strcmp(s_b[2].kind, "goal") && !strcmp(s_b[2].body, "Espanyol 1 - 2 Barcelona"));
    CHECK(!strcmp(s_seen.fb_last.state, "post") && s_seen.fb_last.away_score == 2);  // the result arrived by itself
    CHECK(s_seen.fb_next.start == KICK + 7 * 86400);

    memset(s_count, 0, sizeof(s_count));
    s_online = false;
    hours(2);                                    // the router is off
    for (int j = 0; j < J_N; j++) CHECK(!s_count[j]);
    s_online = true;
    hours(14);
    CHECK(!s_seen.fb_match.valid);               // yesterday's game is gone
    int total = 0;
    printf("a quiet 14 hours:");
    for (int j = 0; j < J_N; j++) printf(" %s %d", NAME[j], s_count[j]), total += s_count[j];
    printf("\n");
    CHECK(total < 900);
    CHECK(s_nb == 3);

    // crests: each one once (Espanyol's is missing: asked again a day later, not every minute)
    printf("crests: %d fetched, asked %d times\n", s_crests_got, s_pic_asked);
    CHECK(s_crests_got >= 1 && s_pic_asked - s_crests_got <= 3);
    // album covers
    uint32_t id = sched_art("https://covers.example/ok.jpg");
    CHECK(id && sched_art("https://covers.example/ok.jpg") == id && !sched_art(""));
    hours(.003);
    CHECK(s_covers == 1 && s_cover_id == id);
    s_pic_asked = 0, sched_art("https://covers.example/broken.jpg");
    hours(.1);
    CHECK(s_covers == 1 && s_pic_asked == 4000);  // gives up after four tries

    strcpy(g_set.town, "Nowhere Town"), g_set.place_ok = false, J[J_PLACE].due = 0, J[J_PLACE].fails = 0;
    hours(.01);
    CHECK(strstr(s_seen.place_note, "Couldn't find that town"));
    // a zone that isn't in the list: the weather service says how far from UTC it is
    strcpy(g_set.tz, "America/Vancouver"), s_east = -7 * 3600;
    CHECK(tz_offset(now_s(), zone()) == -7 * 3600);
    s_east = 5 * 3600 + 2700;
    CHECK(tz_offset(now_s(), zone()) == 5 * 3600 + 2700);
    s_east = -(3 * 3600 + 1800);
    CHECK(tz_offset(now_s(), zone()) == -(3 * 3600 + 1800));
    int era = s_era;
    sched_prefs();
    CHECK(s_era == era + 1);                     // what's on its way was asked for the old radius
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
