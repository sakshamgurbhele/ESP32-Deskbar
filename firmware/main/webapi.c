#include "webapi.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "cast.h"
#include "cat.h"
#include "claude.h"
#include "esp_heap_caps.h"
#include "focus.h"
#include "mbedtls/sha256.h"
#include "prefs.h"
#include "rules.h"
#include "sched.h"
#include "screens.h"
#include "settings.h"
#include "webform.h"

bool app_lock(int ms);                    // around everything in screens.h
void app_unlock(void);

// -- who may in --------------------------------------------------------------------
// The bar shows a code, you type it (or scan it) once, and your browser gets a
// token to keep. The bar only remembers the tokens' fingerprints.
#define KEEPS 6                           // browsers it remembers; a seventh pushes the oldest out
#define CODE_MS 120000                    // a code works for two minutes, once
#define TRIES 5                           // wrong ones, and that code is gone
#define WRONG 15                          // wrong ones in all without a right one: quiet for a while
#define ASKED 6                           // the same for codes asked for from the web
#define QUIET_MS 300000
typedef struct { uint8_t print[32]; uint32_t used; } guest_t;
static guest_t s_guest[KEEPS];
static uint32_t s_turn;
static char s_code[7];
static int64_t s_code_end, s_shown, s_quiet;   // s_quiet: no new codes from the web until then
static int s_tries, s_wrong, s_asked, s_from = -1;   // s_from: the browser that asked for a code for its other address
static volatile bool s_keep;

static bool same(const void *a, const void *b, size_t n) {   // takes as long whether they differ early or late
    const uint8_t *x = a, *y = b;
    uint8_t d = 0;
    while (n--) d |= *x++ ^ *y++;
    return !d;
}
static void print_of(const char *token, uint8_t out[32]) { mbedtls_sha256((const uint8_t *)token, strlen(token), out, 0); }
static bool cookie_token(const char *cookie, char out[33]) {
    const char *p = strstr(cookie, "deskbar=");
    if (!p || (p > cookie && p[-1] != ' ' && p[-1] != ';')) return false;
    return sscanf(p + 8, "%32[0-9a-f]", out) == 1 && strlen(out) == 32;
}
static int guest(const char *cookie) {
    char token[33];
    uint8_t p[32];
    if (!cookie_token(cookie, token)) return -1;
    print_of(token, p);
    int found = -1;
    for (int i = 0; i < KEEPS; i++)
        if (s_guest[i].used && same(p, s_guest[i].print, 32)) found = i;
    return found;
}
static int guests(void) {
    int n = 0;
    for (int i = 0; i < KEEPS; i++) n += s_guest[i].used != 0;
    return n;
}
static void let_in(char *set_cookie, size_t n) {
    uint8_t r[16];
    char token[33];
    api_random(r, sizeof(r));
    for (int i = 0; i < 16; i++) snprintf(token + i * 2, 3, "%02x", r[i]);
    int at = 0;
    for (int i = 1; i < KEEPS; i++)
        if (s_guest[i].used < s_guest[at].used) at = i;
    print_of(token, s_guest[at].print);
    s_guest[at].used = ++s_turn;
    s_keep = true, settings_touch();
    snprintf(set_cookie, n, "deskbar=%s; Max-Age=31536000; Path=/; HttpOnly; SameSite=Strict", token);
}
void api_load(void) {
    if (api_kept(s_guest, sizeof(s_guest)) != sizeof(s_guest)) memset(s_guest, 0, sizeof(s_guest));
    for (int i = 0; i < KEEPS; i++)
        if (s_guest[i].used > s_turn) s_turn = s_guest[i].used;
}
void api_save(void) {
    if (s_keep) s_keep = false, api_keep(s_guest, sizeof(s_guest));
}

bool api_host_ok(const char *host) {
    bar_status_t b;
    size_t n = strcspn(host, ":");
    app_status(&b);
    const char *mine[] = {"deskbar.local", "deskbar", b.ip};
    for (int i = 0; i < 3; i++)
        if (strlen(mine[i]) == n && n && !strncmp(host, mine[i], n)) return true;
    return false;
}
static bool origin_ok(const api_in_t *in) {   // only our own pages may change anything
    return in->own && (!in->origin[0] || (!strncmp(in->origin, "http://", 7) && !strcmp(in->origin + 7, in->host)));
}

