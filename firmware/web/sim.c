// The bar's own screens in a browser: the same C files as in the bar, compiled for
// the web and drawn twice as sharp. twin.js talks to this.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cat.h"
#include "claude.h"
#include "critter.h"
#include "focus.h"
#include "gfx.h"
#include "prefs.h"
#include "qrcodegen.h"
#include "rules.h"
#include "screens.h"


#define OUT(name) __attribute__((export_name(#name)))
__attribute__((import_module("js"), import_name("music"))) void js_music(int cmd, float v);
__attribute__((import_module("js"), import_name("todo"))) void js_todo(int what);

static model_t M;
static env_t E = {.battery = 3.98f, .wifi = W_OK, .ap_name = "Deskbar-setup", .ap_pass = "12345678", .ssid = "Home", .problem = "", .claude = {.five = {-1, 0}, .week = {-1, 0}}};
static uint8_t *s_out;                     // PW x PH, red green blue 255
static char s_word[4096];                  // for passing words
static bool s_rules = true;                // it changes page by itself; off while it copies a real bar

void app_music(music_cmd_t c, float v) { js_music(c, v); }
void app_do(todo_t t) { js_todo(t); }
bool app_qr(const char *text, uint8_t *bits, int max, int *size) {
    static uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(6)], qr[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    if (!qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_MEDIUM, 1, 6, qrcodegen_Mask_AUTO, true)) return false;
    int n = qrcodegen_getSize(qr);
    if (n * n > max) return false;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) bits[y * n + x] = qrcodegen_getModule(qr, x, y);
    *size = n;
    return true;
}

OUT(alloc) void *sim_alloc(int n) { return malloc(n); }
OUT(word) char *sim_word(void) { return s_word; }
OUT(scale) int sim_scale(void) { return GS; }
OUT(init) int sim_init(const uint8_t *medium, const uint8_t *bold, uint32_t seed) {
    prefs_reset();
    if (!(s_out = malloc(PW * PH * 4)) || !g_init(medium, bold)) return 0;
    scr_init(seed), scr_model(&M);
    return 1;
}

// -- settings: "key", 0, "value" in the word buffer
OUT(set) int sim_set(void) { return prefs_set(s_word, s_word + strlen(s_word) + 1); }
OUT(prefs) void sim_prefs(void) { scr_prefs(); }
OUT(prefs_reset) void sim_prefs_reset(void) { prefs_reset(), scr_prefs(); }
OUT(prefs_json) int sim_prefs_json(void) { return prefs_json(s_word, sizeof(s_word)); }

// -- time goes on
OUT(rules) void sim_rules(int on) { s_rules = on; }
OUT(slope) void sim_slope(float slope, int held) { E.slope = slope, E.held = held; }
OUT(shake) void sim_shake(void) { E.shook = true; }
OUT(knock) void sim_knock(void) { E.knock = true; }
OUT(band) float *sim_band(void) { return E.band; }
OUT(mic) void sim_mic(int on) { E.mic = on; }
OUT(battery) void sim_battery(float v) { E.battery = v; }
OUT(wifi) void sim_wifi(int w) { E.wifi = (wifi_view_t)w; }
OUT(touch) void sim_touch(int down, float x, float y) { scr_touch(down, x, y); }
static int s_done, s_claudes;              // focus finished; Claude's own state is used, not the copy
static int64_t s_seen_ms;
static int s_seen_secs;
OUT(step) void sim_step(double utc, double ms, float dt) {
    E.utc = (int64_t)utc, E.ms = (int64_t)ms;
    int day = (int)((E.utc + M.tz_offset) / 86400);
    if (s_rules && (s_done = focus_tick(E.ms, day)) && g_prefs.pop_timer)
        scr_banner("focus", s_done == 1 ? "Nice work!" : "Break's over", s_done == 1 ? "Take a few minutes off" : "Ready when you are");
    if (s_claudes) E.claude = claude_look(E.ms, day, E.utc);
    else if (E.claude.state == C_WORK) {     // a real bar's view is only fetched when it changes: count on
        if (!s_seen_ms) s_seen_ms = E.ms, s_seen_secs = E.claude.secs;
        E.claude.secs = s_seen_secs + (int)((E.ms - s_seen_ms) / 1000);
    }
    if (s_rules) scr_rules(&E);
    scr_frame(&E, dt);
    E.shook = E.knock = false;
}
OUT(pixels) const uint8_t *sim_pixels(void) {
    uint32_t *o = (uint32_t *)s_out;
    for (int i = 0; i < PW * PH; i++) {
        uint32_t c = g_px[i];
        o[i] = 0xff000000 | (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff);
    }
    return s_out;
}

