#include "feeds.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "text.h"
#include "tz.h"

static const cJSON *obj(const cJSON *o, const char *k) { return o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL; }
static const cJSON *at(const cJSON *a, int i) { return cJSON_IsArray(a) ? cJSON_GetArrayItem(a, i) : NULL; }
static const char *text(const cJSON *o, const char *k) {
    const cJSON *v = obj(o, k);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}
static double num(const cJSON *v, double def) {
    if (cJSON_IsNumber(v)) return v->valuedouble;
    if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
        char *e;
        double d = strtod(v->valuestring, &e);
        if (e != v->valuestring) return d;
    }
    return def;
}
#define COPY(o, k, out) text_clean(text(o, k), out, sizeof(out))
static int rnd(double v) { return (int)lround(v); }

// -- weather ---------------------------------------------------------------------
const char *feed_weather_label(int code, const char **icon) {
    static const struct { int code; const char *label, *icon; } W[] = {
        {0, "Clear", "clear"}, {1, "Mostly clear", "clear"}, {2, "Partly cloudy", "partly"}, {3, "Cloudy", "cloud"},
        {45, "Fog", "fog"}, {48, "Icy fog", "fog"}, {51, "Light drizzle", "drizzle"}, {53, "Drizzle", "drizzle"},
        {55, "Heavy drizzle", "drizzle"}, {56, "Freezing drizzle", "drizzle"}, {57, "Freezing drizzle", "drizzle"},
        {61, "Light rain", "rain"}, {63, "Rain", "rain"}, {65, "Heavy rain", "rain"}, {66, "Freezing rain", "rain"},
        {67, "Freezing rain", "rain"}, {71, "Light snow", "snow"}, {73, "Snow", "snow"}, {75, "Heavy snow", "snow"},
        {77, "Snow grains", "snow"}, {80, "Showers", "showers"}, {81, "Showers", "showers"}, {82, "Heavy showers", "showers"},
        {85, "Snow showers", "snow"}, {86, "Snow showers", "snow"}, {95, "Thunderstorm", "storm"}, {96, "Storm, hail", "storm"},
        {99, "Storm, hail", "storm"},
    };
    for (size_t i = 0; i < sizeof(W) / sizeof(W[0]); i++)
        if (W[i].code == code) return *icon = W[i].icon, W[i].label;
    *icon = "cloud";
    return "";
}

bool feed_place(const char *json, feed_place_t *out) {
    cJSON *j = cJSON_Parse(json);
    const cJSON *r = at(obj(j, "results"), 0), *la = obj(r, "latitude"), *lo = obj(r, "longitude");
    bool ok = cJSON_IsNumber(la) && cJSON_IsNumber(lo);
    if (ok) {
        out->lat = la->valuedouble, out->lon = lo->valuedouble;
        COPY(r, "name", out->name);
        snprintf(out->tz, sizeof(out->tz), "%s", text(r, "timezone"));
    }
    cJSON_Delete(j);
    return ok;
}