static void fresh_code(int64_t ms) {
    uint32_t r;
    do api_random(&r, sizeof(r)); while (r >= 4294000000u);
    snprintf(s_code, sizeof(s_code), "%06u", (unsigned)(r % 1000000));
    s_code_end = ms + CODE_MS, s_tries = 0, s_from = -1;
}
void api_pair(int64_t ms) {
    bar_status_t b;
    char url[48];
    app_status(&b);
    fresh_code(ms);
    s_shown = ms;
    snprintf(url, sizeof(url), "http://%s/#%s", b.ip, s_code);
    if (app_lock(2000)) scr_pair(url, s_code), app_unlock();
    app_awake();
}

// -- answers ------------------------------------------------------------------------
static void add(api_out_t *o, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    int n = o->len < o->cap ? vsnprintf(o->body + o->len, o->cap - o->len, f, ap) : 0;
    va_end(ap);
    o->len += n > 0 ? n : 0;
    if (o->len >= o->cap) o->len = o->cap - 1;
}
static void text(api_out_t *o, const char *key, const char *v) {   // ,"key":"value"
    add(o, "\"%s\":\"", key);
    for (const uint8_t *p = (const uint8_t *)v; *p; p++) {
        if (*p == '"' || *p == '\\') add(o, "\\%c", *p);
        else if (*p < 32 || *p == '<') add(o, "\\u%04x", *p);
        else add(o, "%c", *p);
    }
    add(o, "\",");
}
static void yes(api_out_t *o, const char *key, bool v) { add(o, "\"%s\":%s,", key, v ? "true" : "false"); }
static void num(api_out_t *o, const char *key, double v) { add(o, "\"%s\":%.6g,", key, isfinite(v) ? v : 0); }
static void whole(api_out_t *o, const char *key, long long v) { add(o, "\"%s\":%lld,", key, v); }
static void end(api_out_t *o, const char *close) {   // instead of the last comma
    if (o->len && o->body[o->len - 1] == ',') o->len--;
    add(o, "%s", close);
}
static void refuse(api_out_t *o, int status, const char *why) {
    o->status = status, o->len = 0;
    add(o, "{"), text(o, "error", why), end(o, "}");
}
static void fine(api_out_t *o) { o->len = 0, add(o, "{\"ok\":true}"); }

