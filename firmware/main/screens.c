#include "screens.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cat.h"
#include "critter.h"
#include "esp_heap_caps.h"
#include "focus.h"
#include "gfx.h"
#include "prefs.h"
#include "rules.h"
#include "tz.h"

#define WHITE 0xffffff
#define TEXT 0xf3f5fa
#define SOFT 0xa7afc2
#define DIM 0x6d768c
#define CARD 0x1a2030
#define AMBER 0xffb454
#define GREEN 0x46d39a
#define RED 0xff6b6b
#define BLUE 0x5db2ff
#define VIOLET 0xa78bfa
#define PI 3.14159265f
#define P g_prefs

#define ARTP (ART * GS)           // in pixels
#define CRESTP (CREST * GS)
#define CRESTP_S (CREST_S * GS)

static model_t M;
static env_t E;
static screen_t s_cur;
static float s_pos;               // where the strip of screens is, in screens
static float s_time;              // seconds, for animation
static bool s_down, s_drag, s_was_down;
static int64_t s_down_t;          // when the finger came down
static float s_x0, s_y0, s_lx, s_vx, s_pos0;
static struct { char kind[20], title[48], body[96]; float t; } s_ban;
static char s_msg_t[48], s_msg_b[96];
static bool s_msg;
static uint32_t *s_sky;           // the painted background of Home
static int s_sky_key = -1;
static float s_band[14], s_peak[14];
static int64_t s_soon;            // start of the event that's about to begin