bool feed_weather(const char *json, model_t *m, char *tz, int tz_len) {
    cJSON *j = cJSON_Parse(json);
    const cJSON *cur = obj(j, "current"), *t = obj(cur, "temperature_2m");
    if (!cJSON_IsNumber(t)) {
        cJSON_Delete(j);
        return false;
    }
    const cJSON *day = obj(j, "daily"), *hi = obj(day, "temperature_2m_max"), *lo = obj(day, "temperature_2m_min"),
                *code = obj(day, "weather_code"), *rain = obj(day, "precipitation_probability_max"), *dates = obj(day, "time");
    const char *icon;
    m->temp = rnd(t->valuedouble);
    m->feels = rnd(num(obj(cur, "apparent_temperature"), t->valuedouble));
    m->wind = rnd(num(obj(cur, "wind_speed_10m"), 0));
    m->is_day = num(obj(cur, "is_day"), 1) != 0;
    snprintf(m->weather_label, sizeof(m->weather_label), "%s", feed_weather_label((int)num(obj(cur, "weather_code"), -1), &icon));
    snprintf(m->weather_icon, sizeof(m->weather_icon), "%s", icon);
    m->high = rnd(num(at(hi, 0), t->valuedouble));
    m->low = rnd(num(at(lo, 0), t->valuedouble));
    const cJSON *sr = at(obj(day, "sunrise"), 0), *ss = at(obj(day, "sunset"), 0);
    snprintf(m->sunrise, sizeof(m->sunrise), "%s", cJSON_IsString(sr) && strlen(sr->valuestring) >= 16 ? sr->valuestring + 11 : "");
    snprintf(m->sunset, sizeof(m->sunset), "%s", cJSON_IsString(ss) && strlen(ss->valuestring) >= 16 ? ss->valuestring + 11 : "");
    m->rain3h = 0;
    const cJSON *hours = obj(obj(j, "hourly"), "precipitation_probability");
    for (int i = 0; i < 3; i++) {
        int p = rnd(num(at(hours, i), 0));
        if (p > m->rain3h) m->rain3h = p;
    }
    static const char *const NAMES[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    m->n_wx_days = 0;
    for (int i = 1; i < cJSON_GetArraySize(dates) && m->n_wx_days < 3; i++) {
        int y, mo, d;
        const cJSON *ds = at(dates, i);
        if (!cJSON_IsString(ds) || sscanf(ds->valuestring, "%d-%d-%d", &y, &mo, &d) != 3) continue;
        typeof(m->wx_days[0]) *x = &m->wx_days[m->n_wx_days++];
        snprintf(x->day, sizeof(x->day), "%s", NAMES[civil_weekday(civil_days(y, mo, d))]);
        feed_weather_label((int)num(at(code, i), -1), &icon);
        snprintf(x->icon, sizeof(x->icon), "%s", icon);
        x->high = rnd(num(at(hi, i), WX_NONE));
        x->low = rnd(num(at(lo, i), WX_NONE));
        x->rain = rnd(num(at(rain, i), WX_NONE));
    }
    snprintf(tz, tz_len, "%s", text(j, "timezone"));
    m->tz_offset = (int)num(obj(j, "utc_offset_seconds"), 0);
    m->weather_ok = true;
    cJSON_Delete(j);
    return true;
}

// -- football --------------------------------------------------------------------
static const char *league_name(const char *slug) {
    static const char *const L[][2] = {
        {"eng.1", "Premier League"}, {"esp.1", "LaLiga"}, {"ger.1", "Bundesliga"}, {"ita.1", "Serie A"}, {"fra.1", "Ligue 1"},
        {"irl.1", "League of Ireland"}, {"uefa.champions", "Champions League"}, {"uefa.europa", "Europa League"},
        {"esp.copa_del_rey", "Copa del Rey"}, {"esp.super_cup", "Supercopa"}, {"eng.fa", "FA Cup"}, {"eng.league_cup", "League Cup"},
        {"fifa.world", "World Cup"}, {"club.friendly", "Friendly"}, {"esp.joan_gamper", "Joan Gamper"},
    };
    for (size_t i = 0; i < sizeof(L) / sizeof(L[0]); i++)
        if (!strcmp(L[i][0], slug)) return L[i][1];
    return NULL;
}

static const cJSON *side(const cJSON *comp, const char *which) {
    const cJSON *c;
    cJSON_ArrayForEach(c, obj(comp, "competitors")) if (!strcmp(text(c, "homeAway"), which)) return c;
    return NULL;
}

static uint32_t rgb(const cJSON *team) {
    const char *c = text(team, "color");
    return strlen(c) == 6 ? (uint32_t)strtoul(c, NULL, 16) : 0;
}

static int score(const cJSON *c) {
    const cJSON *s = obj(c, "score");
    if (cJSON_IsObject(s)) s = obj(s, "displayValue") ? obj(s, "displayValue") : obj(s, "value");
    return (int)num(s, -1);
}

static void match(const cJSON *e, const char *slug, match_t *m) {
    memset(m, 0, sizeof(*m));
    const cJSON *comp = at(obj(e, "competitions"), 0), *st = obj(comp, "status");
    if (!st) st = obj(e, "status");
    const cJSON *type = obj(st, "type"), *h = side(comp, "home"), *a = side(comp, "away"), *lg = obj(e, "league");
    if (!h || !a) return;
    if (!slug || !slug[0]) slug = text(lg, "slug");
    const char *name = league_name(slug);
    text_clean(name ? name : text(lg, "abbreviation"), m->league, sizeof(m->league));
    snprintf(m->state, sizeof(m->state), "%s", text(type, "state")[0] ? text(type, "state") : "pre");
    COPY(st, "displayClock", m->clock);
    COPY(type, "shortDetail", m->detail);
    m->start = model_iso_to_epoch(text(e, "date"));
    const cJSON *ht = obj(h, "team"), *awt = obj(a, "team");
    COPY(ht, "abbreviation", m->home);
    COPY(awt, "abbreviation", m->away);
    text_clean(text(ht, "shortDisplayName")[0] ? text(ht, "shortDisplayName") : text(ht, "displayName"), m->home_name, sizeof(m->home_name));
    text_clean(text(awt, "shortDisplayName")[0] ? text(awt, "shortDisplayName") : text(awt, "displayName"), m->away_name, sizeof(m->away_name));
    snprintf(m->home_id, sizeof(m->home_id), "%s", text(ht, "id"));
    snprintf(m->away_id, sizeof(m->away_id), "%s", text(awt, "id"));
    m->home_rgb = rgb(ht), m->away_rgb = rgb(awt);
    m->home_score = score(h), m->away_score = score(a);
    m->valid = true;
}

static bool other_side(const char *slug, const char *name) {  // women's, youth and reserve teams
    static const char *const T[] = {" U17", " U19", " U20", " U21", " U23", " II", " B", " Castilla", " Women"};
    if (strstr(slug, ".w.") || strstr(slug, "women") || strstr(slug, "wworld")) return true;
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
        if (strstr(name, T[i])) return true;
    return false;
}

bool feed_team(const char *json, const char *want, feed_team_t *out) {
    cJSON *j = cJSON_Parse(json);
    const cJSON *i;
    bool ok = false;
    bool others = want && (strcasestr(want, "women") || strcasestr(want, "u21") || strcasestr(want, " b"));
    cJSON_ArrayForEach(i, obj(j, "items")) {
        const char *lg = text(i, "defaultLeagueSlug")[0] ? text(i, "defaultLeagueSlug") : text(i, "league");
        if (strcmp(text(i, "sport"), "soccer") || !text(i, "id")[0] || (!others && other_side(lg, text(i, "displayName")))) continue;
        snprintf(out->id, sizeof(out->id), "%s", text(i, "id"));
        snprintf(out->league, sizeof(out->league), "%s", lg);
        COPY(i, "displayName", out->name);
        ok = true;
        break;
    }
    cJSON_Delete(j);
    return ok;
}

bool feed_fixtures(const char *json, bool results, model_t *m, char *league, int league_len) {
    cJSON *j = cJSON_Parse(json);
    if (!cJSON_IsArray(obj(j, "events"))) {
        cJSON_Delete(j);
        return false;
    }
    const cJSON *e;
    match_t best = {0}, x;
    cJSON_ArrayForEach(e, obj(j, "events")) {
        match(e, NULL, &x);
        if (!x.valid || !x.start) continue;
        if (results ? strcmp(x.state, "post") || (best.valid && x.start <= best.start)
                    : strcmp(x.state, "pre") || (best.valid && x.start >= best.start)) continue;
        best = x;
        if (!results) snprintf(league, league_len, "%s", text(obj(e, "league"), "slug"));
    }
    *(results ? &m->fb_last : &m->fb_next) = best;
    cJSON_Delete(j);
    return true;
}

static int rank_state(const match_t *m) { return !strcmp(m->state, "in") ? 0 : !strcmp(m->state, "pre") ? 1 : 2; }

bool feed_scoreboard(const char *json, const char *team_id, int64_t now, int tz_offset, model_t *m) {
    cJSON *j = cJSON_Parse(json);
    if (!cJSON_IsArray(obj(j, "events"))) {
        cJSON_Delete(j);
        return false;
    }
    const char *slug = text(at(obj(j, "leagues"), 0), "slug");
    const cJSON *e;
    int64_t today = (now + tz_offset) / 86400;
    m->fb_n = 0, m->fb_live = false;
    memset(&m->fb_match, 0, sizeof(m->fb_match));
    match_t x;
    cJSON_ArrayForEach(e, obj(j, "events")) {
        match(e, slug, &x);
        if (!x.valid) continue;
        bool live = !strcmp(x.state, "in");
        if (!live && (x.start + tz_offset) / 86400 != today) continue;
        if (team_id[0] && (!strcmp(x.home_id, team_id) || !strcmp(x.away_id, team_id))) {
            m->fb_match = x;
            m->fb_live = live;
            continue;
        }
        int i = m->fb_n;  // live first, then soonest
        while (i > 0 && (rank_state(&m->fb_list[i - 1]) > rank_state(&x) ||
                         (rank_state(&m->fb_list[i - 1]) == rank_state(&x) && m->fb_list[i - 1].start > x.start))) i--;
        const int max = sizeof(m->fb_list) / sizeof(m->fb_list[0]);
        if (i >= max) continue;
        memmove(&m->fb_list[i + 1], &m->fb_list[i], ((m->fb_n < max ? m->fb_n : max - 1) - i) * sizeof(x));
        m->fb_list[i] = x;
        if (m->fb_n < max) m->fb_n++;
    }
    m->fb_list_today = m->fb_n > 0;
    cJSON_Delete(j);
    return true;
}

static double stat(const cJSON *entry, const char *name) {
    const cJSON *s;
    cJSON_ArrayForEach(s, obj(entry, "stats"))
        if (!strcmp(text(s, "name"), name)) return num(obj(s, "value") ? obj(s, "value") : obj(s, "displayValue"), 0);
    return 0;
}

bool feed_table(const char *json, const char *team_id, model_t *m) {
    cJSON *j = cJSON_Parse(json);
    const cJSON *found = NULL, *mine = NULL, *kid, *e;
    const cJSON *kids = obj(j, "children");
    for (int i = -1; i < cJSON_GetArraySize(kids) && !mine; i++) {  // groups have a table each
        kid = i < 0 ? j : at(kids, i);
        const cJSON *entries = obj(obj(kid, "standings"), "entries");
        if (!cJSON_GetArraySize(entries)) continue;
        if (!found) found = entries;
        cJSON_ArrayForEach(e, entries) if (!strcmp(text(obj(e, "team"), "id"), team_id)) mine = e, found = entries;
    }
    int n = cJSON_GetArraySize(found);
    if (!n) {
        cJSON_Delete(j);
        return false;
    }
    int my_rank = mine ? (int)stat(mine, "rank") : 1;
    const int rows = sizeof(m->fb_table) / sizeof(m->fb_table[0]);
    int first = my_rank - rows / 2;
    if (first > n - rows + 1) first = n - rows + 1;
    if (first < 1) first = 1;
    m->fb_table_n = 0, m->fb_table_size = n, m->fb_table_rank = mine ? my_rank : 0;
    for (int r = first; r < first + rows; r++) {
        cJSON_ArrayForEach(e, found) {
            if ((int)stat(e, "rank") != r || m->fb_table_n >= rows) continue;
            typeof(m->fb_table[0]) *t = &m->fb_table[m->fb_table_n++];
            const cJSON *team = obj(e, "team");
            t->rank = r, t->played = (int)stat(e, "gamesPlayed"), t->points = (int)stat(e, "points"), t->gd = (int)stat(e, "pointDifferential");
            t->mine = e == mine;
            COPY(team, "abbreviation", t->abbr);
            COPY(team, "id", t->id);
            text_clean(text(team, "shortDisplayName")[0] ? text(team, "shortDisplayName") : text(team, "displayName"), t->name, sizeof(t->name));
            break;
        }
    }
    cJSON_Delete(j);
    return true;
}

// -- planes ----------------------------------------------------------------------
static const char *type_name(const char *t) {
    static const char *const T[][2] = {
        {"A19N", "A319neo"}, {"A20N", "A320neo"}, {"A21N", "A321neo"}, {"A332", "A330-200"}, {"A333", "A330-300"}, {"A339", "A330neo"},
        {"A359", "A350-900"}, {"A35K", "A350-1000"}, {"A388", "A380"}, {"AT75", "ATR 72"}, {"AT76", "ATR 72"}, {"B38M", "737 MAX 8"},
        {"B39M", "737 MAX 9"}, {"B737", "737-700"}, {"B738", "737-800"}, {"B739", "737-900"}, {"B744", "747-400"}, {"B748", "747-8"},
        {"B752", "757-200"}, {"B763", "767-300"}, {"B772", "777-200"}, {"B77W", "777-300ER"}, {"B788", "787-8"}, {"B789", "787-9"},
        {"B78X", "787-10"}, {"BCS1", "A220-100"}, {"BCS3", "A220-300"}, {"DH8D", "Dash 8"}, {"EC45", "H145 heli"}, {"AW39", "AW139 heli"},
        {"S92", "S-92 heli"}, {"PC12", "Pilatus PC-12"}, {"BE20", "King Air"}, {"C172", "Cessna 172"},
    };
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
        if (!strcmp(T[i][0], t)) return T[i][1];
    return t;
}

static const char *airline(const char *callsign) {
    static const char *const A[][2] = {
        {"EIN", "Aer Lingus"}, {"RYR", "Ryanair"}, {"RUK", "Ryanair UK"}, {"EAI", "Emerald"}, {"BAW", "British Airways"}, {"EZY", "easyJet"},
        {"EJU", "easyJet"}, {"DLH", "Lufthansa"}, {"AFR", "Air France"}, {"KLM", "KLM"}, {"UAL", "United"}, {"AAL", "American"},
        {"DAL", "Delta"}, {"UAE", "Emirates"}, {"QTR", "Qatar Airways"}, {"ETD", "Etihad"}, {"THY", "Turkish"}, {"SAS", "SAS"},
        {"IBE", "Iberia"}, {"VLG", "Vueling"}, {"TVF", "Transavia"}, {"TRA", "Transavia"}, {"WZZ", "Wizz Air"}, {"LOG", "Loganair"},
        {"ACA", "Air Canada"}, {"JBU", "JetBlue"}, {"ICE", "Icelandair"}, {"FIN", "Finnair"}, {"SWR", "Swiss"}, {"AUA", "Austrian"},
        {"TAP", "TAP"}, {"BEL", "Brussels"}, {"AEA", "Air Europa"}, {"ETH", "Ethiopian"}, {"CFE", "BA CityFlyer"},
        {"IRL", "Irish Air Corps"}, {"ABR", "ASL Airlines"}, {"FDX", "FedEx"}, {"UPS", "UPS"}, {"VIR", "Virgin Atlantic"}, {"AIC", "Air India"},
    };
    if (strlen(callsign) < 4) return "";
    for (size_t i = 0; i < sizeof(A) / sizeof(A[0]); i++)
        if (!strncmp(A[i][0], callsign, 3)) return A[i][1];
    return "";
}

static const char *compass(double deg) {
    static const char *const N[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return N[(int)((fmod(fmod(deg, 360) + 360, 360) + 22.5) / 45) % 8];
}

bool feed_planes(const char *json, model_t *m, double *lat, double *lon) {
    cJSON *j = cJSON_Parse(json);
    const cJSON *list = obj(j, "ac") ? obj(j, "ac") : obj(j, "aircraft"), *a;
    if (!cJSON_IsArray(list)) {
        cJSON_Delete(j);
        return false;
    }
    m->pl_count = m->pl_ground = m->pl_n = 0;
    memset(&m->pl_near, 0, sizeof(m->pl_near));
    *lat = *lon = NAN;
    const cJSON *best = NULL;
    const int max = sizeof(m->pl_list) / sizeof(m->pl_list[0]);
    cJSON_ArrayForEach(a, list) {
        const cJSON *alt = obj(a, "alt_baro");
        const char *reg = text(a, "r");
        if (!strcmp(text(a, "t"), "TWR") || !strcmp(reg, "TWR") || !strcmp(reg, "GND")) continue;
        if (cJSON_IsString(alt)) {  // "ground"
            if (text(a, "flight")[0]) m->pl_ground++;
            continue;
        }
        m->pl_count++;
        double dist = num(obj(a, "dst"), 0);
        if (!best || dist < num(obj(best, "dst"), 0)) best = a;
        int i = m->pl_n;
        while (i > 0 && m->pl_list[i - 1].dist > dist) i--;
        if (i >= max) continue;
        memmove(&m->pl_list[i + 1], &m->pl_list[i], ((m->pl_n < max ? m->pl_n : max - 1) - i) * sizeof(m->pl_list[0]));
        typeof(m->pl_list[0]) *e = &m->pl_list[i];
        memset(e, 0, sizeof(*e));
        COPY(a, "flight", e->callsign);
        e->callsign[strcspn(e->callsign, " @")] = 0;
        COPY(a, "t", e->type);
        e->alt = (int)num(alt, 0), e->dist = (float)dist, e->bearing = rnd(num(obj(a, "dir"), 0)), e->track = rnd(num(obj(a, "track"), 0));
        if (m->pl_n < max) m->pl_n++;
    }
    if (best) {
        typeof(m->pl_near) *n = &m->pl_near;
        n->valid = true;
        COPY(best, "flight", n->callsign);
        n->callsign[strcspn(n->callsign, " @")] = 0;
        if (strspn(n->callsign, "0") == strlen(n->callsign)) n->callsign[0] = 0;
        snprintf(n->airline, sizeof(n->airline), "%s", airline(n->callsign));
        text_clean(type_name(text(best, "t")), n->type_name, sizeof(n->type_name));
        n->alt = (int)num(obj(best, "alt_baro"), 0), n->climb = (int)num(obj(best, "baro_rate"), 0);
        n->speed = rnd(num(obj(best, "gs"), 0)), n->dist = (float)num(obj(best, "dst"), 0);
        n->bearing = rnd(num(obj(best, "dir"), 0)), n->track = rnd(num(obj(best, "track"), 0));
        snprintf(n->dir, sizeof(n->dir), "%s", compass(n->bearing));
        *lat = num(obj(best, "lat"), NAN), *lon = num(obj(best, "lon"), NAN);
    }
    m->pl_ok = true;
    cJSON_Delete(j);
    return true;
}

bool feed_route(const char *json, feed_route_t *r) {
    r->valid = false;
    cJSON *j = cJSON_Parse(json);
    const cJSON *f = obj(obj(j, "response"), "flightroute"), *o = obj(f, "origin"), *d = obj(f, "destination");
    if (o && d) {
        COPY(o, "iata_code", r->from);
        COPY(d, "iata_code", r->to);
        COPY(o, "municipality", r->from_city);
        COPY(d, "municipality", r->to_city);
        COPY(obj(f, "airline"), "name", r->airline);
        r->flat = num(obj(o, "latitude"), NAN), r->flon = num(obj(o, "longitude"), NAN);
        r->tlat = num(obj(d, "latitude"), NAN), r->tlon = num(obj(d, "longitude"), NAN);
        r->valid = r->from[0] && r->to[0];
    }
    cJSON_Delete(j);
    return r->valid;
}

static double nm(double la1, double lo1, double la2, double lo2) {
    const double k = M_PI / 180;
    double a = sin((la2 - la1) * k / 2), b = sin((lo2 - lo1) * k / 2);
    double h = a * a + cos(la1 * k) * cos(la2 * k) * b * b;
    return 2 * 3440.065 * asin(sqrt(h > 1 ? 1 : h));
}

// Callsigns get reused, so route lists go stale: keep one only when the plane is
// roughly between its two airports, and near one of them when it's low.
void feed_apply_route(model_t *m, const feed_route_t *r, double lat, double lon) {
    if (!r->valid || !m->pl_near.valid || strcmp(r->callsign, m->pl_near.callsign)) return;
    if (!isnan(lat) && !isnan(lon) && !isnan(r->flat) && !isnan(r->flon) && !isnan(r->tlat) && !isnan(r->tlon)) {
        double a = nm(r->flat, r->flon, lat, lon), b = nm(lat, lon, r->tlat, r->tlon);
        if (m->pl_near.alt < 6000 && fmin(a, b) > 40) return;
        if (a + b > nm(r->flat, r->flon, r->tlat, r->tlon) * 1.2 + 60) return;
    }
    snprintf(m->pl_near.from, sizeof(m->pl_near.from), "%s", r->from);
    snprintf(m->pl_near.to, sizeof(m->pl_near.to), "%s", r->to);
    snprintf(m->pl_near.from_city, sizeof(m->pl_near.from_city), "%s", r->from_city);
    snprintf(m->pl_near.to_city, sizeof(m->pl_near.to_city), "%s", r->to_city);
    if (!m->pl_near.airline[0]) snprintf(m->pl_near.airline, sizeof(m->pl_near.airline), "%s", r->airline);
}