static model_t *s_m;                      // a copy, so the screen isn't held up while the answer is written
static void now(const api_in_t *in, api_out_t *o) {
    bar_status_t b;
    app_status(&b);
    claude_view_t c = {.five = {-1, 0}, .week = {-1, 0}};
    focus_t f = {0};
    screen_t page = S_HOME;
    bool asleep = false;
    uint32_t rev = 0, crests = 0;
    if (app_lock(2000)) {
        rev = scr_rev(), crests = scr_crests();
        scr_look(s_m, &c), page = scr_now(), asleep = scr_asleep(), f = focus_get(in->ms);
        app_unlock();
    }
    const model_t *m = s_m;
    text(o, "page", prefs_page_name(page)), whole(o, "rev", rev), whole(o, "crests", crests), yes(o, "asleep", asleep), yes(o, "off", b.off || b.face_down), yes(o, "face_down", b.face_down);
    whole(o, "utc", b.utc), whole(o, "tz", m->tz_offset), whole(o, "up", b.up);
    num(o, "battery", b.battery), whole(o, "rssi", b.rssi), whole(o, "light", b.light), num(o, "fps", b.fps), num(o, "draw", b.draw_ms);
    whole(o, "heap", b.heap), whole(o, "heap_low", b.heap_low), whole(o, "heap_big", b.heap_big), whole(o, "psram", b.psram);
    add(o, "\"music\":{");
    yes(o, "speaker", m->speaker), text(o, "where", m->music_where), text(o, "app", m->music_app), text(o, "title", m->music_title), text(o, "artist", m->music_artist);
    text(o, "state", m->music_state), yes(o, "bt", m->music_bt), num(o, "vol", m->music_vol), yes(o, "muted", m->music_muted);
    yes(o, "next", m->speaker_next), yes(o, "prev", m->speaker_prev), yes(o, "seek", m->speaker_seek);
    num(o, "dur", m->music_dur), num(o, "pos", m->music_pos + (m->music_at && !strcmp(m->music_state, "PLAYING") ? (in->ms - m->music_at) / 1000.0 : 0)), whole(o, "art", m->music_art);
    end(o, "},\"timer\":{");
    whole(o, "phase", f.phase), yes(o, "paused", f.paused), whole(o, "left", f.left), whole(o, "length", f.length), whole(o, "minutes", f.minutes), whole(o, "done", f.done_today);
    end(o, "},\"claude\":{");
    whole(o, "state", c.state), text(o, "project", c.project), whole(o, "five", c.five.left), whole(o, "week", c.week.left);
    end(o, "},\"weather\":{");
    yes(o, "ok", m->weather_ok), whole(o, "temp", m->temp), text(o, "label", m->weather_label), text(o, "note", m->place_note);
    end(o, "},\"football\":{");
    yes(o, "ok", m->fb_ok), text(o, "note", m->fb_note);
    end(o, "},\"calendar\":{");
    yes(o, "on", m->cal_configured), yes(o, "failed", m->cal_failed), whole(o, "events", m->n_events), whole(o, "holidays", m->n_holidays);
    end(o, "},\"planes\":{");
    yes(o, "ok", m->pl_ok), whole(o, "count", m->pl_count);
    end(o, "}");
}
static void state(const api_in_t *in, api_out_t *o) {
    bar_status_t b;
    app_status(&b);
    add(o, "{\"prefs\":");
    o->len += prefs_json(o->body + o->len, o->cap - o->len);
    add(o, ",\"set\":{");
    text(o, "town", g_set.town), yes(o, "town_ok", g_set.place_ok), text(o, "zone", g_set.tz);
    text(o, "team", g_set.team), yes(o, "team_ok", g_set.team_id[0]), text(o, "team_name", g_set.team_name);
    text(o, "speaker", g_set.speaker), yes(o, "calendar", g_set.ics[0]), yes(o, "flip", g_set.flip), yes(o, "claude", g_set.claude[0]);
    end(o, "},\"bar\":{");
    text(o, "ip", b.ip), text(o, "wifi", b.ssid), text(o, "version", b.version), whole(o, "guests", guests()), whole(o, "model", sizeof(model_t));
    end(o, "},\"now\":{");
    now(in, o);
    add(o, "}}");
}

// Everything the browser needs to draw the same screens: "DBL1", sizes, then what the bar knows.
static void live(const api_in_t *in, api_out_t *o) {
    bar_status_t b;
    app_status(&b);
    struct { char magic[4]; uint32_t head, model, view; int64_t utc, ms; float battery; uint8_t page, asleep, phase, paused; int32_t left_ms, minutes, done; uint32_t cover, crests; } h =
        {.magic = {'D', 'B', 'L', '1'}, .head = sizeof(h), .model = sizeof(model_t), .view = sizeof(claude_view_t), .utc = b.utc, .ms = in->ms, .battery = b.battery};
    if (!app_lock(2000)) {
        refuse(o, 503, "The bar is busy");
        return;
    }
    claude_view_t *c = (claude_view_t *)(o->body + sizeof(h) + sizeof(model_t));
    scr_look((model_t *)(o->body + sizeof(h)), c);
    focus_t f = focus_get(in->ms);
    h.page = (uint8_t)scr_now(), h.asleep = scr_asleep(), h.phase = (uint8_t)f.phase, h.paused = f.paused;
    h.left_ms = f.left * 1000, h.minutes = f.minutes, h.done = f.done_today, h.cover = scr_cover(NULL, NULL), h.crests = scr_crests();
    app_unlock();
    memcpy(o->body, &h, sizeof(h));
    o->type = "application/octet-stream", o->len = sizeof(h) + sizeof(model_t) + sizeof(claude_view_t);
}
static void cover(api_out_t *o) {         // id, colour, then ART x ART pixels
    uint32_t *to = (uint32_t *)o->body;
    if (!app_lock(2000)) return refuse(o, 503, "The bar is busy");
    to[0] = scr_cover(to + 2, to + 1);
    app_unlock();
    if (!to[0]) return refuse(o, 404, "No cover");
    o->type = "application/octet-stream", o->len = 8 + ART * ART * 4;
}
static void crest(int slot, api_out_t *o) {   // the club's number, then both sizes
    if (slot < 0 || slot >= CRESTS || !app_lock(2000)) return refuse(o, 404, "No crest");
    memset(o->body, 0, 12);
    bool ok = scr_crest_look(slot, o->body, (uint32_t *)(o->body + 12));
    app_unlock();
    if (!ok) return refuse(o, 404, "No crest");
    o->type = "application/octet-stream", o->len = 12 + (CREST * CREST + CREST_S * CREST_S) * 4;
}