OUT(page) int sim_page(void) { return scr_now(); }
OUT(asleep) int sim_asleep(void) { return scr_asleep(); }
OUT(busy) int sim_busy(void) { return scr_busy(); }
OUT(pairing) int sim_pairing(void) { return scr_pairing(); }
OUT(go) void sim_go(int page) { scr_go((screen_t)page); }
OUT(show) void sim_show(int page) { scr_show((screen_t)page); }
OUT(turn) void sim_turn(int dir) { scr_step(dir); }
OUT(sleep) void sim_sleep(int on) { scr_sleep(on); }
extern int scr_bare;
OUT(bare) void sim_bare(int what) { scr_bare = what; }   // leaves out Home's words (1), the pet (2), Claude's creature (4)
OUT(pet) int sim_pet(void) { return scr_pet(s_word); }
OUT(pet_act) int sim_pet_act(void) { return cat_act(); }
OUT(pet_x) float sim_pet_x(void) { return cat_x(); }
OUT(coats) int sim_coats(int pet) { return cat_coats(pet); }
OUT(banner) void sim_banner(void) {        // "kind", 0, "title", 0, "body"
    const char *t = s_word + strlen(s_word) + 1;
    scr_banner(s_word, t, t + strlen(t) + 1);
}
OUT(pair) void sim_pair(void) { *s_word ? scr_pair(s_word, s_word + strlen(s_word) + 1) : scr_pair(NULL, NULL); }

// -- the timer
OUT(focus) int sim_focus(int what) {       // phase, paused, seconds left, length, minutes, done today
    focus_t f = focus_get(E.ms);
    return what == 0 ? (int)f.phase : what == 1 ? f.paused : what == 2 ? f.left : what == 3 ? f.length : what == 4 ? f.minutes : f.done_today;
}
OUT(focus_toggle) void sim_focus_toggle(void) { focus_toggle(E.ms); }
OUT(focus_stop) void sim_focus_stop(void) { focus_stop(); }
OUT(focus_minutes) void sim_focus_minutes(int m) { focus_stop(), focus_minutes(m); }
OUT(focus_put) void sim_focus_put(int phase, int paused, int left_ms, int length, int minutes, int done) { focus_put((focus_phase_t)phase, paused, left_ms, length, minutes, done, E.ms); }

// -- what the bar knows: copied from a real one, or made up below
OUT(model) model_t *sim_model(void) { return &M; }
OUT(model_size) int sim_model_size(void) { return sizeof(M); }
OUT(model_done) void sim_model_done(void) { scr_model(&M), s_seen_ms = 0; }
OUT(view) claude_view_t *sim_view(void) { return &E.claude; }
OUT(view_size) int sim_view_size(void) { return sizeof(claude_view_t); }
OUT(art) void sim_art(uint32_t id, const uint32_t *px, uint32_t tint) { scr_art(id, px, tint), free((void *)px); }   // lent with alloc()
OUT(crest) void sim_crest(int slot, const uint32_t *px) { scr_crest(slot, s_word, px, px + CREST * GS * CREST * GS), free((void *)px); }