static const char *const WD[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
static const char *const MO[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};

typedef struct { int y, mo, d, h, mi, s, wd; int64_t day; } loc_t;
static loc_t local(int64_t utc) {
    int64_t w = utc + M.tz_offset;
    loc_t l = {.day = w / 86400, .h = (int)(w % 86400 / 3600), .mi = (int)(w % 3600 / 60), .s = (int)(w % 60)};
    civil_from_days(l.day, &l.y, &l.mo, &l.d);
    l.wd = civil_weekday(l.day);
    return l;
}
static void hhmm(char *o, size_t n, int h, int m, bool tail) {   // 20:05, or 8:05 pm
    if (!P.clock12) snprintf(o, n, "%02d:%02d", h, m);
    else snprintf(o, n, "%d:%02d%s", (h + 11) % 12 + 1, m, !tail ? "" : h < 12 ? " am" : " pm");
}
static int deg(int c) { return P.fahrenheit ? (int)lroundf(c * 1.8f + 32) : c; }
static float far_off(float nm) { return nm * (P.miles ? 1.15078f : 1.852f); }   // nautical miles to yours
static const char *unit(void) { return P.miles ? "mi" : "km"; }
static void when(int64_t utc, bool time, char *o, size_t n) {
    loc_t l = local(utc), now = local(E.utc);
    int d = (int)(l.day - now.day);
    char day[24];
    if (d == 0) strcpy(day, "Today");
    else if (d == 1) strcpy(day, "Tomorrow");
    else if (d > 1 && d < 7) snprintf(day, sizeof(day), "%s", WD[l.wd]);
    else snprintf(day, sizeof(day), "%.3s %d %.3s", WD[l.wd], l.d, MO[l.mo - 1]);
    char t[12] = "";
    if (time) hhmm(t, sizeof(t), l.h, l.mi, true);
    snprintf(o, n, "%s%s%s", day, time ? " " : "", t);
}
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float ease3(float t) { return t * t * (3 - 2 * t); }

// digits on a fixed grid, so a running clock doesn't wobble
static float digits(font_t f, float size, float x, float y, uint32_t c, float a, const char *s) {
    float w = 0;
    for (char d[2] = "0"; d[0] <= '9'; d[0]++) w = fmaxf(w, g_text_w(f, size, d));
    float start = x;
    for (; *s; s++) {
        char one[2] = {*s, 0};
        float cw = *s >= '0' && *s <= '9' ? w : g_text_w(f, size, one) * 1.05f;
        g_text(f, size, x + cw / 2, y - (*s == ':' ? size * .06f : 0), A_MID, c, a, one, 0);
        x += cw;
    }
    return x - start;
}

// -- weather pictures ---------------------------------------------------------------
static void sun(float x, float y, float r, float t) {
    for (int i = 0; i < 8; i++) {
        float a = i * PI / 4 + t * .25f, c = cosf(a), s = sinf(a);
        g_limb(x + c * r * 1.45f, y + s * r * 1.45f, r * .13f, x + c * r * 1.85f, y + s * r * 1.85f, r * .13f, 0xffc94d, 1);
    }
    g_circle(x, y, r, 0xffc94d, 1);
}
static void drops(float x, float y, float s, int n, bool snow, float t) {
    for (int i = 0; i < n; i++) {
        float u = fmodf(t * (snow ? .5f : 1.3f) + i * .37f, 1), dx = (i - (n - 1) / 2.0f) * 9 * s, yy = y + (10 + 14 * u) * s, a = u < .8f ? 1 : (1 - u) * 5;
        if (snow) g_circle(x + dx + 2 * s * sinf(u * 6 + i), yy, 2 * s, WHITE, a);
        else g_limb(x + dx, yy, 1.35f * s, x + dx - 1.8f * s, yy + 5 * s, 1.35f * s, 0x6cc0ff, a);
    }
}
static void wx_icon(const char *k, bool day, float x, float y, float s, float t) {
#define IS(n) (!strcmp(k, n))
    float dx = 1.5f * s * sinf(t * .8f);
    if (IS("clear")) {
        if (day) sun(x, y, 11 * s, t);
        else g_crescent(x, y, 13 * s, 0xf4edd2, 1);
    } else if (IS("partly") || IS("showers")) {
        if (day) sun(x + 9 * s, y - 8 * s, 8.5f * s, t);
        else g_crescent(x + 8 * s, y - 9 * s, 10 * s, 0xf4edd2, 1);
        g_cloud(x - 2 * s + dx, y + 3 * s, .92f * s, 0xe9eef7, 1);
        if (IS("showers")) drops(x - 2 * s, y + 3 * s, .9f * s, 3, false, t);
    } else if (IS("fog")) {
        g_cloud(x + dx, y - 4 * s, .9f * s, 0xc3cad8, 1);
        for (int i = 0; i < 2; i++) g_limb(x - 14 * s + dx * (i ? -1 : 1), y + (11 + i * 6) * s, 1.5f * s, x + 14 * s + dx * (i ? -1 : 1), y + (11 + i * 6) * s, 1.5f * s, 0xc3cad8, .8f);
    } else {
        bool dark = IS("rain") || IS("storm");
        g_cloud(x + 7 * s - dx, y - 7 * s, .72f * s, dark ? 0x6d7890 : 0x9aa6bd, 1);
        g_cloud(x - 2 * s + dx, y - 1 * s, .95f * s, dark ? 0xb4bfd3 : 0xe6ebf5, 1);
        if (IS("drizzle")) drops(x, y, .9f * s, 2, false, t * .8f);
        if (IS("rain")) drops(x, y, s, 4, false, t);
        if (IS("snow")) drops(x, y, s, 4, true, t);
        if (IS("storm")) {
            float f = fmodf(t, 2.6f) < .12f ? 1 : .85f;
            g_tri(x + 3 * s, y + 6 * s, x - 6 * s, y + 18 * s, x + 1 * s, y + 17 * s, 0xffd65a, f);
            g_tri(x - 2 * s, y + 25 * s, x + 7 * s, y + 13 * s, x - 1 * s, y + 14 * s, 0xffd65a, f);
        }
    }
#undef IS
}

// -- Home: a little world with today's sky ------------------------------------------
static float sun_minutes(const char *s, float def) {
    int h, m;
    return sscanf(s, "%d:%d", &h, &m) == 2 ? h * 60 + m : def;
}
static float s_light = 1, s_dayf = 1, s_sunx, s_suny;  // how light it is outside, 0..1

static float hill(float x, int k) {
    return k == 0 ? 116 - 9 * sinf(x * .0105f + .6f) - 5 * sinf(x * .023f + 2) :
           k == 1 ? 130 - 7 * sinf(x * .0083f + 2.6f) - 4 * sinf(x * .021f) : 146 - 2.5f * sinf(x * .012f + 1);
}

static int s_from, s_to = PW, s_off;  // the part of the picture this screen shows while sliding, in pixels
static void blit(const uint32_t *from) {
    int x0 = s_from < s_off ? s_off : s_from, x1 = s_to > PW + s_off ? PW + s_off : s_to;
    for (int y = 0; x1 > x0 && y < PH; y++) memcpy(g_px + y * PW + x0, from + y * PW + x0 - s_off, (x1 - x0) * 4);
}

// The other places it can live. Each is painted once a minute behind the clock; the
// little things that move are drawn on top, in home().
enum { HILLS, CITY, SEA, PEAKS };
static uint32_t s_lamp;                                        // how the place is lit now, for what moves in it
static float roll(int i, int k) {                              // the same "random" number every time, 0..1
    uint32_t h = (uint32_t)i * 374761393u + (uint32_t)k * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
static uint32_t shade(uint32_t night, uint32_t dayc, float day, float gold, float gk) {   // a colour at this hour, in this weather
    uint32_t c = g_mix(g_mix(night, dayc, day), 0x9a5a62, gold * .30f);
    return g_mix(c, g_mix(0x141a2a, 0x66788a, day), gk * .55f);
}
static float beach(float x, int k) { return k ? 157 - 1.5f * sinf(x * .02f + 1) : 147 - 5 * sinf(x * .0062f + .5f) - 1.5f * sinf(x * .019f); }
static float ridge(float x, int k) {                           // mountains: sharp tops, long sides
    static const float T[2][7][2] = {{{-60, 112}, {96, 84}, {190, 112}, {300, 76}, {366, 102}, {428, 58}, {700, 122}}, {{-60, 122}, {20, 106}, {150, 128}, {352, 108}, {470, 128}, {606, 100}, {700, 124}}};
    int i = 0;
    while (i < 5 && x > T[k][i + 1][0]) i++;
    float u = clampf((x - T[k][i][0]) / (T[k][i + 1][0] - T[k][i][0]), 0, 1);
    return T[k][i][1] + (T[k][i + 1][1] - T[k][i][1]) * u + 2.2f * sinf(x * .21f + k) + 1.4f * sinf(x * .53f);
}
static float snowline(float x, int k) { return ridge(x, k) - .5f; }
static void city(float day, float gold, float gk) {
    const uint32_t far = shade(0x1c2550, 0x8fb0cf, day, gold, gk), near = shade(0x121a3a, 0x5d7ea3, day, gold, gk);
    const float lit = clampf(1.15f - day * 1.3f, 0, 1);        // how many windows have their light on
    for (int k = 0; k < 2; k++) {
        float x = k ? -14 : -4;
        for (int i = 0; x < GW; i++) {
            float w = k ? 30 + 30 * roll(i, 5) : 22 + 22 * roll(i, 1), h = k ? 16 + 34 * roll(i, 6) : 34 + 42 * roll(i, 2), top = 152 - h - (k ? 0 : 6);
            uint32_t c = k ? near : far;
            g_rect(x, top, w - 2, GH - top, c, 1);
            int roof = (int)(roll(i, 7 + k) * 5);
            if (roof == 1) g_rect(x + w * .3f, top - 5, w * .4f, 5, c, 1);
            if (roof == 2) g_tri(x, top, x + w - 2, top, x + w / 2 - 1, top - 9, c, 1);
            if (roof == 3) g_rect(x + w / 2 - 1, top - 11, 1.4f, 11, c, 1);
            for (float yy = top + 6; yy < 146; yy += k ? 9 : 7.5f)
                for (float xx = x + 4; xx < x + w - 8; xx += k ? 8 : 6.5f) {
                    float r = roll((int)(xx * 3.7f) + i * 91, (int)(yy * 2.3f) + k * 13);
                    bool on = r < lit * (k ? .58f : .5f);
                    if (on) g_rect(xx, yy, k ? 3.6f : 2.8f, k ? 4.6f : 3.6f, r < .08f ? 0xffe9b8 : r < .3f ? 0xffd27a : 0xf6b35f, k ? .95f : .7f);
                    else if (r > .45f) g_rect(xx, yy, k ? 3.6f : 2.8f, k ? 4.6f : 3.6f, day > .4f ? WHITE : 0, day > .4f ? .16f : .14f);
                }
            x += w;
        }
    }
    uint32_t road = shade(0x0e1430, 0x4d6076, day, gold, gk);
    g_rect(0, 149, GW, GH - 149, road, 1), g_rect(0, 149, GW, 2, g_mix(road, WHITE, .22f), 1);   // the pavement
}
enum { LX = 430 };                                              // where the lighthouse stands
static void sea(float day, float gold, float gk) {
    uint32_t deep = shade(0x0b1638, 0x1f6f9f, day, gold, gk), shore = shade(0x1a2d5a, 0x4bb2c4, day, gold, gk);
    g_vgrad(103, 152, g_mix(deep, 0xf0a070, gold * .35f), shore);
    g_rect(0, 103, GW, 1, WHITE, .18f + .1f * day);
    for (int i = 0; i < 26; i++) {                              // the light lies on the water
        float y = 105 + i * 1.75f, w = 5 + i * 1.4f + 9 * roll(i, 3);
        g_rrect(s_sunx - w / 2 + 7 * (roll(i, 4) - .5f), y, w, 1.1f, .5f, day > .5f ? 0xfff2c4 : 0xdfe6ff, (.5f - i * .014f) * (1 - gk * .8f));
    }
    // a lighthouse on its rock
    uint32_t rock = shade(0x10183a, 0x54708a, day, gold, gk), wall = shade(0x5a648c, 0xf5f1ea, day, gold, gk), red = shade(0x5b2a46, 0xd8574e, day, gold, gk);
    g_ellipse(LX, 122, 44, 9, 0, rock, 1), g_ellipse(LX - 20, 119, 15, 7, 0, rock, 1);
    g_limb(LX, 116, 7.5f, LX, 80, 5, wall, 1);
    g_rect(LX - 6.6f, 101, 13.2f, 6.5f, red, 1), g_rect(LX - 5.4f, 86, 10.8f, 6, red, 1);
    g_rrect(LX - 7, 74, 14, 3, 1, rock, 1), g_rect(LX - 4, 66, 8, 8, g_mix(0xffe9a8, wall, day * .6f), 1), g_tri(LX - 6, 66, LX + 6, 66, LX, 59, red, 1);
    g_land(beach, 0, shade(0x2a2c52, 0xf0d7a6, day, gold, gk));
    g_land(beach, 1, shade(0x23264a, 0xe2c48d, day, gold, gk));
}
static void peaks(float day, float gold, float gk) {
    uint32_t snow = shade(0x6f7cae, 0xf4f8ff, day, gold, gk * .7f);
    static const float TOP[2][3] = {{96, 300, 428}, {20, 352, 606}};
    for (int k = 0; k < 2; k++) {
        uint32_t c = shade(k ? 0x18224a : 0x242f60, k ? 0x4f7396 : 0x7d9fc4, day, gold, gk);
        g_land(ridge, k, c);
        for (int i = 0; i < 3; i++)                            // snow runs down from each top
            for (float x = TOP[k][i] - 40; x < TOP[k][i] + 40; x += 1) {
                float y = snowline(x, k), z = fabsf(fmodf(x / 11 + 90 + i * .3f, 1) * 2 - 1), d = (k ? 11 : 17) - fabsf(x - TOP[k][i]) * .6f + 9 * z;
                if (d > 1) g_rect(x, y, 1, d, snow, 1);
            }
    }
    for (int k = 0; k < 2; k++) {                               // the woods
        uint32_t c = shade(k ? 0x0d1734 : 0x121d40, k ? 0x24574c : 0x3a7567, day, gold, gk);
        g_rect(0, k ? 152 : 141, GW, GH, c, 1);
        for (int i = 0; i < (k ? 46 : 64); i++) {
            float x = i * (k ? 14.4f : 10.4f) + 8 * roll(i, 11 + k), h = (k ? 17 : 12) + 13 * roll(i, 13 + k), y = k ? 154 : 143;
            for (int j = 0; j < 3; j++) g_tri(x - h * (.17f + .07f * j), y - h * (.62f - .3f * j), x + h * (.17f + .07f * j), y - h * (.62f - .3f * j), x, y - h * (1 - .26f * j), c, 1);
        }
    }
    g_rect(0, 153, GW, GH, shade(0x182449, 0xdfe9f5, day, gold, gk), 1);   // a snowy path to walk on
}

static void paint_sky(void) {
    loc_t l = local(E.utc);
    float now = E.utc ? l.h * 60 + l.mi : 720, up = sun_minutes(M.sunrise, 420), dn = sun_minutes(M.sunset, 1140);
    int grey = !strcmp(M.weather_icon, "clear") ? 0 : !strcmp(M.weather_icon, "partly") ? 1 : !strcmp(M.weather_icon, "cloud") || !strcmp(M.weather_icon, "drizzle") ? 2 : M.weather_icon[0] ? 3 : 0;
    int key = ((int)now * 4 + grey + (int)up * 7) * 4 + P.scene;
    if (key == s_sky_key && s_sky) return;
    s_sky_key = key;
    if (!s_sky) s_sky = heap_caps_malloc(PW * PH * 4, MALLOC_CAP_SPIRAM);
    if (!s_sky) return;
    float day = clampf(fminf(now - up + 25, dn + 25 - now) / 50, 0, 1);
    float gold = fmaxf(clampf(1 - fabsf(now - up) / 55, 0, 1), clampf(1 - fabsf(now - dn) / 55, 0, 1));
    s_dayf = day, s_light = .38f + .62f * day;
    uint32_t top = g_mix(0x070a20, 0x1d62b5, day), bot = g_mix(0x232f63, 0x82bfea, day);
    top = g_mix(top, 0x3b3170, gold * .75f), bot = g_mix(bot, 0xf08b62, gold * .85f);
    float gk = grey * .24f;
    top = g_mix(top, g_mix(0x0d1220, 0x4c617c, day), gk), bot = g_mix(bot, g_mix(0x252c40, 0x8b9db2, day), gk);
    uint32_t *keep = g_px;
    g_px = s_sky;
    g_origin(0, 0), g_clip(0, 0, PW, PH), g_fade(1);
    g_vgrad(0, 150, top, bot);
    float p = day > 0 ? (now - up) / (dn - up) : now > dn ? (now - dn) / (1440 - dn + up) : (now + 1440 - dn) / (1440 - dn + up);
    p = clampf(p, 0, 1);
    s_sunx = 40 + 560 * p, s_suny = 112 - 88 * sinf(p * PI);
    float disc = clampf((s_suny - 82) / 14, 0, 1);  // higher up it would sit behind the clock: only its light shows
    if (grey < 3) {
        if (day > .5f) {
            g_glow(s_sunx, s_suny, 95, 0xfff2c0, .5f - grey * .13f);
            g_circle(s_sunx, s_suny, 15, 0xfff0b8, disc * (1 - grey * .2f));
        } else {
            g_glow(s_sunx, s_suny, 60, 0xc9d6ff, .28f - grey * .07f);
            g_circle(s_sunx, s_suny, 12, 0xf2eed8, disc * (1 - grey * .2f));
            g_circle(s_sunx - 4, s_suny - 3, 2.6f, 0xd8d3bb, disc * (.8f - grey * .2f));
            g_circle(s_sunx + 4, s_suny + 4, 3.2f, 0xd8d3bb, disc * (.8f - grey * .2f));
        }
    }
    s_lamp = g_mix(0xffd98a, 0xffffff, day);
    if (P.scene == CITY) city(day, gold, gk);
    if (P.scene == SEA) sea(day, gold, gk);
    if (P.scene == PEAKS) peaks(day, gold, gk);
    static const uint32_t HD[3] = {0x5f9d8f, 0x417f6c, 0x2f6a55}, HN[3] = {0x1c2a52, 0x162244, 0x101a36};
    for (int k = 0; k < 3 && P.scene == HILLS; k++) {
        uint32_t c = g_mix(g_mix(HN[k], HD[k], day), 0x8a5a6a, gold * (.35f - k * .08f));
        c = g_mix(c, g_mix(0x141a2a, 0x5a6c78, day), gk * .55f);
        g_land(hill, k, c);
    }
    g_px = keep;
}

static void battery(float x, float y) {
    if (E.battery < 2.5f || E.battery > 3.72f) return;  // only speak up when it's getting low
    float f = clampf((E.battery - 3.3f) / .85f, .06f, 1);
    g_rrect(x, y, 22, 11, 3, WHITE, .35f);
    g_rrect(x + 22.5f, y + 3.5f, 2, 4, 1, WHITE, .35f);
    g_rrect(x + 1.5f, y + 1.5f, 19 * f, 8, 2, f < .2f ? RED : WHITE, .95f);
}

static bool next_thing(int i, char *big, size_t bn, char *small, size_t sn) {
    int k = 0;
    char w[40];
    for (int e = 0; e < M.n_events && e < 2; e++)
        if (M.events[e].end > E.utc && k++ == i) {
            snprintf(big, bn, "%s", M.events[e].title);
            when(M.events[e].start, !M.events[e].all_day, small, sn);
            if (M.events[e].start <= E.utc) snprintf(small, sn, "Now");
            return true;
        }
    const match_t *m = M.fb_match.valid ? &M.fb_match : &M.fb_next;
    if (m->valid && k++ == i) {
        if (m->home_score >= 0 && strcmp(m->state, "pre")) snprintf(big, bn, "%s %d - %d %s", m->home_name, m->home_score, m->away_score, m->away_name);
        else snprintf(big, bn, "%s v %s", m->home_name, m->away_name);
        if (!strcmp(m->state, "in")) snprintf(small, sn, "Live  %s", m->clock);
        else if (!strcmp(m->state, "post")) snprintf(small, sn, "Full time");
        else when(m->start, true, small, sn);
        return true;
    }
    if (M.n_holidays && k++ == i) {
        snprintf(big, bn, "%s", M.holidays[0].title);
        when(M.holidays[0].start, false, w, sizeof(w));
        snprintf(small, sn, "%s", w);
        return true;
    }
    return false;
}

#ifdef __wasm__
int scr_bare;                           // the website leaves out the words (1), the pet (2) or Claude's creature (4)
#else
#define scr_bare 0
#endif
static void home_words(const char *ic, float t) {
    char b[64], s[64];
    bool trouble = !M.weather_ok && E.wifi == W_LOST;
    if (E.utc) {
        loc_t l = local(E.utc);
        hhmm(b, sizeof(b), l.h, l.mi, false);
        g_text(F_BOLD, 80, 20, 76, A_LEFT, 0x000000, .16f, b, 0);
        float w = g_text(F_BOLD, 80, 19, 74, A_LEFT, WHITE, 1, b, 0);
        if (!trouble) g_text(F_BOLD, 21, 34 + w, 40, A_LEFT, WHITE, 1, WD[l.wd], 0);
        if (!trouble) g_textf(F_MED, 17, 34 + w, 63, A_LEFT, WHITE, .86f, "%d %s", l.d, MO[l.mo - 1]);
        if (!trouble && P.clock12) g_text(F_BOLD, 13, 35 + w, 81, A_LEFT, WHITE, .7f, l.h < 12 ? "AM" : "PM", 0);
    } else {
        g_text(F_BOLD, 34, 22, 56, A_LEFT, WHITE, 1, E.wifi == W_JOINING ? "Joining Wi-Fi..." : trouble ? "" : "Hello!", 0);
    }
    if (M.weather_ok) {
        float w = g_textf(F_BOLD, 50, 620, 58, A_RIGHT, WHITE, 1, "%d\xC2\xB0", deg(M.temp));
        wx_icon(ic, s_dayf > .5f, 620 - w - 32, 40, 1.15f, t);
        g_textf(F_MED, 15, 620, 82, A_RIGHT, WHITE, .9f, "%s   %d\xC2\xB0 / %d\xC2\xB0", M.weather_label, deg(M.high), deg(M.low));
    }
    if (trouble) {  // first start went wrong: say what to do
        g_text(F_BOLD, 22, 620, 36, A_RIGHT, WHITE, 1, "Can't join your Wi-Fi", 0);
        g_textf(F_MED, 15, 620, 59, A_RIGHT, WHITE, .9f, "%s%s%s", E.ssid, E.problem[0] ? ": " : "", E.problem);
        g_text(F_MED, 15, 620, 80, A_RIGHT, 0xffe0a3, 1, "Hold a finger on the screen to fix it", 0);
    } else if (!M.weather_ok && E.wifi == W_JOINING && E.utc) g_text(F_MED, 16, 620, 44, A_RIGHT, WHITE, .85f, "Joining your Wi-Fi...", 0);
    else if (!M.weather_ok && E.wifi == W_OK) g_text(F_MED, 16, 620, 44, A_RIGHT, WHITE, .85f, M.place_note[0] ? M.place_note : "Getting your weather...", 300);
    // what's next, one thing at a time
    int things = 0;
    while (things < 4 && next_thing(things, b, sizeof(b), s, sizeof(s))) things++;
    if (things && E.utc) {
        float per = 7, u = fmodf(t, per);
        next_thing((int)(t / per) % things, b, sizeof(b), s, sizeof(s));
        float a = things == 1 ? 1 : clampf(fminf(u, per - u) * 2.5f, 0, 1);
        float sw = g_text_w(F_BOLD, 14, s), bw = fminf(g_text_w(F_MED, 14, b), 330);
        g_rrect(20, 88, sw + bw + 34, 24, 12, 0x060a18, .34f * a);
        g_text(F_BOLD, 14, 32, 105, A_LEFT, 0xffe0a3, a, s, 0);
        g_text(F_MED, 14, 42 + sw, 105, A_LEFT, WHITE, a, b, 330);
    }
}
static void home(void) {
    float t = s_time;
    // stars and drifting clouds
    if (s_dayf < .5f)
        for (int i = 0; i < 34; i++) {
            float x = (i * 197) % 640, y = 6 + (i * 53) % 88, a = (.35f + .3f * sinf(t * (1 + i % 3 * .4f) + i * 2)) * (1 - 2 * s_dayf);
            if (strcmp(M.weather_icon, "clear") && strcmp(M.weather_icon, "partly")) a *= .25f;
            g_circle(x, y, i % 5 ? .9f : 1.4f, WHITE, a);
        }
    const char *ic = M.weather_icon;
    int n = !ic[0] || !strcmp(ic, "clear") ? 1 : !strcmp(ic, "partly") ? 3 : 6;
    uint32_t cc = g_mix(0x5a6684, WHITE, s_dayf * (n > 3 ? .75f : 1));
    for (int i = 0; i < n; i++) {
        float x = fmodf(i * 211 + t * (3 + i % 3), 760) - 60;
        g_cloud(x, 22 + (i * 37) % 60, .9f + (i % 3) * .45f, cc, n > 3 ? .3f : .42f);
    }
    // what's falling
    bool snow = !strcmp(ic, "snow"), rain = !strcmp(ic, "rain") || !strcmp(ic, "showers") || !strcmp(ic, "storm"), driz = !strcmp(ic, "drizzle");
    int np = snow ? 60 : rain ? 70 : driz ? 26 : 0;
    for (int i = 0; i < np; i++) {
        float sp = snow ? 22 + i % 5 * 5 : 210 + i % 7 * 18, y = fmodf(i * 71.7f + t * sp, 176) - 6, x = fmodf(i * 401.37f + (snow ? 9 * sinf(t + i) : -y * .16f) + 660, 650) - 5;
        if (snow) g_circle(x, y, 1.2f + i % 3 * .5f, WHITE, .8f);
        else g_limb(x, y, .7f, x - 1.6f, y + 9, .7f, 0xd4e8ff, .42f);
    }
    // fog lies over the hills
    if (!strcmp(ic, "fog"))
        for (int i = 0; i < 3; i++) g_ellipse(110 + i * 210 + 22 * sinf(t * .2f + i), 118 + i * 9, 190, 15, 0, 0xd5dce8, .22f);

    if (!(scr_bare & 1)) home_words(ic, t);
    if (P.scene == SEA) {
        float night = 1 - s_dayf, sx = fmodf(t * 5.5f + 200, 760) - 60, sy = 116 + 1.2f * sinf(t * 1.1f);      // a sailing boat goes by
        if (sx < 525) {
            g_tri(sx + 1, sy - 24, sx + 1, sy - 4, sx + 15, sy - 4, g_mix(0x7a84ad, WHITE, s_dayf), 1), g_tri(sx - 1, sy - 21, sx - 1, sy - 4, sx - 10, sy - 4, g_mix(0x69739c, 0xf0e4d4, s_dayf), 1);
            g_rrect(sx - 12, sy - 3, 26, 5, 2.5f, g_mix(0x2a2446, 0xb0503f, s_dayf), 1);
        }
        for (int i = 0; i < 16; i++) {                         // glints, and foam on the sand
            float a = sinf(t * (.7f + i % 4 * .2f) + i * 1.9f);
            if (a > 0) g_rrect((i * 173) % 640, 108 + (i * 29) % 34, 10 + i % 5 * 4, 1.2f, .6f, WHITE, .34f * a);
        }
        for (int i = 0; i < 3; i++) {
            float u = fmodf(t * .1f + i / 3.0f, 1), on = sinf(u * PI), x0 = 30 + i * 205 + 40 * roll((int)(t * .1f + i / 3.0f) + i * 50, 2);
            for (int k = 0; k < 16; k++) {                     // a wave runs up and slides back
                float x = x0 + k * 10, edge = sinf((k + .5f) / 16 * PI);
                g_limb(x, beach(x, 0) - 8 + 9 * on * edge, 1.1f, x + 10, beach(x + 10, 0) - 8 + 9 * on * sinf(fminf((k + 1.5f) / 16, 1) * PI), 1.1f, WHITE, .5f * on * edge);
            }
        }
        if (night > .4f) {                                      // the lighthouse turns
            float a = t * .55f, c = cosf(a), l = 210 * fabsf(c), y = 70;
            if (c > 0) g_tri(LX, y, LX - l, y - 15 * fabsf(c) - 3, LX - l, y + 15 * fabsf(c) + 3, 0xfff0b8, .10f * night), g_tri(LX, y, LX - l * .7f, y - 6 * fabsf(c) - 1, LX - l * .7f, y + 6 * fabsf(c) + 1, 0xfff0b8, .12f * night);
            g_glow(LX, y, 24 + 16 * fabsf(sinf(a)), 0xffeeb0, .7f * night);
        }
    } else if (P.scene == CITY) {
        for (int i = 0; i < 2 && s_dayf < .5f; i++) g_circle(i ? 414 : 118, i ? 84 : 72, 1.6f, 0xff5a4e, .5f + .5f * sinf(t * 2.2f + i * 2));   // lights on the roofs
        for (int i = 0; i < 6; i++) {                          // street lamps
            float x = 44 + i * 110;
            g_limb(x, 154, 1.2f, x, 126, 1, g_mix(0x2a3358, 0x3b4a5e, s_dayf), 1), g_limb(x, 126, 1, x + 7, 124, .9f, g_mix(0x2a3358, 0x3b4a5e, s_dayf), 1);
            g_circle(x + 8, 125.4f, 2, s_lamp, 1);
            if (s_dayf < .6f) g_glow(x + 8, 128, 30, 0xffc868, .42f * (1 - s_dayf));
        }
        float u = fmodf(t * .09f, 1), x = u < .5f ? u * 1500 - 60 : 9999;                      // a tram passes behind the lamps
        if (x < GW + 60) {
            g_rrect(x, 128, 86, 20, 5, g_mix(0x6e3a52, 0xe0564c, .35f + .65f * s_dayf), 1), g_rrect(x, 143, 86, 5, 2, 0x20263a, 1);
            for (int i = 0; i < 5; i++) g_rrect(x + 6 + i * 16, 132, 11, 8, 2, g_mix(0xffdf9a, 0xd9ecff, s_dayf), 1);
        }
    } else if (P.scene == PEAKS) {
        for (int i = 0; i < 5; i++) {                          // birds by day
            float x = fmodf(t * (9 + i) + i * 37 + 90, 740) - 50, y = 88 + i * 4 + 4 * sinf(t * .8f + i), f = 3 + 2.4f * sinf(t * 7 + i * 1.3f);
            if (s_dayf > .5f) g_limb(x, y, .8f, x - 5, y - f * .7f, .5f, 0x33425c, .7f), g_limb(x, y, .8f, x + 5, y - f * .7f, .5f, 0x33425c, .7f);
        }
        if (s_dayf < .5f) {                                     // and a lit cabin by night
            g_rect(470, 137, 24, 16, 0x1a1430, 1), g_tri(466, 138, 498, 138, 482, 125, 0x120e26, 1);
            g_glow(482, 145, 26, 0xffb74e, .5f), g_rect(478, 141, 8, 8, 0xffd27a, .85f + .1f * sinf(t * 5));
            for (int i = 0; i < 4; i++) { float u = fmodf(t * .2f + i * .25f, 1); g_circle(491 + 5 * u + 2 * sinf(t + i), 126 - 20 * u, 1.6f + 3 * u, 0xb7bfda, .3f * (1 - u)); }
        }
    }
    battery(596, 92);
    if (E.wifi == W_LOST && M.weather_ok) g_textf(F_MED, 12, 620, 104, A_RIGHT, WHITE, .75f, "No Wi-Fi");
    if (!(scr_bare & 2)) cat_draw(158, .82f, s_light);
    // grass in front of its feet
    static const uint32_t GN[4] = {0x0c1530, 0, 0x3a3760, 0x0c1530}, GD[4] = {0x24563f, 0, 0xb59a5e, 0x9fb7cc};
    uint32_t gc = g_mix(GN[P.scene], GD[P.scene], s_dayf);
    for (int i = 0; i < 46 && P.scene != CITY; i++) {
        if (P.scene != HILLS && i % 7 > 2) continue;           // only a tuft here and there
        float x = i * 14.3f + (i * 7) % 9, h = 5 + (i * 5) % 6, sway = 1.6f * sinf(t * 1.3f + i * .7f);
        g_limb(x, 173, 1.5f, x + sway, 170 - h, .5f, gc, 1);
    }
}

// -- shared look of the other screens ----------------------------------------------
// A dark room with one coloured light. Painted once with fine noise, so the light
// fades without rings, then copied; two are kept because two show while sliding.
static void backdrop(uint32_t tint, float gx) {
    static struct { uint32_t *px, tint; float gx; int used; } keep[2];
    static int turn;
    int k = keep[0].px && keep[0].tint == tint && keep[0].gx == gx ? 0 : keep[1].px && keep[1].tint == tint && keep[1].gx == gx ? 1 : -1;
    if (k < 0) {
        k = keep[0].used <= keep[1].used ? 0 : 1;
        if (!keep[k].px) keep[k].px = heap_caps_malloc(PW * PH * 4, MALLOC_CAP_SPIRAM);
        if (!keep[k].px) return;
        keep[k].tint = tint, keep[k].gx = gx;
        uint32_t seed = 1, base = 0x0a0d16;
        for (int y = 0; y < PH; y++)
            for (int x = 0; x < PW; x++) {
                float dx = x / (float)GS - gx, dy = y / (float)GS - 60, t = 1 - (dx * dx + dy * dy) / (330 * 330);
                t = t > 0 ? t * t * .22f : 0;
                uint32_t v = 0;
                seed = seed * 1664525u + 1013904223u;
                float n = (seed >> 16) / 65536.0f;
                for (int s = 0; s < 24; s += 8) {
                    int b = base >> s & 255, c = tint >> s & 255;
                    v |= (uint32_t)(b + (c - b) * t + n) << s;
                }
                keep[k].px[y * PW + x] = v;
            }
    }
    keep[k].used = ++turn;
    blit(keep[k].px);
}
static void card(float x, float y, float w, float h) { g_rrect(x, y, w, h, 14, 0x9db4e0, .085f); }
static void empty(const char *t, const char *b, cat_act_t act) {
    cat_draw_at(118, 150, 1.25f, act, s_time, false, 1);
    g_text(F_BOLD, 26, 220, 84, A_LEFT, TEXT, 1, t, 400);
    g_text(F_MED, 16, 220, 110, A_LEFT, SOFT, 1, b, 400);
}

// -- Weather -----------------------------------------------------------------------
static void weather(void) {
    backdrop(0x2f7fd6, 120);
    if (!M.weather_ok) {
        empty("No forecast yet", M.place_note[0] ? M.place_note : E.wifi == W_OK ? "Fetching it now" : "Needs Wi-Fi", CAT_SIT);
        return;
    }
    bool wet = strstr("drizzle rain showers storm snow", M.weather_icon) != NULL;  // what falls stays above the words
    wx_icon(M.weather_icon, M.is_day, 72, wet ? 50 : 62, wet ? 1.95f : 2.2f, s_time);
    char big[8];
    snprintf(big, sizeof(big), "%d\xC2\xB0", deg(M.temp));
    g_text(F_BOLD, fminf(72, 72 * 130 / g_text_w(F_BOLD, 72, big)), 134, 88, A_LEFT, WHITE, 1, big, 0);
    g_text(F_BOLD, 18, 26, 128, A_LEFT, TEXT, 1, M.weather_label, 240);
    g_textf(F_MED, 14, 26, 150, A_LEFT, SOFT, 1, "Feels %d\xC2\xB0   Wind %d %s", deg(M.feels), P.miles ? (int)lroundf(M.wind * .62137f) : M.wind, P.miles ? "mph" : "km/h");
    for (int i = 0; i < M.n_wx_days; i++) {
        float x = 272 + i * 119, m = x + 55;
        card(x, 14, 110, 118);
        g_text(F_BOLD, 15, m, 36, A_MID, TEXT, 1, M.wx_days[i].day, 0);
        wx_icon(M.wx_days[i].icon, true, m, 63, 1.0f, s_time + i);
        if (M.wx_days[i].high != WX_NONE) {
            float a = g_text_w(F_BOLD, 18, "00\xC2\xB0");
            g_textf(F_BOLD, 18, m - 4 - a / 2, 106, A_MID, WHITE, 1, "%d\xC2\xB0", deg(M.wx_days[i].high));
            g_textf(F_MED, 18, m + 6 + a / 2, 106, A_MID, DIM, 1, "%d\xC2\xB0", deg(M.wx_days[i].low));
        }
        int r = M.wx_days[i].rain;
        if (r != WX_NONE) {
            g_rrect(x + 14, 117, 82, 4, 2, WHITE, .1f);
            if (r > 2) g_rrect(x + 14, 117, 82 * r / 100.0f, 4, 2, BLUE, 1);
        }
    }
    char up[12], down[12];
    int u = (int)sun_minutes(M.sunrise, 420), d = (int)sun_minutes(M.sunset, 1140);
    hhmm(up, sizeof(up), u / 60, u % 60, true), hhmm(down, sizeof(down), d / 60, d % 60, true);
    g_textf(F_MED, P.clock12 ? 12 : 13, 276, 151, A_LEFT, SOFT, 1, "Sunrise %s   Sunset %s", up, down);
    g_textf(F_MED, P.clock12 ? 12 : 13, 616, 151, A_RIGHT, M.rain3h >= 40 ? BLUE : SOFT, 1, "Rain next 3 h  %d%%", M.rain3h);
}

// -- Football ------------------------------------------------------------------------
static uint32_t club(const char *abbr, uint32_t rgb) {
    static const struct { const char *a; uint32_t c; } K[] = {
        {"BAR", 0xA50044}, {"RMA", 0xE9E6DC}, {"ATM", 0xCB3524}, {"ESP", 0x1C7AC5}, {"SEV", 0xD91A21}, {"BET", 0x0BB363}, {"VAL", 0xF28C1B},
        {"VIL", 0xF5D21F}, {"ATH", 0xD5202C}, {"RSO", 0x1C62B0}, {"OSA", 0xB2222F}, {"ELC", 0x1B7A4A}, {"ALA", 0x2A5DB8}, {"GIR", 0xD3202D},
        {"GET", 0x2459A8}, {"CEL", 0x7DB7E8}, {"RAY", 0xE53027}, {"MLL", 0xC8102E}, {"RSG", 0xD02030},
    };
    for (size_t i = 0; i < sizeof(K) / sizeof(K[0]); i++)
        if (!strcmp(K[i].a, abbr)) return K[i].c;
    if (rgb) return rgb;
    static const uint32_t SOME[] = {0x3D7DD8, 0xC94F4F, 0x2F9E74, 0x8E63CE, 0xD08A2E, 0x3A9DB0};
    unsigned h = 0;
    for (const char *p = abbr; *p; p++) h = h * 31 + (uint8_t)*p;
    return SOME[h % 6];
}
static bool pale(uint32_t c) { return ((c >> 16) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10 > 165; }
typedef struct { char id[12]; bool dark; uint32_t *large, *small; } crest_t;
static crest_t s_crests[CRESTS];
static uint32_t s_crest_n;
static const crest_t *crest(const char *id) {
    for (int i = 0; i < CRESTS && id[0]; i++)
        if (s_crests[i].small && !strcmp(s_crests[i].id, id)) return &s_crests[i];
    return NULL;
}
void scr_crest(int slot, const char *id, const uint32_t *large, const uint32_t *small) {
    crest_t *c = &s_crests[slot];
    if (!c->large) c->large = heap_caps_malloc((CRESTP * CRESTP + CRESTP_S * CRESTP_S) * 4, MALLOC_CAP_SPIRAM);
    if (!c->large) return;
    c->small = c->large + CRESTP * CRESTP;
    memcpy(c->large, large, CRESTP * CRESTP * 4), memcpy(c->small, small, CRESTP_S * CRESTP_S * 4);
    s_crest_n++;
    snprintf(c->id, sizeof(c->id), "%s", id);
    unsigned light = 0, solid = 1;  // a black crest needs light behind it
    for (int i = 0; i < CRESTP_S * CRESTP_S; i++) light += (small[i] >> 16 & 255) * 3 + (small[i] >> 8 & 255) * 6 + (small[i] & 255), solid += small[i] >> 24;
    c->dark = light / 10 * 255 / solid < 50;
}
static void badge(float x, float y, float r, const char *id, const char *abbr, uint32_t rgb) {
    uint32_t c = club(abbr, rgb);
    const crest_t *k = crest(id);
    if (k) {
        g_glow(x, y, r * 1.9f, WHITE, k->dark ? .75f : .16f);
        g_image(k->large, CRESTP, x - CREST / 2, y - CREST / 2, 1);
        return;
    }
    g_circle(x, y, r + 2, WHITE, .14f);
    g_circle(x, y, r, c, 1);
    g_ellipse(x, y - r * .45f, r * .82f, r * .42f, 0, WHITE, .10f);
    g_text(F_BOLD, r * .62f, x, y + r * .22f, A_MID, pale(c) ? 0x1a2030 : WHITE, 1, abbr, r * 1.8f);
}
static void football(void) {
    backdrop(0xA50044, 170);
    const match_t *m = M.fb_match.valid ? &M.fb_match : M.fb_next.valid ? &M.fb_next : &M.fb_last;
    if (!m->valid) {
        empty(M.fb_ok ? "No games listed" : "No football yet", M.fb_note[0] ? M.fb_note : E.wifi == W_OK ? "Checking the fixtures" : "Needs Wi-Fi", CAT_SIT);
        return;
    }
    bool pre = !strcmp(m->state, "pre"), live = !strcmp(m->state, "in");
    char s[64];
    g_text(F_BOLD, 13, 190, 27, A_MID, 0xff9db8, 1, m->league, 0);
    badge(64, 70, 30, m->home_id, m->home, m->home_rgb);
    badge(316, 70, 30, m->away_id, m->away, m->away_rgb);
    if (pre) {
        loc_t l = local(m->start);
        hhmm(s, sizeof(s), l.h, l.mi, true);
        g_text(F_BOLD, P.clock12 ? 34 : 42, 190, P.clock12 ? 80 : 82, A_MID, WHITE, 1, s, 0);
        when(m->start, false, s, sizeof(s));
        g_text(F_MED, 15, 190, 105, A_MID, SOFT, 1, s, 0);
    } else {
        snprintf(s, sizeof(s), "%d - %d", m->home_score, m->away_score);
        g_text(F_BOLD, 50, 190, 86, A_MID, WHITE, 1, s, 0);
        if (live) {
            float w = g_text_w(F_BOLD, 13, m->clock);
            g_rrect(190 - w / 2 - 17, 95, w + 30, 20, 10, RED, .95f);
            g_circle(190 - w / 2 - 7, 105, 3, WHITE, .5f + .5f * sinf(s_time * 5));
            g_text(F_BOLD, 13, 190 + 4, 109.5f, A_MID, WHITE, 1, m->clock, 0);
        } else g_text(F_MED, 15, 190, 108, A_MID, SOFT, 1, "Full time", 0);
    }
    g_text(F_BOLD, 15, 64, 124, A_MID, TEXT, 1, m->home_name, 116);
    g_text(F_BOLD, 15, 316, 124, A_MID, TEXT, 1, m->away_name, 116);
    if (m != &M.fb_last && M.fb_last.valid)
        g_textf(F_MED, 13, 190, 151, A_MID, DIM, 1, "Last: %s %d - %d %s", M.fb_last.home_name, M.fb_last.home_score, M.fb_last.away_score, M.fb_last.away_name);
    // the table
    card(388, 12, 236, 146);
    g_text(F_BOLD, 12, 402, 30, A_LEFT, SOFT, 1, "TABLE", 0);
    g_text(F_MED, 11, 552, 30, A_RIGHT, DIM, 1, "P", 0);
    g_text(F_MED, 11, 582, 30, A_RIGHT, DIM, 1, "GD", 0);
    g_text(F_MED, 11, 612, 30, A_RIGHT, DIM, 1, "PTS", 0);
    for (int i = 0; i < M.fb_table_n; i++) {
        float y = 54 + i * 23.5f;
        bool me = M.fb_table[i].mine;
        if (me) g_rrect(394, y - 16, 224, 22, 8, 0xA50044, .85f);
        uint32_t c = me ? WHITE : 0xcfd6e4;
        g_textf(F_BOLD, 14, 416, y, A_RIGHT, me ? WHITE : DIM, 1, "%d", M.fb_table[i].rank);
        const crest_t *k = crest(M.fb_table[i].id);
        if (k) g_image(k->small, CRESTP_S, 422, y - 14, 1);
        g_text(me ? F_BOLD : F_MED, 14, k ? 446 : 425, y, A_LEFT, c, 1, M.fb_table[i].name, k ? 86 : 104);
        g_textf(F_MED, 13, 552, y, A_RIGHT, me ? WHITE : SOFT, 1, "%d", M.fb_table[i].played);
        g_textf(F_MED, 13, 582, y, A_RIGHT, me ? WHITE : SOFT, 1, "%+d", M.fb_table[i].gd);
        g_textf(F_BOLD, 14, 612, y, A_RIGHT, WHITE, 1, "%d", M.fb_table[i].points);
    }
    if (!M.fb_table_n) g_text(F_MED, 13, 506, 92, A_MID, DIM, 1, "No table yet", 0);
}

// -- Calendar ------------------------------------------------------------------------
static void calendar(void) {
    backdrop(0x6d5bd0, 70);
    if (!E.utc) {
        empty("No date yet", "Needs Wi-Fi once to set the clock", CAT_SIT);
        return;
    }
    loc_t l = local(E.utc);
    g_text(F_BOLD, 16, 82, 34, A_MID, 0xc4b5fd, 1, WD[l.wd], 0);
    g_textf(F_BOLD, 86, 82, 112, A_MID, WHITE, 1, "%d", l.d);
    g_text(F_MED, 16, 82, 141, A_MID, SOFT, 1, MO[l.mo - 1], 0);
    char s[64];
    int n = 0;
    for (int i = 0; i < M.n_events && n < 4; i++) {
        typeof(M.events[0]) *e = &M.events[i];
        if (e->end <= E.utc && e->end > e->start) continue;
        float x = 168 + (n % 2) * 230, y = 12 + (n / 2) * 75;
        loc_t a = local(e->start);
        bool now = e->start <= E.utc && !e->all_day;
        uint32_t c = now ? GREEN : a.day == l.day ? VIOLET : a.day == l.day + 1 ? BLUE : AMBER;
        bool soon = e->start == s_soon && e->start > E.utc;
        if (soon) {
            float k = .5f + .5f * sinf(s_time * 3.4f);
            c = 0xffd27a;
            g_rrect(x - 3, y - 3, 228, 74, 16, c, .10f + .22f * k);
            g_rrect(x, y, 222, 68, 14, 0x1c1a33, 1);
        }
        card(x, y, 222, 68);
        g_rrect(x + 10, y + 12, 4, 44, 2, c, 1);
        if (now) snprintf(s, sizeof(s), "Now");
        else if (soon) snprintf(s, sizeof(s), "In %d min", (int)((e->start - E.utc + 59) / 60));
        else when(e->start, !e->all_day, s, sizeof(s));
        g_text(F_BOLD, 12, x + 24, y + 22, A_LEFT, c, 1, s, 0);
        g_text(F_BOLD, 16, x + 24, y + 41, A_LEFT, TEXT, 1, e->title, 188);
        g_text(F_MED, 12, x + 24, y + 57, A_LEFT, DIM, 1, e->location, 188);
        n++;
    }
    if (n) return;
    g_text(F_BOLD, 22, 180, 42, A_LEFT, TEXT, 1, M.cal_failed ? "Can't read your calendar" : M.cal_configured ? "Nothing in the next few days" : M.holidays_on || M.n_holidays ? "Public holidays" : "No calendar yet", 0);
    for (int i = 0; i < M.n_holidays; i++) {
        when(M.holidays[i].start, false, s, sizeof(s));
        g_circle(187, 67 + i * 26, 4, i ? BLUE : VIOLET, 1);
        float w = g_text(F_BOLD, 15, 200, 72 + i * 26, A_LEFT, TEXT, 1, M.holidays[i].title, 230);
        g_text(F_MED, 15, 212 + w, 72 + i * 26, A_LEFT, SOFT, 1, s, 0);
    }
    if (!M.n_holidays && M.holidays_on) g_text(F_MED, 15, 180, 72, A_LEFT, SOFT, 1, E.wifi == W_OK ? "Looking them up" : "Needs Wi-Fi", 0);
    if (!M.cal_configured || M.cal_failed) g_text(F_MED, 12, 180, 155, A_LEFT, M.cal_failed ? AMBER : DIM, 1, M.cal_failed ? "Its link doesn't work. Hold a finger on the screen to change it" : "Hold a finger on the screen to add your own calendar", 340);
    cat_draw_at(570, 154, 1.0f, CAT_SLEEP, s_time, true, 1);
}

// -- Planes --------------------------------------------------------------------------
static void plane(float x, float y, float deg, float s, uint32_t c, float a) {
    float r = deg * PI / 180, fx = sinf(r), fy = -cosf(r), rx = -fy, ry = fx;
#define AT(f, q) x + (fx * (f) + rx * (q)) * s, y + (fy * (f) + ry * (q)) * s
    g_limb(AT(9, 0), 1.3f * s, AT(-8, 0), .9f * s, c, a);
    g_tri(AT(3, 0), AT(-3.5f, 10), AT(-1.5f, 0), c, a);
    g_tri(AT(3, 0), AT(-3.5f, -10), AT(-1.5f, 0), c, a);
    g_tri(AT(-5, 0), AT(-8.5f, 4), AT(-7.5f, 0), c, a);
    g_tri(AT(-5, 0), AT(-8.5f, -4), AT(-7.5f, 0), c, a);
#undef AT
}
static void planes(void) {
    backdrop(0x18a07a, 90);
    float cx = 90, cy = 86, R = 72;
    g_circle(cx, cy, R, 0x0b2a24, .8f);
    for (int i = 1; i <= 3; i++) g_arc(cx, cy, R * i / 3, 1, 0, 1, GREEN, .28f);
    g_rect(cx - R, cy, R * 2, 1, GREEN, .14f);
    g_rect(cx, cy - R, 1, R * 2, GREEN, .14f);
    float sw = s_time * 1.5f;
    for (int i = 0; i < 14; i++) {
        float a = sw - i * .045f;
        g_limb(cx, cy, .8f, cx + (R - 2) * sinf(a), cy - (R - 2) * cosf(a), .8f, GREEN, .34f * (1 - i / 14.0f));
    }
    g_text(F_BOLD, 10, cx, cy - R + 13, A_MID, GREEN, .8f, "N", 0);
    float reach = M.pl_radius > 0 ? M.pl_radius : 25;
    for (int i = M.pl_n - 1; i >= 0; i--) {
        float b = M.pl_list[i].bearing * PI / 180, d = clampf(M.pl_list[i].dist / reach, 0, 1) * (R - 8);
        plane(cx + d * sinf(b), cy - d * cosf(b), M.pl_list[i].track, i ? .62f : .85f, i ? 0x9ff0d2 : AMBER, i ? .85f : 1);
    }
    if (!M.pl_ok || !M.pl_near.valid) {
        g_text(F_BOLD, 26, 196, 80, A_LEFT, TEXT, 1, M.pl_ok ? "Clear skies" : "Looking up...", 0);
        g_text(F_MED, 15, 196, 106, A_LEFT, SOFT, 1, M.pl_ok ? "No planes nearby right now" : E.wifi == W_OK ? "Finding planes near you" : "Needs Wi-Fi", 0);
        return;
    }
    typeof(M.pl_near) *n = &M.pl_near;
    g_text(F_BOLD, 14, 188, 31, A_LEFT, 0x8ff0cc, 1, n->airline[0] ? n->airline : n->callsign[0] ? n->callsign : "Private flight", 230);
    if (n->from[0] && n->to[0]) {
        float sz = 44, all;
        while ((all = g_text_w(F_BOLD, sz, n->from) + g_text_w(F_BOLD, sz, n->to) + 76) > 262 && sz > 24) sz -= 2;
        float w = g_text(F_BOLD, sz, 186, 78, A_LEFT, WHITE, 1, n->from, 0), x = 186 + w + 13, u = fmodf(s_time * .35f, 1);
        g_limb(x, 63, 1.2f, x + 50, 63, 1.2f, WHITE, .22f);
        plane(x + 4 + 42 * u, 63, 90, 1.05f, AMBER, sinf(u * PI));
        g_text(F_BOLD, sz, x + 63, 78, A_LEFT, WHITE, 1, n->to, 0);
        char s[60];
        snprintf(s, sizeof(s), "%s to %s", n->from_city, n->to_city);
        g_text(F_MED, 15, 188, 101, A_LEFT, SOFT, 1, s, 250);
    } else {
        g_text(F_BOLD, 40, 186, 76, A_LEFT, WHITE, 1, n->callsign[0] ? n->callsign : "No callsign", 260);
        g_text(F_MED, 15, 188, 101, A_LEFT, SOFT, 1, n->climb > 300 ? "Climbing out" : n->climb < -300 ? "Coming in to land" : "Passing by", 0);
    }
    const char *lab[3] = {"HEIGHT", "SPEED", "LOOK"};
    char v[3][24];
    snprintf(v[0], 24, n->alt >= 1000 ? "%d,%03d ft" : "%d ft", n->alt >= 1000 ? n->alt / 1000 : n->alt, n->alt % 1000);
    snprintf(v[1], 24, "%d %s", (int)far_off(n->speed), P.miles ? "mph" : "km/h");
    snprintf(v[2], 24, "%s %.0f %s", n->dir, far_off(n->dist), unit());
    for (int i = 0; i < 3; i++) {
        g_text(F_BOLD, 10, 188 + i * 88, 126, A_LEFT, DIM, 1, lab[i], 0);
        g_text(F_BOLD, 15, 188 + i * 88, 145, A_LEFT, TEXT, 1, v[i], 0);
    }
    card(462, 12, 162, 146);
    g_textf(F_BOLD, 12, 476, 31, A_LEFT, SOFT, 1, "%d IN THE AIR", M.pl_count);
    for (int i = 1; i < M.pl_n && i < 5; i++) {
        float y = 54 + (i - 1) * 23;
        g_text(F_BOLD, 13, 476, y, A_LEFT, TEXT, 1, M.pl_list[i].callsign[0] ? M.pl_list[i].callsign : M.pl_list[i].type, 82);
        g_textf(F_MED, 13, 610, y, A_RIGHT, SOFT, 1, "%.0f %s", far_off(M.pl_list[i].dist), unit());
    }
    if (M.pl_n < 2) g_text(F_MED, 13, 476, 56, A_LEFT, DIM, 1, "Just this one", 0);
    g_text(F_MED, 10, 610, 150, A_RIGHT, DIM, 1, M.pl_source, 0);
}

// -- Music --------------------------------------------------------------------------
static bool playing(void) { return M.speaker && (!strcmp(M.music_state, "PLAYING") || !strcmp(M.music_state, "BUFFERING")); }
static bool has_song(void) { return M.speaker && (M.music_title[0] || M.music_app[0]) && strcmp(M.music_state, "IDLE"); }
static struct { uint32_t *px, id, tint; float in; } s_cover;
static float s_vol, s_vol0, s_hit_t = 9;   // the volume under your finger; time since a button was pressed
static int64_t s_vol_hold, s_vol_sent;     // your finger wins over the speaker's answers until then
static int s_hit;
static bool s_grab;
enum { VX = 494, VW = 126 };               // the volume slider

void scr_art(uint32_t id, const uint32_t *px, uint32_t tint) {
    if (!s_cover.px) s_cover.px = heap_caps_malloc(ARTP * ARTP * 4, MALLOC_CAP_SPIRAM);
    if (!s_cover.px) return;
    const float R = 16 * GS;
    for (int y = 0; y < ARTP; y++)
        for (int x = 0; x < ARTP; x++) {  // round the corners once, here
            float dx = fmaxf(fmaxf(R - x - .5f, x + .5f - (ARTP - R)), 0), dy = fmaxf(fmaxf(R - y - .5f, y + .5f - (ARTP - R)), 0);
            unsigned a = (unsigned)(clampf(R + .5f - sqrtf(dx * dx + dy * dy), 0, 1) * 256);
            uint32_t c = px[y * ARTP + x];
            s_cover.px[y * ARTP + x] = ((c >> 8 & 0xff00ff) * a & 0xff00ff00) | ((c & 0xff00ff) * a >> 8 & 0xff00ff);
        }
    s_cover.id = id, s_cover.tint = tint, s_cover.in = 0;
}
static bool have_cover(void) { return s_cover.px && s_cover.id && s_cover.id == M.music_art; }
static float volume(void) { return s_grab || E.ms < s_vol_hold ? s_vol : clampf(M.music_vol, 0, 1); }
static float song_pos(void) {
    float t = M.music_pos + (playing() && M.music_at ? (E.ms - M.music_at) / 1000.0f : 0);
    return clampf(t, 0, M.music_dur);
}
static void clock_text(char *s, size_t n, float t) {
    int v = (int)t;
    if (v >= 3600) snprintf(s, n, "%d:%02d:%02d", v / 3600, v / 60 % 60, v % 60);
    else snprintf(s, n, "%d:%02d", v / 60, v % 60);
}
static float level(float u) {                                  // how loud at this place, 0 left .. 1 right: the bass in the middle
    float k = fabsf(u - .5f) * 26;
    int i = (int)k;
    return i >= 13 ? s_band[13] : s_band[i] + (s_band[i + 1] - s_band[i]) * ease3(k - i);
}
static void bars(float x0, float wide, float base, float tall, uint32_t a, uint32_t b, uint32_t c) {
    if (P.visual == 1) {                                       // a wave, mirrored, with an echo behind it
        float mid = base - tall * .5f;
        for (int e = 2; e >= 0; e--)
            for (float x = 0; x < wide; x += 2) {
                float u = x / wide, edge = clampf(fminf(u, 1 - u) * 9, 0, 1), v = level(u) * edge * (.62f + .38f * sinf(u * (19 + e * 7) + s_time * (2.6f - e * .7f) + e));
                float h = fmaxf(.8f, tall * .5f * fabsf(v) * (1 + e * .16f)), y = mid + tall * .10f * edge * sinf(u * 8 - s_time * 1.7f + e * .8f) * (.35f + level(u));
                uint32_t col = u < .5f ? g_mix(a, b, u * 2) : g_mix(b, c, u * 2 - 1);
                g_rrect(x0 + x, y - h, 1.5f, h * 2, .75f, e ? col : g_mix(col, WHITE, .25f), e == 2 ? .16f : e ? .3f : .95f);
            }
        return;
    }
    if (P.visual == 2) {                                       // a wall of little lamps
        int rows = (int)(tall / 9), cols = (int)(wide / 9.4f);
        float sx = wide / cols, sy = tall / rows;
        for (int i = 0; i < cols; i++) {
            float u = (i + .5f) / cols, v = level(u) * rows;
            uint32_t col = u < .5f ? g_mix(a, b, u * 2) : g_mix(b, c, u * 2 - 1);
            for (int j = 0; j < rows; j++) {
                float on = clampf(v - j, 0, 1);
                g_circle(x0 + (i + .5f) * sx, base - (j + .5f) * sy, sx * (.27f + .12f * on), g_mix(col, WHITE, on * .3f * j / rows), .13f + .85f * on);
            }
        }
        return;
    }
    float step = wide / 28, w = step * .66f;
    for (int i = 0; i < 28; i++) {
        int k = i < 14 ? 13 - i : i - 14;  // bass in the middle
        float h = w + s_band[k] * (tall - w), x = x0 + i * step + step * .17f;
        g_rrect(x, base - h, w, h, w / 2, i < 14 ? g_mix(a, b, i / 13.0f) : g_mix(b, c, (i - 14) / 13.0f), .95f);
        if (tall > 80) g_rrect(x, base - w - 8 - s_peak[k] * (tall - w), w, 3, 1.5f, WHITE, .5f);
    }
}
static void tile(uint32_t tint) {  // stands in for a cover
    g_rrect(16, 12, ART, ART, 16, g_mix(0x141a2b, tint, .55f), 1);
    g_rrect(16, 12, ART, ART / 2, 16, WHITE, .05f);
    if (M.music_bt) {
        static const float RUNE[][4] = {{0, -36, 0, 36}, {0, -36, 20, -17}, {20, -17, -20, 18}, {0, 36, 20, 17}, {20, 17, -20, -18}};
        for (int i = 0; i < 5; i++) g_limb(86 + RUNE[i][0], 82 + RUNE[i][1], 3.6f, 86 + RUNE[i][2], 82 + RUNE[i][3], 3.6f, WHITE, 1);
    } else {
        g_limb(75, 104, 3, 75, 58, 3, WHITE, 1), g_limb(107, 97, 3, 107, 51, 3, WHITE, 1), g_limb(75, 60, 5, 107, 53, 5, WHITE, 1);
        g_ellipse(66, 105, 12, 9, -.3f, WHITE, 1), g_ellipse(98, 98, 12, 9, -.3f, WHITE, 1);
    }
}
static void press(int which, float x, float y, float r) {  // a ring where you tapped
    if (s_hit == which && s_hit_t < .35f) g_circle(x, y, r + s_hit_t * 22, WHITE, .28f * (1 - s_hit_t / .35f));
}
static void controls(uint32_t ink) {
    const float cx = 544, y = 60;
    press(0, cx, y, 30), press(-1, cx - 57, y, 16), press(1, cx + 57, y, 16);
    g_circle(cx, y, 30, WHITE, 1);
    if (playing()) g_rrect(cx - 10, y - 12, 7, 24, 2, ink, 1), g_rrect(cx + 3, y - 12, 7, 24, 2, ink, 1);
    else g_tri(cx - 8, y - 13, cx - 8, y + 13, cx + 14, y, ink, 1);
    for (int d = -1; d < 2; d += 2) {
        float a = (d < 0 ? M.speaker_prev : M.speaker_next) ? 1 : .25f, x = cx + d * 50;
        g_tri(x, y - 11, x, y + 11, x + d * 15, y, WHITE, a);
        g_rrect(x + d * 17 - 2, y - 11, 4, 22, 1.5f, WHITE, a);
    }
    // volume: drag it, tap beside the knob for a little more or less, tap the speaker to mute
    float v = volume(), vy = 128;
    bool off = M.music_muted;
    g_rrect(463, vy - 4, 6, 8, 1.5f, WHITE, .9f), g_tri(466, vy, 474, vy - 8, 474, vy + 8, WHITE, .9f);
    if (off) g_limb(478, vy - 4, 1.1f, 485, vy + 4, 1.1f, 0xff8a8a, 1), g_limb(485, vy - 4, 1.1f, 478, vy + 4, 1.1f, 0xff8a8a, 1);
    else {
        g_arc(473, vy, 6.5f, 2, .13f, .37f, WHITE, .9f);
        if (v > .4f) g_arc(473, vy, 11, 2, .13f, .37f, WHITE, .9f);
    }
    g_rrect(VX, vy - 3.5f, VW, 7, 3.5f, WHITE, .18f);
    if (v > .01f) g_rrect(VX, vy - 3.5f, fmaxf(7, VW * v), 7, 3.5f, WHITE, off ? .35f : .95f);
    g_circle(VX + VW * v, vy, s_grab ? 11 : 8, WHITE, 1);
    g_textf(F_MED, 12, cx, 153, A_MID, s_grab ? WHITE : SOFT, 1, off ? "Muted" : "Volume %d%%", (int)lroundf(v * 100));
}
static void music(void) {
    if (!has_song()) {
        backdrop(0x8b3fd6, 320);
        bars(0, 640, 160, 108, 0x4f7cff, 0xd85bff, 0xff7a59);
        g_text(F_BOLD, 18, 20, 32, A_LEFT, WHITE, .9f, "Listening to the room", 0);
        g_text(F_MED, 13, 20, 51, A_LEFT, 0xd9c8f5, .75f, "Sound is only drawn, never stored", 0);
        return;
    }
    bool art = have_cover();
    uint32_t tint = art ? s_cover.tint : M.music_bt ? 0x3f7dff : 0x9a5be6;
    backdrop(tint, 86);
    g_rrect(13, 15, ART + 6, ART + 1, 18, 0, .3f);
    if (!art || s_cover.in < 1) tile(tint);
    if (art) g_image(s_cover.px, ARTP, 16, 12, s_cover.in);

    const char *t = M.music_bt ? "Playing over Bluetooth" : M.music_title[0] ? M.music_title : M.music_app;
    float size = 26;
    while (size > 18 && g_text_w(F_BOLD, size, t) > 264) size -= 2;
    uint32_t light = g_mix(tint, WHITE, .55f);
    if (M.music_bt || !M.music_app[0]) g_text(F_BOLD, 12, 176, 27, A_LEFT, light, 1, M.music_where, 264);
    else {
        float w = g_text(F_BOLD, 12, 176, 27, A_LEFT, light, 1, M.music_app, 130);
        g_text(F_MED, 12, 182 + w, 27, A_LEFT, SOFT, 1, M.music_where, 258 - w);
    }
    g_text(F_BOLD, size, 176, 55, A_LEFT, WHITE, 1, t, 264);
    bool timed = M.music_dur > 1 && !M.music_bt;
    if (M.music_bt) g_text(F_MED, 13, 176, 76, A_LEFT, SOFT, 1, "Cast instead to see the song and cover", 264);
    else g_text(F_MED, 16, 176, 77, A_LEFT, 0xd6dcea, 1, M.music_artist, 264);
    bars(176, 264, timed ? 124 : 151, timed ? 34 : 60, g_mix(tint, 0x4f7cff, .35f), light, g_mix(tint, 0xff7a59, .35f));
    if (timed) {
        float p = song_pos();
        char s[12];
        g_rrect(176, 134, 264, 5, 2.5f, WHITE, .18f);
        g_rrect(176, 134, fmaxf(5, 264 * p / M.music_dur), 5, 2.5f, WHITE, .95f);
        g_circle(176 + 264 * p / M.music_dur, 136.5f, 5, WHITE, M.speaker_seek ? 1 : 0);
        clock_text(s, sizeof(s), p);
        g_text(F_MED, 11, 176, 154, A_LEFT, SOFT, 1, s, 0);
        clock_text(s, sizeof(s), M.music_dur);
        g_text(F_MED, 11, 440, 154, A_RIGHT, SOFT, 1, s, 0);
    }
    controls(g_mix(0x10131f, tint, .18f));
}
static void music_tap(float x, float y) {
    if (x > 450 && y < 102) {
        s_hit = x < 508 ? -1 : x > 580 ? 1 : 0, s_hit_t = 0;
        app_music(s_hit < 0 ? M_PREV : s_hit ? M_NEXT : M_TOGGLE, 0);
    } else if (x > 450 && x < 488) app_music(M_MUTE, 0);
    else if (x > 166 && x <= 450 && y > 118 && M.speaker_seek && M.music_dur > 1 && !M.music_bt) app_music(M_SEEK, clampf((x - 176) / 264, 0, 1) * M.music_dur);
}
static bool on_slider(float x, float y) { return s_cur == S_MUSIC && !s_ban.title[0] && has_song() && x >= 488 && y > 102; }
static void slide(float x, float x0, bool done) {
    if (done && fabsf(x - x0) < 5) s_vol = clampf(s_vol0 + (x > VX + VW * s_vol0 ? .05f : -.05f), 0, 1);  // a tap: one step
    else s_vol = clampf(s_vol0 + (x - x0) / VW, 0, 1);
    if (done ? s_vol != s_vol0 : E.ms - s_vol_sent > 150) {
        static float last = -1;
        if (done || fabsf(last - s_vol) > .01f) app_music(M_VOLUME, s_vol), last = s_vol, s_vol_sent = E.ms;
    }
    s_vol_hold = E.ms + 1200;
}

// -- Focus --------------------------------------------------------------------------
static void focus(void) {
    focus_t f = focus_get(E.ms);
    bool rest = f.phase == FOCUS_BREAK, idle = f.phase == FOCUS_IDLE, run = !idle && !f.paused;
    uint32_t c = rest ? GREEN : AMBER;
    backdrop(rest ? 0x18a07a : 0xc8641f, 200);
    char s[16];
    snprintf(s, sizeof(s), "%02d:%02d", f.left / 60, f.left % 60);
    float w = digits(F_BOLD, 88, 20, 88, WHITE, f.paused ? .55f : 1, s);
    g_text(F_BOLD, 17, 34 + w, 48, A_LEFT, c, 1, idle ? "Ready" : f.paused ? "Paused" : rest ? "Take a break" : "Focus", 0);
    if (f.done_today) g_textf(F_MED, 14, 34 + w, 70, A_LEFT, SOFT, 1, "%d done today", f.done_today);
    else g_text(F_MED, 14, 34 + w, 70, A_LEFT, SOFT, 1, idle ? "Tap play" : "Stay with it", 0);
    float x0 = 24, x1 = 440, p = f.length ? 1 - f.left / (float)f.length : 0, x = x0 + (x1 - x0) * p;
    g_rrect(x0, 150, x1 - x0, 8, 4, WHITE, .12f);
    g_rrect(x0, 150, fmaxf(8, x - x0), 8, 4, c, 1);
    cat_draw_at(clampf(x, 48, 420), 150, .6f, idle || f.paused ? CAT_SLEEP : rest ? CAT_WASH : CAT_WALK, run && !rest ? s_time * .55f : s_time, false, 1);
    float bx = 548;
    g_circle(bx, 64, 40, c, 1);
    if (run) g_rrect(bx - 13, 48, 9, 32, 3, 0x231308, 1), g_rrect(bx + 4, 48, 9, 32, 3, 0x231308, 1);
    else g_tri(bx - 10, 46, bx - 10, 82, bx + 19, 64, 0x231308, 1);
    if (idle) {
        const int MIN[3] = {P.focus_a, P.focus_b, P.focus_c};
        for (int i = 0; i < 3; i++) {
            bool on = f.minutes == MIN[i];
            g_rrect(470 + i * 54, 124, 48, 30, 15, on ? c : WHITE, on ? 1 : .1f);
            g_textf(F_BOLD, 15, 494 + i * 54, 144, A_MID, on ? 0x231308 : TEXT, 1, "%d", MIN[i]);
        }
    } else {
        g_rrect(498, 124, 100, 30, 15, WHITE, .1f);
        g_text(F_BOLD, 14, bx, 144, A_MID, TEXT, 1, "Stop", 0);
    }
}

// -- Claude --------------------------------------------------------------------------
// The creature lives here. When Claude Code runs on your laptop it opens its own
// little laptop and shows what's going on; the lamp beside it is the light.
#define ORANGE 0xD97757
static claude_state_t s_cl;       // what the screen shows now
static float s_cl_t, s_lid;       // seconds since it changed; how far the laptop is open
enum { DESK = 152 };

static uint32_t claude_light(claude_state_t st, float *a) {
    static const uint32_t C[] = {[C_IDLE] = 0xffc58a, [C_HELLO] = 0xffc58a, [C_WORK] = 0xffa83d, [C_ASK] = 0xff4a42, [C_DONE] = 0x46d39a, [C_OOPS] = 0xff4a42, [C_LIMIT] = 0xff4a42};
    *a = st == C_WORK ? .62f + .38f * sinf(s_time * 2.1f) : st == C_ASK ? (fmodf(s_time, .9f) < .5f ? 1 : .12f) : st == C_IDLE ? .35f : st == C_LIMIT ? .4f : .85f;
    return C[st];
}
static void claude_step(float dt) {
    if (E.claude.state != s_cl) s_cl = E.claude.state, s_cl_t = 0;
    s_cl_t += dt;
    static const critter_act_t DO[] = {[C_HELLO] = CR_WAVE, [C_WORK] = CR_TYPE, [C_ASK] = CR_CALL, [C_DONE] = CR_PARTY, [C_OOPS] = CR_SAD, [C_LIMIT] = CR_NAP};
    if (s_cl == C_IDLE) critter_free();
    else critter_job(s_cl == C_DONE && s_cl_t > 12 ? CR_WAVE : DO[s_cl], DESK);
    float want = s_cl != C_IDLE && s_cl != C_LIMIT && critter_there() ? 1 : 0;
    s_lid += (want - s_lid) * (1 - expf(-dt * 7));
    bool here = s_cur == S_CLAUDE && !rules_asleep();
    critter_tilt(here && P.tilt ? E.slope : 0, here && P.tilt && E.shook);
    if (here && P.knock && E.knock) critter_wake();
    loc_t l = local(E.utc);
    critter_step(dt, E.utc && prefs_night(l.h, l.mi), playing());
}
// What's left of your Claude limits: a little battery each, and until when it has to last.
static void limit_row(float y, claude_limit_t l, const char *till, float a) {
    if (l.left < 0) return;
    const float x = 458;
    uint32_t c = l.left >= 30 ? 0xe9edf7 : l.left >= 10 ? 0xffc15c : 0xff6b62;
    g_rrect(x, y - 11, 25, 12, 3.5f, WHITE, .2f * a), g_rrect(x + 25.5f, y - 7.5f, 2, 5, 1, WHITE, .3f * a);
    if (l.left > 0) g_rrect(x + 2, y - 9, 3 + 18 * l.left / 100.0f, 8, 2, c, a);
    g_textf(F_BOLD, 15, x + 70, y, A_RIGHT, c, a, "%d%%", l.left);
    g_text(F_MED, 13, x + 75, y, A_LEFT, 0xaeb6cc, a, till, 92);
}
static bool has_limits(void) { return P.claude_limits && (E.claude.five.left >= 0 || E.claude.week.left >= 0); }
static void limits(float y, float a) {
    if (!has_limits()) return;
    char t[24] = "left";  // the app counts what's used, so say which one this is
    if (E.claude.five.reset) {
        loc_t l = local(E.claude.five.reset);
        char c[12];
        hhmm(c, sizeof(c), l.h, l.mi, true);
        snprintf(t, sizeof(t), "%still %s", P.clock12 ? "" : "left ", c);
    }
    limit_row(y, E.claude.five, t, a);
    if (E.claude.week.reset && E.claude.week.left < 30) snprintf(t, sizeof(t), "left till %.3s", WD[local(E.claude.week.reset).wd]);  // low: until when matters
    else strcpy(t, "left this week");
    limit_row(E.claude.five.left < 0 ? y : y + 21, E.claude.week, t, a);
}
static void spent(int secs, char *o, size_t n) {
    if (secs < 60) snprintf(o, n, "%d seconds", secs);
    else if (secs < 3600) snprintf(o, n, "%d min", (secs + 30) / 60);
    else snprintf(o, n, "%d h %d min", secs / 3600, secs / 60 % 60);
}
static void claude(void) {
    static const uint32_t TINT[] = {[C_IDLE] = 0xa8502f, [C_HELLO] = 0xa8502f, [C_WORK] = 0xb8651c, [C_ASK] = 0xc22f35, [C_DONE] = 0x15875f, [C_OOPS] = 0xc22f35, [C_LIMIT] = 0x7d2a4a};
    backdrop(TINT[s_cl], 150);
    const float gy = 150;
    g_rect(0, gy, GW, GH - gy, 0x000000, .28f), g_rect(0, gy, GW, 1, WHITE, .10f);
    // the lamp
    float a;
    uint32_t c = claude_light(s_cl, &a);
    g_glow(75, 62, 104, c, .5f * a);
    for (int y = 66; y < (int)gy; y++) {  // the beam
        float k = (y - 66) / (gy - 66), x0 = 62 - 44 * k, x1 = 90 + 60 * k;
        g_rect(x0, y, x1 - x0, 1, c, .07f * a);
    }
    g_limb(34, gy - 2, 2, 34, 50, 2, 0x5b6379, 1), g_limb(34, 50, 2, 44, 38, 2, 0x5b6379, 1), g_limb(44, 38, 2, 68, 40, 2, 0x5b6379, 1);
    g_rrect(20, gy - 4, 28, 5, 2.5f, 0x5b6379, 1);
    g_circle(76, 64, 7, g_mix(0x3a3f50, g_mix(c, WHITE, .45f), .25f + .75f * a), 1);
    g_tri(76, 34, 57, 61, 95, 61, 0x8b93a8, 1), g_rrect(56, 58, 40, 5, 2, 0x8b93a8, 1);
    // the creature, and its laptop in front of it
    if (!(scr_bare & 4)) critter_draw(gy, 4.4f, s_cl == C_IDLE ? 0 : c);
    float lid = 3 + 23 * s_lid;
    g_rrect(DESK - 33, gy - lid, 66, lid, 3.5f, 0x2b3042, 1);
    g_rrect(DESK - 33, gy - lid, 66, 1.5f, .7f, WHITE, .25f);
    if (s_lid > .3f) critter_spark(DESK, gy - 1 - lid / 2, 7.5f * s_lid, s_cl == C_WORK ? s_time * 1.6f : 0, g_mix(c, WHITE, .35f), (s_lid - .3f) * 1.4f * (.45f + .55f * a));
    g_rrect(DESK - 38, gy - 3, 76, 4, 2, 0x454c63, 1);

    char s[64];
    if (s_cl == C_IDLE) {
        static const char *const MOOD[] = {[CR_LOOK] = "Looking around", [CR_WALK] = "Out for a walk", [CR_RUN] = "In a hurry", [CR_HOP] = "Happy to see you", [CR_NAP] = "Having a nap",
                                           [CR_DANCE] = "Dancing to your music", [CR_CHASE] = "Something shiny!", [CR_WAVE] = "Saying hello", [CR_TYPE] = "", [CR_CALL] = "", [CR_PARTY] = "", [CR_SAD] = "", [CR_SLIDE] = "Wheee!", [CR_SHAKE] = "Again!", [CR_DIZZY] = "Everything is spinning", [CR_HOLD] = "", [CR_PERK] = "What was that?"};
        g_text(F_BOLD, 19, 124, 35, A_LEFT, WHITE, .95f, "Claude", 0);
        g_text(F_MED, 14, 124, 55, A_LEFT, 0xe9c4b3, .85f, MOOD[critter_act()], 0);
        if (E.utc) {
            loc_t l = local(E.utc);
            hhmm(s, sizeof(s), l.h, l.mi, false);
            g_text(F_BOLD, 30, 620, 42, A_RIGHT, WHITE, .85f, s, 0);
        }
        limits(66, .85f);
        return;
    }
    const claude_view_t *v = &E.claude;
    float in = clampf(s_cl_t * 3, 0, 1), x = 262 + 18 * (1 - in) * (1 - in);
    static const char *const HEAD[] = {[C_HELLO] = "Hi there!", [C_WORK] = "Working", [C_ASK] = "Claude needs you", [C_DONE] = "All done", [C_OOPS] = "That didn't work", [C_LIMIT] = "Limit reached"};
    uint32_t light = g_mix(c, WHITE, .45f);
    float w = g_text(F_BOLD, 15, x, 42, A_LEFT, light, in, v->project[0] ? v->project : "Claude Code", 220);
    if (v->more > 0) {
        snprintf(s, sizeof(s), "+%d more", v->more);
        float cw = g_text_w(F_BOLD, 12, s) + 18;
        g_rrect(x + w + 12, 28, cw, 20, 10, WHITE, .14f * in), g_text(F_BOLD, 12, x + w + 12 + cw / 2, 42, A_MID, WHITE, in, s, 0);
    }
    g_text(F_BOLD, 36, x - 1, 88, A_LEFT, WHITE, in, HEAD[s_cl], 0);
    limits(114, in);
    const float room = has_limits() ? 450 - x : 0;
    if (s_cl == C_WORK) {
        snprintf(s, sizeof(s), v->secs < 3600 ? "%d:%02d" : "%d:%02d:%02d", v->secs < 3600 ? v->secs / 60 : v->secs / 3600, v->secs < 3600 ? v->secs % 60 : v->secs / 60 % 60, v->secs % 60);
        float dw = 0, full = 0;
        for (const char *p = s; *p; p++) full += *p == ':' ? 12 : 22.5f;
        dw = full;
        digits(F_BOLD, 36, 618 - dw, 88, light, in, s);
        const char *what = v->kind == 'r' ? "Reading files" : v->kind == 'w' ? "Writing files" : v->kind == 'b' ? "Running code" : v->kind == 's' ? "Looking things up" :
                           v->kind == 'a' ? "Its helpers are on it" : v->kind == 'u' ? "Using the browser" : v->kind == 'x' ? "Using a tool" : "Thinking it through";
        g_text(F_MED, 18, x, 118, A_LEFT, 0xf1dcc6, in, what, room);
    } else if (s_cl == C_DONE) {
        if (v->secs > 0) {
            char t[24];
            spent(v->secs, t, sizeof(t));
            snprintf(s, sizeof(s), "It took %s", t);
        } else snprintf(s, sizeof(s), "Your turn");
        g_text(F_MED, 18, x, 118, A_LEFT, 0xcdeedd, in, s, room);
        if (v->done_today > 1) g_textf(F_MED, 13, 618, 42, A_RIGHT, 0xcdeedd, .8f * in, "%d done today", v->done_today);
        if (s_cl_t < 7)
            for (int i = 0; i < 40; i++) {
                static const uint32_t K[] = {0xffd23f, 0x3bceac, 0xff8fb0, 0x4f9dff, ORANGE};
                float yy = i * -9 + s_cl_t * (70 + i % 5 * 18);
                if (yy > -8 && yy < gy - 4) g_ellipse(70 + (i * 67) % 190 + 7 * sinf(s_cl_t * 3 + i), yy, 3.6f, 2, s_cl_t * 4 + i, K[i % 5], clampf(7 - s_cl_t, 0, 1));
            }
    } else {
        int64_t back = v->week.left == 0 ? v->week.reset : v->five.left == 0 ? v->five.reset : 0;
        snprintf(s, sizeof(s), "%s", s_cl == C_HELLO ? "Ready when you are" : "Look at your laptop");
        if (s_cl == C_LIMIT && back) {
            loc_t b = local(back);
            int days = (int)(b.day - local(E.utc).day);
            char t[12];
            hhmm(t, sizeof(t), b.h, b.mi, true);
            if (days < 2) snprintf(s, sizeof(s), "%s%s %s", days < 1 ? "Back" : "Tomorrow", days < 1 || !P.clock12 ? " at" : "", t);
            else snprintf(s, sizeof(s), "Back %.3s %s", WD[b.wd], t);
        }
        g_text(F_MED, 18, x, 118, A_LEFT, s_cl == C_HELLO ? 0xf1dcc6 : 0xffd6d2, in, s, room);
    }
}
// On every other screen the light is a thin, faint line along the bottom edge.
static void claude_line(void) {
    float its = P.slot[S_CLAUDE], away = its < 0 ? 1 : clampf(fminf(fabsf(s_pos - its), fabsf(s_pos + P.n - its)), 0, 1), a;
    if (!P.claude_line || s_cl == C_IDLE || s_cl == C_HELLO || (s_cl == C_DONE && s_cl_t > 60) || away <= 0) return;
    uint32_t c = claude_light(s_cl, &a);
    g_rect(0, GH - 2, GW, 2, c, .35f * a * away);
}

// -- night -----------------------------------------------------------------------------
static float s_night;             // 0 the normal screens, 1 the night screen; black in between
bool scr_asleep(void) { return rules_asleep(); }
static float mound(float x) { return 137 + (x - 385) * (x - 385) * .00021f; }
static float night_hill(float x, int k) { return k == 2 ? mound(x) : hill(x + 150 * k, k) + (k ? 6 : 2); }
static float s_stir, s_up;            // a knock at night: for how long the cat looks up, and how far its head is up
static void night_sky(void) {     // into Home's background, which nobody sees meanwhile
    if (s_sky_key == -2 && s_sky) return;
    if (!s_sky) s_sky = heap_caps_malloc(PW * PH * 4, MALLOC_CAP_SPIRAM);
    if (!s_sky) return;
    s_sky_key = -2;
    uint32_t seed = 7;
    for (int y = 0; y < PH; y++) {
        float t = y / (float)PH;
        uint32_t a = t < .55f ? g_mix(0x04051a, 0x141238, t / .55f) : g_mix(0x141238, 0x35265c, (t - .55f) / .45f), b = a;
        for (int x = 0; x < PW; x++) {  // a pinch of noise, so the sky fades without stripes
            seed = seed * 1664525u + 1013904223u;
            int n = (int)(seed >> 16 & 3) - 1;
            int r = (int)(b >> 16 & 255) + n, g = (int)(b >> 8 & 255) + n, l = (int)(b & 255) + n;
            s_sky[y * PW + x] = (uint32_t)((r < 0 ? 0 : r) << 16 | (g < 0 ? 0 : g) << 8 | (l < 0 ? 0 : l));
        }
    }
    uint32_t *keep = g_px;
    g_px = s_sky;
    g_origin(0, 0), g_clip(0, 0, PW, PH), g_fade(1);
    for (int i = 0; i < 90; i++) g_circle((i * 131 + 17) % 640, (i * 47 + i * i * 3) % 118, i % 7 ? .6f : .95f, 0xdfe4ff, .16f + (i % 5) * .07f);
    g_glow(566, 48, 120, 0x9fa8ff, .24f), g_glow(566, 48, 52, 0xfff0cf, .30f);
    g_crescent(566, 48, 25, 0xf6e9c6, 1);
    static const uint32_t H[3] = {0x1d1a48, 0x15133a, 0x0d0c28};
    for (int k = 0; k < 3; k++)
        g_land(night_hill, k, H[k]);
    g_px = keep;
}
static void night(void) {
    night_sky();
    if (s_sky) memcpy(g_px, s_sky, PW * PH * 4);
    float t = s_time;
    for (int i = 0; i < 26; i++) {
        float a = .5f + .5f * sinf(t * (.35f + i % 5 * .13f) + i * 2.3f);
        g_circle((i * 211 + 40) % 640, 8 + (i * 61) % 96, i % 4 ? .9f : 1.35f, WHITE, .75f * a * a);
    }
    float u = fmodf(t, 47);       // now and then, a wish
    if (u < .9f) {
        float x = 90 + fmodf(floorf(t / 47) * 173, 330) + 170 * u, y = 14 + 52 * u, a = sinf(u / .9f * PI);
        g_limb(x, y, 1.3f, x - 44, y - 13.5f, .2f, WHITE, .8f * a);
    }
    g_cloud(fmodf(t * 1.6f + 420, 800) - 80, 66, 1.5f, 0x8f8fd0, .10f), g_cloud(fmodf(t * 1.1f, 800) - 80, 40, 1.1f, 0x8f8fd0, .08f);
    if (E.utc) {
        loc_t l = local(E.utc);
        char s[12];
        hhmm(s, sizeof(s), l.h, l.mi, false);
        g_text(F_BOLD, 58, 34, 104, A_LEFT, 0xc9ceff, .5f, s, 0);
    }
    const float cx = 352, kx = 424;
    cat_draw_asleep(cx, mound(cx) + 4, 1.15f, s_up, t * .8f, .30f);
    critter_draw_at(kx, mound(kx) + 4, 3.5f, CR_NAP, t * .8f, false, .62f);
    for (int i = 0; i < 3; i++) {
        float k = fmodf(t * .22f + i / 3.0f, 1);
        g_text(F_BOLD, 9 + 7 * k, cx + 26 - 16 * k, mound(cx) - 26 - 36 * k, A_MID, WHITE, .5f * sinf(k * PI) * (1 - s_up), "z", 0);
    }
    for (int i = 0; i < 24; i++) {
        float x = 250 + i * 12.7f + (i * 7) % 9, y = mound(x), h = 4 + (i * 5) % 5;
        g_limb(x, y + 4, 1.4f, x + 1.2f * sinf(t * .7f + i * .7f), y - h, .4f, 0x0d0c28, 1);
    }
}

// -- setup, pop-ups ------------------------------------------------------------------
static int64_t s_touched;         // when the screen was, or a button pressed
static void qr(const char *text, float x, float y);
static bool can_go_back(void) { return E.ssid[0] && !E.problem[0]; }
static void setup(void) {
    backdrop(0x2f7fd6, 480);
    char text[80];
    snprintf(text, sizeof(text), "WIFI:T:WPA;S:%s;P:%s;;", E.ap_name, E.ap_pass);
    qr(text, 16, 12);
    g_text(F_BOLD, 24, 186, 44, A_LEFT, WHITE, 1, E.problem[0] ? "Let's try again" : "Set me up", 0);
    g_text(F_MED, 15, 186, 70, A_LEFT, E.problem[0] ? AMBER : SOFT, 1, E.problem[0] ? E.problem : "Scan with your phone's camera, then", 0);
    g_text(F_MED, 15, 186, 90, A_LEFT, SOFT, 1, E.problem[0] ? "Scan, then type the password again." : "pick your Wi-Fi on the page that opens.", 0);
    g_textf(F_MED, 14, 186, 122, A_LEFT, DIM, 1, "Network");
    g_text(F_BOLD, 14, 262, 122, A_LEFT, TEXT, 1, E.ap_name, 0);
    g_textf(F_MED, 14, 186, 144, A_LEFT, DIM, 1, "Password");
    g_text(F_BOLD, 14, 262, 144, A_LEFT, TEXT, 1, E.ap_pass, 0);
    if (can_go_back()) {
        g_rrect(538, 9, 92, 30, 15, WHITE, .13f);
        g_text(F_BOLD, 14, 584, 29, A_MID, WHITE, 1, "Go back", 0);
    }
    cat_draw_at(562, 154, 1.3f, fmodf(s_time, 9) < 6 ? CAT_SIT : CAT_LOVE, s_time, true, 1);
}

// -- the menu: hold a finger on any screen --------------------------------------------
static bool s_menu, s_held;       // it's open; the finger that opened it is still down
static float s_menu_in;
static int64_t s_menu_t;          // last touched
enum { TX = 14, TY = 48, TW = 144, TH = 106, TSTEP = 156, CARDS = 4 };
static void menu(void) {
    float a = s_menu_in;
    g_rect(0, 0, GW, GH, 0x05070d, .95f * a);
    g_fade(a);
    float up = (1 - a) * 14;
    g_text(F_BOLD, 18, 20, 33, A_LEFT, WHITE, 1, "Settings", 0);
    static const char *const T[] = {"Control centre", "Wi-Fi", "Turn it over", "Close"}, *const B[] = {"Change everything", "Opens setup", "If it's upside down", "Back to the screen"};
    static const uint32_t C[] = {0x3ed1a0, 0x4d9dff, 0xffb35c, 0x8d97ad};
    for (int i = 0; i < CARDS; i++) {
        float x = TX + i * TSTEP, cx = x + TW / 2, y = TY + 36 + up;
        g_rrect(x, TY + up, TW, TH, 16, C[i], .17f);
        if (!i) {  // sliders
            for (int k = -1; k < 2; k++) g_rrect(cx - 19, y + k * 11 - 1.75f, 38, 3.5f, 1.75f, C[i], .45f), g_circle(cx + (k ? -8 * k : 9), y + k * 11, 4.8f, C[i], 1);
        } else if (i == 1) {  // Wi-Fi waves
            g_arc(cx, y + 13, 27, 4.5f, -.125f, .125f, C[i], 1), g_arc(cx, y + 13, 16.5f, 4.5f, -.125f, .125f, C[i], 1);
            g_circle(cx, y + 10, 4.5f, C[i], 1);
        } else if (i == 2) {  // round arrow
            g_arc(cx, y, 15, 4.5f, .08f, .84f, C[i], 1);
            g_tri(cx - 14, y - 17, cx - 2, y - 13, cx - 11, y - 3, C[i], 1);
        } else g_limb(cx - 11, y - 11, 2.4f, cx + 11, y + 11, 2.4f, C[i], 1), g_limb(cx + 11, y - 11, 2.4f, cx - 11, y + 11, 2.4f, C[i], 1);
        g_text(F_BOLD, 16, cx, TY + 78 + up, A_MID, WHITE, 1, T[i], TW - 12);
        g_text(F_MED, 12, cx, TY + 95 + up, A_MID, SOFT, 1, B[i], TW - 10);
    }
    g_fade(1);
}
static void menu_tap(float x, float y) {
    int i = (int)((x - TX) / TSTEP);
    if (y < TY || x < TX) i = 3;       // outside the cards closes it too
    if (i != 2) s_menu = false;        // turning over leaves it open, to turn back
    if (i < 3) app_do(i == 0 ? DO_PAIR : i == 1 ? DO_SETUP : DO_TURN);
}

// -- the way into the control centre ---------------------------------------------------
static char s_url[48], s_code[12];
static int64_t s_pair_t;               // when it came up, 0 = it isn't
static float s_pair_in;
enum { PAIR_MS = 120000 };
void scr_pair(const char *url, const char *code) {
    if (code) snprintf(s_url, sizeof(s_url), "%s", url), snprintf(s_code, sizeof(s_code), "%.3s %s", code, code + 3), s_menu = false, scr_sleep(false);
    s_pair_t = code ? E.ms + !E.ms : 0;
}
bool scr_pairing(void) { return s_pair_t != 0; }
static void qr(const char *text, float x, float y) {   // on a white card, 148 x 148
    static uint8_t bits[45 * 45];
    static int size;
    static char made[80];
    if (strcmp(made, text)) {
        snprintf(made, sizeof(made), "%s", text);
        if (!app_qr(text, bits, sizeof(bits), &size)) size = 0;
    }
    g_rrect(x, y, 148, 148, 12, WHITE, 1);
    if (!size) return;
    int m = 132 / size, o = (148 - m * size) / 2;
    for (int j = 0; j < size; j++)
        for (int i = 0; i < size; i++)
            if (bits[j * size + i]) g_rect(x + o + i * m, y + o + j * m, m, m, 0x000000, 1);
}
static void pairing(float in) {
    float up = (1 - in) * 16, left = clampf(1 - (E.ms - s_pair_t) / (float)PAIR_MS, 0, 1);
    g_rect(0, 0, GW, GH, 0x070b12, in);
    g_fade(in);
    g_glow(560, 60, 260, 0x18a07a, .22f);
    qr(s_url, 16, 12 + up);
    g_text(F_BOLD, 22, 186, 38 + up, A_LEFT, WHITE, 1, "Control centre", 0);
    g_text(F_MED, 14, 186, 60 + up, A_LEFT, SOFT, 1, "Scan this with your phone's camera,", 0);
    float w = g_text(F_MED, 14, 186, 79 + up, A_LEFT, SOFT, 1, "or open ", 0);
    w += g_text(F_BOLD, 14, 186 + w, 79 + up, A_LEFT, 0x8ff0cc, 1, "deskbar.local", 0);
    g_text(F_MED, 14, 186 + w, 79 + up, A_LEFT, SOFT, 1, " and type", 0);
    digits(F_BOLD, 46, 185, 128 + up, WHITE, 1, s_code);
    g_rrect(186, 145 + up, 200, 4, 2, WHITE, .12f), g_rrect(186, 145 + up, fmaxf(4, 200 * left), 4, 2, 0x3ed1a0, 1);
    cat_draw_at(560, 152 + up, 1.3f, fmodf(s_time, 9) < 6 ? CAT_SIT : CAT_LOVE, s_time, true, 1);
    g_fade(1);
}

static float banner_in(float dt) {  // how far the pop-up has come in: 0 not there, 1 all the way
    if (!s_ban.title[0]) return 0;
    s_ban.t += dt;
    const float life = 9;
    if (s_ban.t > life) {
        s_ban.title[0] = 0;
        return 0;
    }
    float in = clampf(fminf(s_ban.t * 3.5f, (life - s_ban.t) * 3.5f), 0, 1);
    return 1 - (1 - in) * (1 - in);
}
static void banner(float in) {
    bool goal = !strcmp(s_ban.kind, "goal");
    uint32_t c = goal ? 0xA50044 : !strcmp(s_ban.kind, "goal_against") ? 0x3c465c : !strcmp(s_ban.kind, "event") ? 0x5b46c8 : !strcmp(s_ban.kind, "claude") ? 0xb34a35 : 0x0f8a66;
    float y = -130 + 156 * in;
    g_rrect(60, y, 520, 118, 24, c, 1);
    g_rrect(60, y, 520, 52, 24, WHITE, .07f);
    if (goal)
        for (int i = 0; i < 46; i++) {
            static const uint32_t K[] = {0xffd23f, 0x3bceac, 0xff8fb0, 0x4f9dff, 0xff9f45};
            float yy = fmodf(i * 37 + s_ban.t * (60 + i % 5 * 16), 190) - 10;
            g_ellipse((i * 113) % 640 + 8 * sinf(s_ban.t * 3 + i), yy, 4, 2.2f, s_ban.t * 4 + i, K[i % 5], in);
        }
    if (!strcmp(s_ban.kind, "claude")) critter_draw_at(134, y + 98, 4.2f, CR_CALL, s_time, false, 1);
    else cat_draw_at(134, y + 106, 1.05f, goal ? CAT_POUNCE : CAT_LOVE, s_time, false, 1);
    g_text(F_BOLD, 34, 216, y + 58, A_LEFT, WHITE, 1, s_ban.title, 345);
    g_text(F_MED, 18, 216, y + 86, A_LEFT, WHITE, .88f, s_ban.body, 345);
}

// -- the strip of screens -------------------------------------------------------------
static void (*const DRAW[S_COUNT])(void) = {[S_HOME] = home, [S_CALENDAR] = calendar, [S_WEATHER] = weather, [S_CLAUDE] = claude,
                                            [S_FOCUS] = focus, [S_FOOTBALL] = football, [S_PLANES] = planes, [S_MUSIC] = music};

// While sliding, each screen is drawn once and then only moved: that's what makes it smooth.
static int at(void) { return P.slot[s_cur] < 0 ? 0 : P.slot[s_cur]; }   // where the page is in the row
bool scr_busy(void) { return s_drag || fabsf(s_pos - at()) > .001f; }
static uint32_t *s_snap[2];
static int s_snap_of[2] = {-1, -1};
static int s_from_k = 99, s_from_i;  // when the bar changes page itself, the old page stands in this place of the strip
static bool snap(int n) {
    if (!s_snap[n]) s_snap[n] = heap_caps_malloc(PW * PH * 4, MALLOC_CAP_SPIRAM);
    return s_snap[n] != NULL;
}
static void one(int i, float off) {
    if (i == S_HOME) {
        paint_sky();
        if (s_sky) blit(s_sky);
    }
    g_clip(s_from, 0, s_to, PH);
    g_origin(off, 0);
    DRAW[i]();
    g_origin(0, 0), g_clip(0, 0, PW, PH);
}
static void strip(void) {
    int a = (int)floorf(s_pos);
    bool sliding = scr_busy();
    if (!sliding) s_snap_of[0] = s_snap_of[1] = -1, s_from_k = 99;
    for (int k = a; k <= a + 1; k++) {
        float off = roundf((k - s_pos) * PW);
        if (off <= -PW || off >= PW) continue;
        int i = k == s_from_k ? s_from_i : P.page[((k % P.n) + P.n) % P.n], n = k & 1;
        if (sliding && s_snap_of[n] != k && snap(n)) {
            uint32_t *keep = g_px;
            g_px = s_snap[n], s_from = s_off = 0, s_to = PW;
            one(i, 0);
            g_px = keep, s_snap_of[n] = k;
        }
        s_from = off > 0 ? (int)off : 0, s_to = off < 0 ? PW + (int)off : PW, s_off = (int)off;
        if (sliding && s_snap_of[n] == k) blit(s_snap[n]);
        else one(i, off / GS);
    }
    s_from = s_off = 0, s_to = PW;
}

void scr_init(uint32_t seed) {
    cat_init(seed);
    cat_range(46, GW - 46);
    critter_init(seed * 7 + 3);
    focus_prefs();
}
static uint32_t s_rev;
void scr_model(const model_t *m) { M = *m, s_rev++; }
uint32_t scr_rev(void) { return s_rev; }
void scr_changed(void) { s_rev++; }
screen_t scr_now(void) { return s_cur; }
// The last page changes and who made them: "bar.py pages" shows them.
static struct { int64_t ms; int8_t page; const char *why; } s_went[10];
static void went(int page, const char *why) {
    memmove(s_went + 1, s_went, sizeof(s_went) - sizeof(s_went[0]));
    s_went[0].ms = E.ms, s_went[0].page = (int8_t)page, s_went[0].why = why;
}
void scr_history(char *o, size_t n) {
    static const char *const NAME[S_COUNT] = {[S_HOME] = "home", [S_CALENDAR] = "calendar", [S_WEATHER] = "weather", [S_CLAUDE] = "claude",
                                              [S_FOCUS] = "focus", [S_FOOTBALL] = "football", [S_PLANES] = "planes", [S_MUSIC] = "music"};
    int at = snprintf(o, n, "now %s%s;", NAME[s_cur], rules_asleep() ? ", asleep" : "");
    for (int i = 0; i < 10 && s_went[i].why && at < (int)n; i++)
        at += snprintf(o + at, n - at, " %s (%s) %d s ago;", s_went[i].page < 0 ? "-" : NAME[(int)s_went[i].page], s_went[i].why, (int)((E.ms - s_went[i].ms) / 1000));
}
void scr_go(screen_t s) { s_cur = P.slot[s] < 0 ? S_HOME : s, s_pos = at(), s_from_k = 99; }
void scr_pick(screen_t s) { s_touched = E.ms, rules_wake(), rules_hand(s), scr_go(s), went(s, "picked"); }
static void show(screen_t s) {    // the new page slides in from the right, whichever it is
    if (s == s_cur) return;
    int was = s_cur;
    s_cur = s;
    s_from_i = was, s_from_k = at() - 1;
    s_snap_of[0] = s_snap_of[1] = -1;
    s_pos = at() - 1 + .001f, s_drag = false;
}
void scr_prefs(void) {            // the settings changed: some page may have moved, or gone
    s_drag = s_grab = false, s_snap_of[0] = s_snap_of[1] = -1, s_rev++;
    focus_prefs();
    scr_go(s_cur);
    rules_prefs();
}
void scr_show(screen_t s) {       // from the control centre: like picking it, but it slides in
    s_touched = E.ms;
    if (P.slot[s] < 0) return;
    if (rules_asleep()) rules_wake(), scr_go(S_HOME);
    show(s), rules_hand(s), went(s, "control centre");
}
void scr_look(model_t *m, claude_view_t *c) { *m = M, *c = E.claude; }
uint32_t scr_cover(uint32_t *px, uint32_t *tint) {
    if (!have_cover()) return 0;
    if (px) memcpy(px, s_cover.px, ARTP * ARTP * 4), *tint = s_cover.tint;
    return s_cover.id;
}
uint32_t scr_crests(void) { return s_crest_n; }
bool scr_crest_look(int slot, char id[12], uint32_t *px) {
    const crest_t *c = &s_crests[slot];
    if (!c->small) return false;
    memcpy(id, c->id, 12), memcpy(px, c->large, (CRESTP * CRESTP + CRESTP_S * CRESTP_S) * 4);
    return true;
}
bool scr_pet(const char *what) {
    static const struct { const char *what; cat_act_t act; float secs; } T[] = {
        {"love", CAT_LOVE, 5}, {"nap", CAT_SLEEP, 40}, {"play", CAT_HUNT, 2.5f}, {"wash", CAT_WASH, 6}, {"stretch", CAT_STRETCH, 2.2f}, {"run", CAT_RUN, 0}, {"sit", CAT_SIT, 12}};
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
        if (!strcmp(T[i].what, what)) {
            if (s_cur != S_HOME || rules_asleep()) scr_show(S_HOME);
            if (T[i].act == CAT_LOVE) cat_touch(cat_x(), 0);
            else cat_do(T[i].act, T[i].secs);
            return true;
        }
    return false;
}
void scr_sleep(bool on) {
    if (on) rules_sleep(), went(-1, "control centre");
    else if (rules_asleep()) rules_wake(), scr_go(S_HOME), went(S_HOME, "control centre");
    s_touched = E.ms;
}
void scr_event(int64_t start) { s_soon = start; }
void scr_step(int d) {
    s_touched = E.ms;
    if (rules_asleep()) {             // like a touch: it only wakes
        rules_wake(), scr_go(S_HOME), went(S_HOME, "woken by button");
        return;
    }
    int to = at() + d;
    if (to < 0) to = P.n - 1, s_pos = P.n;
    else if (to >= P.n) to = 0, s_pos = -1;
    s_cur = P.page[to], s_from_k = 99;
    rules_hand(s_cur), went(s_cur, "button");
}
void scr_message(const char *t, const char *b) {
    s_msg = t != NULL;
    snprintf(s_msg_t, sizeof(s_msg_t), "%s", t ? t : "");
    snprintf(s_msg_b, sizeof(s_msg_b), "%s", b ? b : "");
}
void scr_banner(const char *kind, const char *title, const char *body) {
    snprintf(s_ban.kind, sizeof(s_ban.kind), "%s", kind);
    snprintf(s_ban.title, sizeof(s_ban.title), "%s", title);
    snprintf(s_ban.body, sizeof(s_ban.body), "%s", body);
    s_ban.t = 0;
    if (!strcmp(kind, "goal")) cat_do(CAT_RUN, 0);
}

static void tap(float x, float y) {
    if (s_ban.title[0]) {
        s_ban.t = fmaxf(s_ban.t, 8.7f);
        return;
    }
    if (s_cur == S_HOME) cat_touch(x, y);
    else if (s_cur == S_CLAUDE) critter_touch(x);
    else if (s_cur == S_FOCUS) {
        if (x > 490 && y < 112) focus_toggle(E.ms);
        else if (x > 460 && y >= 112) {
            if (focus_get(E.ms).phase != FOCUS_IDLE) focus_stop();
            else focus_minutes(x < 521 ? P.focus_a : x < 575 ? P.focus_b : P.focus_c);
        }
    } else if (s_cur == S_MUSIC && has_song()) music_tap(x, y);
}

static bool s_waking;
void scr_touch(bool down, float x, float y) {
    s_was_down = s_down, s_down = down;
    if (down) s_touched = E.ms;
    if (s_msg) return;
    if (down && !s_was_down && E.wifi != W_SETUP && rules_asleep()) {  // the first touch only wakes it
        rules_wake();
        scr_go(S_HOME), went(S_HOME, "woken by touch");
        s_waking = true;
    }
    if (s_waking) {
        s_waking = down;
        return;
    }
    if (s_pair_t) {                  // a tap anywhere takes the code away
        if (down && !s_was_down) s_x0 = -99;
        if (!down && s_was_down && s_x0 == -99) s_pair_t = 0;
        return;
    }
    if (down && !s_was_down) s_down_t = s_menu_t = E.ms;
    if (E.wifi == W_SETUP) {
        if (down && !s_was_down) s_x0 = x, s_y0 = y;
        else if (!down && s_was_down && can_go_back() && s_x0 > 510 && s_y0 < 56) app_do(DO_BACK);
        return;
    }
    if (s_menu) {
        if (down && !s_was_down) s_x0 = x, s_y0 = y;
        if (!down && s_was_down && !s_held) menu_tap(s_x0, s_y0);
        if (!down) s_held = false;
        return;
    }
    if (s_grab) {  // the volume slider keeps your finger until you let go
        if (down) s_lx = x;
        slide(s_lx, s_x0, !down);
        s_grab = down;
        return;
    }
    if (down && !s_was_down && !scr_busy() && on_slider(x, y)) {
        s_vol = s_vol0 = volume();
        s_x0 = s_lx = x, s_grab = true;
        return;
    }
    if (down && !s_was_down) s_x0 = s_lx = x, s_y0 = y, s_vx = 0, s_drag = false, s_pos0 = s_pos;
    else if (down) {
        if (!s_drag && fabsf(x - s_x0) > 14) s_drag = true, s_x0 = x;
        s_vx = s_vx * .6f + (x - s_lx) * .4f, s_lx = x;
        if (s_drag) s_pos = s_pos0 - (x - s_x0) / GW;
        else if (E.ms - s_down_t > 900 && fabsf(y - s_y0) < 14 && !s_ban.title[0]) s_menu = s_held = true, s_menu_t = E.ms;
    } else if (s_was_down) {
        if (s_drag) {
            float moved = s_pos - s_pos0;
            int to = at() + (moved > .16f || s_vx < -7 ? 1 : moved < -.16f || s_vx > 7 ? -1 : 0);
            if (to < 0) to = P.n - 1, s_pos += P.n;               // round the corner
            else if (to >= P.n) to = 0, s_pos -= P.n;
            if (P.page[to] != (int)s_cur) rules_hand(P.page[to]), went(P.page[to], "swipe");
            s_cur = P.page[to];
        } else tap(s_x0, s_y0);
        s_drag = false;
    }
}

static void pair_ends(void) {
    if (s_pair_t && E.ms - s_pair_t > PAIR_MS) s_pair_t = 0;
}
bool scr_rules(const env_t *e) {
    E = *e;
    pair_ends();                         // with the screen off too, when nothing is drawn
    if (E.wifi == W_SETUP || s_msg) return false;
    if (E.held) {                                            // taking it in your hands is as good as a touch
        s_touched = E.ms;
        if (rules_asleep()) rules_wake(), scr_go(S_HOME), went(S_HOME, "woken by hand");
    }
    uint32_t song = 2166136261u;
    for (const char *p = M.music_title; *p; p++) song = (song ^ (uint8_t)*p) * 16777619u;
    for (const char *p = M.music_artist; *p; p++) song = (song ^ (uint8_t)*p) * 16777619u;
    focus_t f = focus_get(E.ms);
    bool on = M.fb_match.valid && !strcmp(M.fb_match.state, "in");
    // A match counts as just started by the clock, or by its own minutes when it began late.
    bool early = on && E.utc && (E.utc - M.fb_match.start < 20 * 60 || (M.fb_match.clock[0] >= '0' && M.fb_match.clock[0] <= '9' && atoi(M.fb_match.clock) < 15));
    rules_in_t in = {.ms = E.ms, .hour = E.utc ? local(E.utc).h : -1, .minute = local(E.utc).mi, .playing = playing() && has_song(), .song = song, .match_on = on,
                     .kickoff = early ? M.fb_match.start : 0, .event = s_soon > E.utc ? s_soon : 0,
                     .timer = f.phase != FOCUS_IDLE && !f.paused, .claude = E.claude.came, .claude_busy = claude_busy(&E.claude), .claude_here = E.claude.here, .claude_asked = E.claude.asked, .touched = s_touched, .finger = s_down || s_menu || s_pair_t};
    rules_out_t o = rules_step(&in, s_cur);
    if (o.go >= 0) s_night > .5f ? scr_go(o.go) : show(o.go);
    if (o.go >= 0 || (o.why && rules_asleep())) went(o.go, o.why);
    return o.wake;
}

void scr_frame(const env_t *e, float dt) {
    E = *e;
    s_time += dt;
    claude_step(dt);
    bool sleep = rules_asleep() && E.wifi != W_SETUP;
    s_night = clampf(s_night + (sleep ? dt / 2.4f : -dt / .8f), 0, 1);
    if (sleep && s_night > .5f && s_cur != S_HOME) scr_go(S_HOME);
    loc_t l = local(E.utc);
    cat_night(E.utc && prefs_night(l.h, l.mi));
    bool here = s_cur == S_HOME && !rules_asleep();
    cat_tilt(here && P.tilt ? E.slope : 0, here && P.tilt && E.shook);
    if (here && P.knock && E.knock) cat_wake();
    if (sleep && P.knock && E.knock) s_stir = 3.6f;                     // at night it only lifts its head for a moment
    s_stir = sleep ? fmaxf(0, s_stir - dt) : 0;
    s_up += ((s_stir > 0) - s_up) * (1 - expf(-dt * (s_stir > 0 ? 8 : 2.2f)));
    cat_step(dt);
    s_hit_t += dt;
    if (have_cover()) s_cover.in = fminf(1, s_cover.in + dt * 3);
    for (int i = 0; i < 14; i++) {
        float want = E.mic ? E.band[i] : playing() ? .25f + .2f * sinf(s_time * (2 + i * .31f) + i) : .02f;
        s_band[i] += (want - s_band[i]) * (1 - expf(-dt * (want > s_band[i] ? 26 : 9)));
        s_peak[i] = fmaxf(s_band[i], s_peak[i] - dt * .55f);
    }
    if (!s_drag) {
        s_pos += (at() - s_pos) * (1 - expf(-dt * 13));
        if (fabsf(s_pos - at()) < .002f) s_pos = at();
    }
    g_fade(1), g_origin(0, 0), g_clip(0, 0, PW, PH);
    s_from = s_off = 0, s_to = PW;
    if (s_msg) {
        backdrop(0x2f7fd6, 320);
        g_text(F_BOLD, 34, 320, 84, A_MID, WHITE, 1, s_msg_t, 600);
        g_text(F_MED, 17, 320, 116, A_MID, SOFT, 1, s_msg_b, 600);
        return;
    }
    if (E.wifi == W_SETUP) {
        setup();
        return;
    }
    float in = banner_in(dt);
    static bool still;           // s_snap[0] holds the dimmed picture behind a pop-up
    if (in >= 1 && still) {
        s_from = s_off = 0, s_to = PW;
        blit(s_snap[0]);
    } else if (s_pair_t && s_pair_in >= 1) still = false;                // the way into the control centre covers it all
    else {
        still = false;
        if (s_night > .5f) night();
        else {
            strip();
            for (int i = 0; P.dots && P.n > 1 && i < P.n; i++) {
                float n = 1 - clampf(fabsf(s_pos - i), 0, 1);
                g_rrect(320 - P.n * 6 + i * 12 - 5 * n + 3, 163, 5 + 10 * n, 4, 2, WHITE, .3f + .6f * n);
            }
            claude_line();
        }
        if (s_night > 0 && s_night < 1) g_rect(0, 0, GW, GH, 0, 1 - fabsf(2 * s_night - 1));
        if (in > 0) g_rect(0, 0, GW, GH, 0x05070d, .55f * in);
        if (in >= 1 && !scr_busy() && snap(0)) {
            memcpy(s_snap[0], g_px, PW * PH * 4);
            s_snap_of[0] = -1, still = true;
        }
    }
    if (in > 0) banner(in);
    if (s_menu && E.ms - s_menu_t > 15000) s_menu = false;
    s_menu_in = clampf(s_menu_in + (s_menu ? dt : -dt) * 6, 0, 1);
    if (s_menu_in > 0) menu();
    pair_ends();
    s_pair_in = clampf(s_pair_in + (s_pair_t ? dt : -dt) * 5, 0, 1);
    if (s_pair_in > 0) pairing(1 - (1 - s_pair_in) * (1 - s_pair_in));
}