// -- what you change -----------------------------------------------------------------
static bool plain(const char *s, size_t max) {
    if (strlen(s) > max) return false;
    for (const uint8_t *p = (const uint8_t *)s; *p; p++)
        if (*p < 32 || *p == 127) return false;
    return true;
}
static void set(const cJSON *j, api_out_t *o) {
    static const char *const OTHER[] = {"town", "team", "speaker", "calendar", "flip"};
    prefs_t was = g_prefs, next;
    const cJSON *v;
    char link[sizeof(g_set.ics)] = "";
    if (!app_lock(2000)) return refuse(o, 503, "The bar is busy");
    const char *bad = NULL;
    cJSON_ArrayForEach(v, j) {            // first everything on trial, so it's all or nothing
        const char *s = cJSON_IsString(v) ? v->valuestring : NULL;
        char n[16];
        bool other = false;
        for (int i = 0; i < 5; i++) other |= !strcmp(v->string, OTHER[i]);
        if (cJSON_IsNumber(v) && v->valuedouble == v->valueint) snprintf(n, sizeof(n), "%d", v->valueint), s = n;
        else if (cJSON_IsBool(v)) s = cJSON_IsTrue(v) ? "1" : "0";
        bool ok = s && (!other || cJSON_IsString(v) || !strcmp(v->string, "flip"));
        if (ok && !other) ok = prefs_set(v->string, s);
        else if (ok && !strcmp(v->string, "town")) ok = plain(s, sizeof(g_set.town) - 1) && s[0];
        else if (ok && !strcmp(v->string, "team")) ok = plain(s, sizeof(g_set.team) - 1);
        else if (ok && !strcmp(v->string, "speaker")) ok = plain(s, sizeof(g_set.speaker) - 1);
        else if (ok && !strcmp(v->string, "calendar")) {
            bool webcal = !strncmp(s, "webcal://", 9);
            ok = plain(s, sizeof(link) - 1) && snprintf(link, sizeof(link), "%s%s", webcal ? "https://" : "", s + (webcal ? 9 : 0)) < (int)sizeof(link);
            ok = ok && (!link[0] || webform_is_ical(link));
        }
        if (!ok) {
            bad = v->string;
            break;
        }
    }
    next = g_prefs;
    if (bad) g_prefs = was;
    else if (memcmp(&was, &next, sizeof(was))) scr_prefs();
    app_unlock();
    if (bad) {
        o->status = 400, o->len = 0;
        add(o, "{"), text(o, "error", !strcmp(bad, "calendar") ? "That link only works in a browser. Copy the secret address in iCal format: it ends in basic.ics." : "That isn't possible"), text(o, "bad", bad), end(o, "}");
        return;
    }
    if (was.radius != next.radius || was.holidays != next.holidays) sched_prefs();
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "town")) && strcmp(v->valuestring, g_set.town)) sched_town(v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "team")) && strcmp(v->valuestring, g_set.team)) sched_team(v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "calendar"))) sched_calendar(link);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "speaker")) && strcmp(v->valuestring, g_set.speaker)) cast_prefer(v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(j, "flip"))) g_set.flip = cJSON_IsTrue(v) || (cJSON_IsNumber(v) && v->valueint);
    memset(link, 0, sizeof(link));
    settings_touch();
    if (app_lock(2000)) scr_changed(), app_unlock();      // other browsers look again
    fine(o);
}