// -- a picture of one thing, see-through around it: draw it on black and on white
static uint32_t *cut(int w, int h, void (*draw)(void)) {   // w x h pixels from the top left; premultiplied ARGB
    uint32_t *o = malloc(w * h * 4);
    for (int k = 0; k < 2; k++) {
        g_rect(0, 0, GW, GH, k ? 0xffffff : 0, 1);
        draw();
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint32_t c = g_px[y * PW + x], b = o[y * w + x];
                if (!k) { o[y * w + x] = c; continue; }
                int a = 255 - ((int)(c >> 8 & 255) - (int)(b >> 8 & 255));
                o[y * w + x] = (uint32_t)(a < 0 ? 0 : a > 255 ? 255 : a) << 24 | b;
            }
    }
    return o;
}
static struct { int act; float t, s; bool left; } S;
static void one_pet(void) { cat_draw_at(80, 158, S.s, (cat_act_t)S.act, S.t, S.left, 1); }
static void one_critter(void) { critter_draw_at(80, 150, S.s, (critter_act_t)S.act, S.t, S.left, 1); }
// 160 x 172 of the bar's pixels (twice as many here), red green blue alpha for a canvas. Frees the last one.
OUT(sprite) uint8_t *sim_sprite(int critter, int pet, int coat, int act, float t, float size, int left) {
    static uint32_t *last;
    int32_t was[2] = {g_prefs.pet, g_prefs.coat};
    g_prefs.pet = pet, g_prefs.coat = coat;
    S.act = act, S.t = t, S.s = size, S.left = left;
    free(last);
    last = cut(160 * GS, GH * GS, critter ? one_critter : one_pet);
    g_prefs.pet = was[0], g_prefs.coat = was[1];
    for (int i = 0; i < 160 * GS * GH * GS; i++) {   // canvases want the colours not multiplied
        uint32_t c = last[i], a = c >> 24, r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
        if (a) r = r * 255 / a, g = g * 255 / a, b = b * 255 / a;
        last[i] = a << 24 | (b > 255 ? 255 : b) << 16 | (g > 255 ? 255 : g) << 8 | (r > 255 ? 255 : r);
    }
    return (uint8_t *)last;
}

// == a bar with something to show, for the website: nothing in it is real ==================
enum { SONGS = 4 };
static const struct { const char *title, *artist, *app; int secs; uint32_t tint; } SONG[SONGS] = {
    {"Slow Sun", "The Example Band", "Music", 214, 0xe0713f}, {"Paper Boats", "Lina Moreau", "Music", 187, 0x2f8f9d},
    {"Night Tram", "Glasshouse", "Music", 242, 0x6b4fd0}, {"Kites", "North Pier", "Music", 201, 0xd0527c}};
static int s_song;
static void cover0(void) {                 // a big sun over dunes
    g_vgrad(0, 172, 0xffb36b, 0xd9483b);
    g_circle(70, 66, 36, 0xffe7b0, 1);
    for (int i = 0; i < 4; i++) g_rect(0, 70 + i * 9, 140, 2 + i, 0xe8684a, .9f);
    g_ellipse(30, 142, 80, 38, -.12f, 0x7a2447, 1), g_ellipse(122, 146, 70, 34, .1f, 0x4f1740, 1);
}
static void cover1(void) {
    g_vgrad(0, 172, 0xbfe8e2, 0x2f8f9d);
    for (int i = 0; i < 5; i++) for (int x = -1; x < 6; x++) g_arc(x * 28 + (i % 2) * 14 + 14, 92 + i * 12, 14, 2.4f, .25f, .75f, 0xffffff, .35f + i * .08f);
    for (int i = 0; i < 2; i++) {
        float x = 46 + i * 48, y = 70 + i * 16;
        g_tri(x - 22, y, x + 22, y, x + 13, y + 13, 0xf7f3e8, 1), g_tri(x - 22, y, x - 13, y + 13, x + 13, y + 13, 0xe3dcc8, 1), g_tri(x - 3, y - 2, x + 14, y - 2, x + 3, y - 26, 0xff8a5c, 1);
    }
}
static void cover2(void) {
    g_vgrad(0, 172, 0x14123a, 0x5a3fb8);
    for (int i = 0; i < 26; i++) g_circle((i * 53) % 140, (i * 37) % 66, .8f + i % 3 * .4f, 0xffffff, .8f);
    g_circle(104, 32, 13, 0xffe9b8, 1), g_circle(98, 28, 12, 0x1f1a50, 1);
    for (int i = 0; i < 7; i++) g_rect(i * 21 - 4, 84 - (i * 29) % 34, 17, 90, 0x0d0b2a, 1);
    for (int i = 0; i < 20; i++) g_rect((i * 47) % 134, 70 + (i * 23) % 40, 3, 4, 0xffc861, .9f);
    g_rrect(14, 104, 100, 24, 7, 0xf0553f, 1), g_rect(0, 130, 140, 2, 0x9b8df0, 1);
    for (int i = 0; i < 6; i++) g_rrect(20 + i * 15.5f, 109, 11, 9, 2, 0xffe9b8, 1);
}
static void cover3(void) {
    g_vgrad(0, 172, 0xf7a8b8, 0xffe1c7);
    static const uint32_t C[] = {0xd0527c, 0x4c6fd6, 0xf2b84b};
    for (int i = 0; i < 3; i++) {
        float x = 34 + i * 38, y = 42 + (i % 2) * 28;
        for (int k = 0; k < 9; k++) g_circle(x + 6 * sinf(k * .9f + i), y + 24 + k * 7, 1.3f, C[i], .8f);
        g_tri(x, y - 24, x + 17, y, x, y + 26, C[i], 1), g_tri(x, y - 24, x - 17, y, x, y + 26, g_mix(C[i], 0xffffff, .35f), 1);
    }
    g_ellipse(70, 152, 110, 26, 0, 0x5b8f6b, 1);
}
OUT(song) void sim_song(int n) {           // the next one starts
    static void (*const COVER[SONGS])(void) = {cover0, cover1, cover2, cover3};
    int a = ART * GS;
    s_song = (n % SONGS + SONGS) % SONGS;
    uint32_t *px = malloc(a * a * 4);
    COVER[s_song]();
    for (int y = 0; y < a; y++)
        for (int x = 0; x < a; x++) px[y * a + x] = 0xff000000 | g_px[y * PW + x];
    scr_art(100 + s_song, px, SONG[s_song].tint), free(px);
    M.speaker = M.speaker_next = M.speaker_prev = M.speaker_seek = true, M.music_bt = false;
    M.music_art = 100 + s_song, M.music_dur = SONG[s_song].secs, M.music_pos = 0, M.music_at = E.ms;
    strcpy(M.music_where, "Kitchen speaker"), strcpy(M.music_app, SONG[s_song].app), strcpy(M.music_title, SONG[s_song].title), strcpy(M.music_artist, SONG[s_song].artist);
    if (!M.music_state[0]) strcpy(M.music_state, "PAUSED");
    if (!M.music_vol) M.music_vol = .42f;
    scr_model(&M);
}
OUT(song_is) int sim_song_is(void) { return s_song; }
OUT(player) void sim_player(int cmd, float v) {   // as the speaker would answer. -1: play, -2: pause, -3: no music at all
    bool on = !strcmp(M.music_state, "PLAYING");
    if (on) M.music_pos += (E.ms - M.music_at) / 1000.0f;
    M.music_at = E.ms;
    if (cmd == M_NEXT) { sim_song(s_song + 1); return; }
    if (cmd == M_PREV) { sim_song(M.music_pos > 4 ? s_song : s_song + SONGS - 1); return; }
    if (cmd == M_TOGGLE || cmd == -1 || cmd == -2) strcpy(M.music_state, cmd == -1 || (cmd == M_TOGGLE && !on) ? "PLAYING" : "PAUSED");
    if (cmd == -3) M.music_state[0] = M.music_title[0] = M.music_artist[0] = 0, M.music_art = 0, M.speaker = false;
    if (cmd == M_VOLUME) M.music_vol = v, M.music_muted = false;
    if (cmd == M_MUTE) M.music_muted = v != 0;
    if (cmd == M_SEEK) M.music_pos = v;
    scr_model(&M);
}
OUT(player_is) float sim_player_is(int what) {   // playing, position, length, volume
    bool on = !strcmp(M.music_state, "PLAYING");
    return what == 0 ? on : what == 1 ? M.music_pos + (on ? (E.ms - M.music_at) / 1000.0f : 0) : what == 2 ? M.music_dur : M.music_vol;
}