// Only {"key": value, ...}: nothing nested, so a strange body can't make the reader dig deep.
static cJSON *flat(const char *body, size_t max) {
    int deep = 0;
    bool in = false;
    if (strlen(body) > max) return NULL;
    for (const char *p = body; *p; p++) {
        if (in && *p == '\\' && p[1]) p++;
        else if (*p == '"') in = !in;
        else if (!in && (*p == '[' || (*p == '{' && deep++))) return NULL;
    }
    return cJSON_Parse(body);
}
static const char *str(const cJSON *j, const char *k) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}
static bool act(const api_in_t *in, const cJSON *j) {
    const char *d = str(j, "do"), *w = str(j, "what");
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(j, "v");
    float v = cJSON_IsNumber(n) && isfinite(n->valuedouble) ? (float)n->valuedouble : 0;
#define IS(a, b) (!strcmp(a, b))
    if (IS(d, "music")) {
        static const char *const C[] = {[M_TOGGLE] = "toggle", [M_NEXT] = "next", [M_PREV] = "prev", [M_VOLUME] = "volume", [M_MUTE] = "mute", [M_SEEK] = "seek"};
        for (int i = 0; i <= M_SEEK; i++)
            if (IS(w, C[i])) return cast_do((music_cmd_t)i, i == M_VOLUME ? (v < 0 ? 0 : v > 1 ? 1 : v) : v), true;
        return false;
    }
    if (IS(d, "restart")) return app_do(DO_RESTART), true;
    if (IS(d, "setup")) return app_do(DO_SETUP), true;
    if (IS(d, "turn")) return app_do(DO_TURN), true;
    if (IS(d, "forget")) return memset(s_guest, 0, sizeof(s_guest)), s_keep = true, settings_touch(), true;
    if (!app_lock(2000)) return false;
    bool ok = true;
    if (IS(d, "show")) {
        int p = prefs_page(w);
        ok = p >= 0 && g_prefs.slot[p] >= 0;
        if (ok) scr_show((screen_t)p);
    } else if (IS(d, "timer")) {
        if (IS(w, "toggle")) focus_toggle(in->ms);
        else if (IS(w, "stop")) focus_stop();
        else if (IS(w, "minutes") && v >= 1 && v <= 180) focus_stop(), focus_minutes((int)v);
        else ok = false;
    } else if (IS(d, "pet")) {
        ok = scr_pet(w);
    } else if (IS(d, "sleep")) scr_sleep(true);
    else if (IS(d, "wake")) scr_sleep(false);
    else if (IS(d, "try")) {              // what a pop-up looks like
        if (IS(w, "goal")) scr_banner("goal", "GOAL!", "This is what a goal looks like");
        else if (IS(w, "event")) scr_banner("event", "Something soon", "This is how it reminds you");
        else if (IS(w, "claude")) scr_banner("claude", "Claude needs you", "Just showing you how it looks");
        else if (IS(w, "timer")) scr_banner("focus", "Nice work!", "Take a few minutes off");
        else ok = false;
    } else if (IS(d, "reset")) {
        prefs_reset(), scr_prefs(), settings_touch();
    } else ok = false;
    app_unlock();
    if (ok && !IS(d, "sleep")) app_awake();
    if (ok && IS(d, "reset")) sched_prefs();
    return ok;
#undef IS
}