static const struct { const char *id, *abbr, *name; uint32_t a, b; int mark; } CLUB[] = {
    {"h", "BAY", "Bayside", 0x1c4fa1, 0xf4f6fb, 0}, {"n", "NOR", "Northgate", 0xb3202c, 0xffd23f, 1}, {"r", "RIV", "Riverside", 0x12805c, 0xf4f6fb, 2},
    {"e", "EAS", "Eastmoor", 0x15161c, 0xf7941d, 3}, {"l", "LAK", "Lakeview", 0x6a4bc4, 0xbfe3ff, 0}, {"w", "WES", "Westbury", 0x7a1f3d, 0x9ad4f0, 1}};
static int s_club;
static void badge_(void) {                 // a shield with a simple mark
    uint32_t a = CLUB[s_club].a, b = CLUB[s_club].b;
    float w = 29;
    for (int k = 0; k < 2; k++) {          // a rim, then the field
        uint32_t c = k ? a : g_mix(b, 0xffffff, .2f);
        float i = k * 3.4f;
        g_rrect(36 - w + i, 5 + i, 2 * w - 2 * i, 34, 6 - i * .8f, c, 1);
        g_ellipse(36, 34, w - i, 33 - i, 0, c, 1);
    }
    if (CLUB[s_club].mark == 0) for (int i = 0; i < 3; i++) g_rrect(18, 27 + i * 9, 36 - i * 5, 4.4f, 2.2f, b, 1);
    if (CLUB[s_club].mark == 1) g_tri(36, 14, 52, 40, 20, 40, b, 1), g_circle(36, 48, 4.4f, b, 1);
    if (CLUB[s_club].mark == 2) g_circle(36, 32, 14, b, 1), g_circle(36, 32, 8.6f, a, 1), g_circle(36, 32, 4, b, 1);
    if (CLUB[s_club].mark == 3) g_limb(23, 18, 3.4f, 49, 48, 3.4f, b, 1), g_limb(49, 18, 3.4f, 23, 48, 3.4f, b, 1);
}
static void crests(void) {
    int n = CREST * GS, m = CREST_S * GS;
    uint32_t *small = malloc((n * n + m * m) * 4);
    for (s_club = 0; s_club < 6; s_club++) {
        uint32_t *c = cut(n, n, badge_);
        memcpy(small, c, n * n * 4);
        for (int y = 0; y < m; y++)        // the small one: four by four into one
            for (int x = 0; x < m; x++) {
                int s[4] = {0};
                for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) s[k] += c[(y * 4 + j) * n + x * 4 + i] >> (k * 8) & 255;
                small[n * n + y * m + x] = (uint32_t)(s[3] / 16) << 24 | (uint32_t)(s[2] / 16) << 16 | (uint32_t)(s[1] / 16) << 8 | (uint32_t)(s[0] / 16);
            }
        scr_crest(s_club, CLUB[s_club].id, small, small + n * n);
        free(c);
    }
    free(small);
}
static void side(match_t *m, bool away, int c, int score) {
    strcpy(away ? m->away : m->home, CLUB[c].abbr), strcpy(away ? m->away_name : m->home_name, CLUB[c].name), strcpy(away ? m->away_id : m->home_id, CLUB[c].id);
    if (away) m->away_rgb = CLUB[c].a, m->away_score = score; else m->home_rgb = CLUB[c].a, m->home_score = score;
}
static match_t game(int h, int a, int hs, int as, const char *state, int64_t start, const char *clock) {
    match_t m = {.valid = true, .start = start};
    side(&m, false, h, hs), side(&m, true, a, as);
    strcpy(m.league, "Premier Division"), strcpy(m.state, state), strcpy(m.clock, clock), strcpy(m.detail, state[1] == 'r' ? "" : clock);
    return m;
}
// 0: the match is on tomorrow, 1: it's being played, 2: 1 - 0, 3: 2 - 0, 4: it has just begun
OUT(match) void sim_match(int what) {
    int64_t t = E.utc - E.utc % 3600;
    M.fb_ok = true, M.fb_live = what > 0, strcpy(M.fb_team, CLUB[0].name), M.fb_match = (match_t){0};
    M.fb_next = game(0, 1, -1, -1, "pre", t + 26 * 3600, "");
    M.fb_last = game(3, 0, 1, 2, "post", t - 5 * 86400, "FT");
    if (what == 4) M.fb_match = game(0, 1, 0, 0, "in", E.utc - 20, "1'");
    else if (what) M.fb_match = game(0, 1, what - 1, 0, "in", E.utc - 62 * 60, what > 1 ? "67'" : "62'");
    M.fb_table_n = 5, M.fb_table_size = 20, M.fb_table_rank = 2, strcpy(M.fb_table_league, "Premier Division");
    static const int T[5][4] = {{3, 17, 25, 40}, {0, 17, 22, 38}, {1, 17, 14, 35}, {4, 17, 9, 31}, {2, 16, 7, 29}};
    for (int i = 0; i < 5; i++) {
        M.fb_table[i].rank = i + 1, M.fb_table[i].played = T[i][1], M.fb_table[i].gd = T[i][2], M.fb_table[i].points = T[i][3], M.fb_table[i].mine = T[i][0] == 0;
        strcpy(M.fb_table[i].abbr, CLUB[T[i][0]].abbr), strcpy(M.fb_table[i].name, CLUB[T[i][0]].name), strcpy(M.fb_table[i].id, CLUB[T[i][0]].id);
    }
    scr_model(&M);
}
static void plane(int i, const char *cs, const char *type, const char *to, int alt, int bearing, int track, float dist) {
    strcpy(M.pl_list[i].callsign, cs), strcpy(M.pl_list[i].type, type), strcpy(M.pl_list[i].to, to), M.pl_list[i].alt = alt, M.pl_list[i].bearing = bearing, M.pl_list[i].track = track, M.pl_list[i].dist = dist;
}
OUT(weather) void sim_weather(int temp) {  // "icon", 0, "words"
    strcpy(M.weather_icon, s_word), strcpy(M.weather_label, s_word + strlen(s_word) + 1), M.temp = temp, M.feels = temp - 2;
    scr_model(&M);
}
OUT(demo) void sim_demo(double utc, double ms, int tz_offset) {
    E.utc = (int64_t)utc, E.ms = (int64_t)ms;
    memset(&M, 0, sizeof(M));
    M.tz_offset = tz_offset;
    int64_t midnight = E.utc + tz_offset - (E.utc + tz_offset) % 86400 - tz_offset, day = 86400, now = E.utc;
    M.weather_ok = M.is_day = true, M.temp = 18, M.feels = 17, M.high = 21, M.low = 12, M.wind = 14, M.rain3h = 10;
    strcpy(M.sunrise, "06:40"), strcpy(M.sunset, "20:20"), strcpy(M.weather_icon, "partly"), strcpy(M.weather_label, "Partly cloudy");
    static const char *const D[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"}, *const I[] = {"clear", "rain", "partly"};
    int wd = (int)(((E.utc + tz_offset) / 86400 + 4) % 7);
    for (int i = 0; i < 3; i++) strcpy(M.wx_days[i].day, D[(wd + 1 + i) % 7]), strcpy(M.wx_days[i].icon, I[i]), M.wx_days[i].high = 23 - i * 3, M.wx_days[i].low = 13 - i, M.wx_days[i].rain = i == 1 ? 80 : 10 + i * 5;
    M.n_wx_days = 3;
    M.cal_configured = true, M.n_events = 4;
    static const struct { const char *t, *l; int day, h, m, len; } EV[] = {{"Design review", "Online", 0, 0, 0, 45}, {"Dentist", "Main Street", 1, 9, 30, 30}, {"Dinner with Sam", "Corner Bistro", 1, 19, 0, 120}, {"Flight to Lisbon", "Terminal 2", 3, 7, 45, 160}};
    for (int i = 0; i < 4; i++) {
        strcpy(M.events[i].title, EV[i].t), strcpy(M.events[i].location, EV[i].l);
        M.events[i].start = i ? midnight + EV[i].day * day + EV[i].h * 3600 + EV[i].m * 60 : now - now % 900 + 45 * 60;
        M.events[i].end = M.events[i].start + EV[i].len * 60;
    }
    M.holidays_on = true, M.n_holidays = 1, strcpy(M.holidays[0].title, "New Year's Day");
    int y;
    { int64_t d = (E.utc + tz_offset) / 86400; y = 1970; while (d >= 365 + (y % 4 == 0)) d -= 365 + (y % 4 == 0), y++; int64_t jan = 0; for (int k = 1970; k <= y; k++) jan += 365 + (k % 4 == 0); M.holidays[0].start = jan * 86400; }
    M.pl_ok = true, M.pl_count = 7, M.pl_ground = 2, M.pl_radius = 25, M.pl_source[0] = 0;
    M.pl_near.valid = true, strcpy(M.pl_near.callsign, "SKY482"), strcpy(M.pl_near.airline, "Skylark Air"), strcpy(M.pl_near.type_name, "Airbus A320"), strcpy(M.pl_near.from, "LIS"), strcpy(M.pl_near.to, "AMS");
    strcpy(M.pl_near.from_city, "Lisbon"), strcpy(M.pl_near.to_city, "Amsterdam"), strcpy(M.pl_near.dir, "NE"), M.pl_near.alt = 11400, M.pl_near.climb = 1600, M.pl_near.speed = 318, M.pl_near.bearing = 48, M.pl_near.track = 24, M.pl_near.dist = 4.2f;
    plane(0, "SKY482", "A320", "AMS", 11400, 48, 24, 4.2f), plane(1, "NWD17", "B738", "OSL", 31000, 120, 350, 9.6f), plane(2, "BLU905", "A21N", "LIS", 6200, 205, 190, 12.1f), plane(3, "KTE33", "E190", "", 2900, 282, 95, 15.4f);
    plane(4, "SKY76", "A320", "CDG", 27000, 330, 140, 18.8f), plane(5, "PNE210", "AT76", "", 14800, 78, 265, 21.3f), M.pl_n = 6;
    crests(), sim_match(0), sim_song(0);
}

// -- Claude, as your laptop would tell it: kind as in claude.h, five and week: percent left
OUT(claude) void sim_claude(int kind, int five, int week, int session) {
    static int64_t t = 1000;
    claude_msg_t m = {.session = (uint32_t)(session + 1) << 8, .kind = (char)kind, .t = t += 100, .five = {five, five < 0 ? 0 : E.utc + 2 * 3600 + 1500}, .week = {week, week < 0 ? 0 : E.utc + 4 * 86400}};
    snprintf(m.project, sizeof(m.project), "%s", s_word);
    s_claudes = 1;
    bool asks = claude_event(&m, E.ms, (int)((E.utc + M.tz_offset) / 86400));
    if (asks && g_prefs.pop_claude && scr_now() != S_CLAUDE && !scr_asleep()) scr_banner("claude", "Claude needs you", m.project);
}
OUT(claude_reset) void sim_claude_reset(void) { claude_reset(), s_claudes = 0, E.claude = (claude_view_t){.five = {-1, 0}, .week = {-1, 0}}; }
OUT(event) void sim_event(void) {          // the next one starts in ten minutes
    M.events[0].start = E.utc + 600, M.events[0].end = E.utc + 3300;
    scr_model(&M), scr_event(M.events[0].start);
}