static const char TOO_MANY[] = "Too many tries. Wait a few minutes, or open it from the bar: hold a finger on its screen.";
void api_handle(const api_in_t *in, api_out_t *o) {
    o->status = 200, o->type = "application/json", o->len = 0, o->cookie[0] = 0;
    if (!s_m && !(s_m = heap_caps_calloc(1, sizeof(*s_m), MALLOC_CAP_SPIRAM))) return refuse(o, 500, "Out of memory");
    if (!api_host_ok(in->host)) return refuse(o, 421, "Wrong name");
    if (in->post && !origin_ok(in)) return refuse(o, 403, "Not from here");
    const char *p = in->path + 5;         // after "/api/"
    int who = in->inside && !in->post ? 0 : guest(in->cookie);
    if (!in->post && !strcmp(p, "hello")) {   // the only thing it tells strangers
        add(o, "{\"deskbar\":true,\"paired\":%s}", who >= 0 ? "true" : "false");
        return;
    }
    if (in->post && !strcmp(p, "pair")) {     // "show the code on the bar"
        if (in->ms < s_quiet) return refuse(o, 429, TOO_MANY);
        if (s_shown && in->ms - s_shown < 8000) return fine(o);   // it's there already
        if (in->ms - s_shown > 2 * QUIET_MS) s_asked = 0;
        if (++s_asked > ASKED) {
            s_asked = 0, s_quiet = in->ms + QUIET_MS;
            return refuse(o, 429, TOO_MANY);
        }
        api_pair(in->ms);
        return fine(o);
    }
    if (in->post && !strcmp(p, "login")) {
        cJSON *j = flat(in->body, 40);
        char code[7];
        snprintf(code, sizeof(code), "%s", str(j, "code"));
        bool shape = strlen(str(j, "code")) == 6 && s_code[0];
        cJSON_Delete(j);
        if (!s_code[0] || in->ms > s_code_end) return refuse(o, 401, "That code has run out. Ask the bar for a new one.");
        if (!shape || !same(code, s_code, 6)) {
            if (++s_tries >= TRIES) s_code[0] = 0;
            if (++s_wrong >= WRONG) s_code[0] = 0, s_wrong = 0, s_quiet = in->ms + QUIET_MS;   // a new code doesn't start this count again
            return refuse(o, 401, "That isn't the code on the bar");
        }
        s_code[0] = 0, s_wrong = s_asked = 0;
        if (who >= 0) s_guest[who].used = 0;             // one browser keeps one place,
        if (s_from >= 0) s_guest[s_from].used = 0;       // under both of the bar's addresses
        s_from = -1;
        let_in(o->cookie, sizeof(o->cookie));
        if (app_lock(2000)) scr_pair(NULL, NULL), app_unlock();
        return fine(o);
    }
    if (who < 0) return refuse(o, 401, "Not paired");
    if (!in->post) {
        if (!strcmp(p, "now")) add(o, "{"), now(in, o), add(o, "}");
        else if (!strcmp(p, "state")) state(in, o);
        else if (!strcmp(p, "live")) live(in, o);
        else if (!strcmp(p, "cover")) cover(o);
        else if (!strncmp(p, "crest/", 6)) crest(atoi(p + 6), o);
        else if (!strcmp(p, "speakers")) {    // asks around for a moment
            char n[8][40];
            int k = cast_look(n, 8);
            add(o, "{\"speakers\":[");
            for (int i = 0; i < k; i++) {
                size_t at = o->len;
                text(o, "", n[i]);            // "":"name",  -> keep only the value
                memmove(o->body + at, o->body + at + 3, o->len - at - 3), o->len -= 3;
            }
            end(o, "]}");
        } else refuse(o, 404, "Nothing here");
        return;
    }
    if (!strcmp(p, "logout")) {
        s_guest[who].used = 0, s_keep = true, settings_touch();
        snprintf(o->cookie, sizeof(o->cookie), "deskbar=; Max-Age=0; Path=/; HttpOnly; SameSite=Strict");
        return fine(o);
    }
    if (!strcmp(p, "code")) {                 // a code for another address of the same bar: not shown, works once
        fresh_code(in->ms), s_code_end = in->ms + 20000, s_from = who;
        add(o, "{"), text(o, "code", s_code), end(o, "}");
        return;
    }
    cJSON *j = flat(in->body, 2600);
    if (!cJSON_IsObject(j)) refuse(o, 400, "Can't read that");
    else if (!strcmp(p, "set")) set(j, o);
    else if (!strcmp(p, "do")) act(in, j) ? fine(o) : refuse(o, 400, "That isn't possible");
    else refuse(o, 404, "Nothing here");
    cJSON_Delete(j);
}
