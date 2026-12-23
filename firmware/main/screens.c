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
static void when(int64_t utc, bool time, char *o, size_t n) {
    loc_t l = local(utc), now = local(E.utc);
    int d = (int)(l.day - now.day);
    char day[24];
    if (d == 0) strcpy(day, "Today");
    else if (d == 1) strcpy(day, "Tomorrow");
    else if (d > 1 && d < 7) snprintf(day, sizeof(day), "%s", WD[l.wd]);
    else snprintf(day, sizeof(day), "%.3s %d %.3s", WD[l.wd], l.d, MO[l.mo - 1]);
    if (time) snprintf(o, n, "%s %02d:%02d", day, l.h, l.mi);
    else snprintf(o, n, "%s", day);
}
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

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

static int s_from, s_to = GW, s_off;  // the part of the picture this screen shows while sliding
static void blit(const uint32_t *from) {
    int x0 = s_from < s_off ? s_off : s_from, x1 = s_to > GW + s_off ? GW + s_off : s_to;
    for (int y = 0; x1 > x0 && y < GH; y++) memcpy(g_px + y * GW + x0, from + y * GW + x0 - s_off, (x1 - x0) * 4);
}

static void paint_sky(void) {
    loc_t l = local(E.utc);
    float now = E.utc ? l.h * 60 + l.mi : 720, up = sun_minutes(M.sunrise, 420), dn = sun_minutes(M.sunset, 1140);
    int grey = !strcmp(M.weather_icon, "clear") ? 0 : !strcmp(M.weather_icon, "partly") ? 1 : !strcmp(M.weather_icon, "cloud") || !strcmp(M.weather_icon, "drizzle") ? 2 : M.weather_icon[0] ? 3 : 0;
    int key = (int)now * 4 + grey + (int)up * 7;
    if (key == s_sky_key && s_sky) return;
    s_sky_key = key;
    if (!s_sky) s_sky = heap_caps_malloc(GW * GH * 4, MALLOC_CAP_SPIRAM);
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
    g_origin(0, 0), g_clip(0, 0, GW, GH), g_fade(1);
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
    static const uint32_t HD[3] = {0x5f9d8f, 0x417f6c, 0x2f6a55}, HN[3] = {0x1c2a52, 0x162244, 0x101a36};
    for (int k = 0; k < 3; k++) {
        uint32_t c = g_mix(g_mix(HN[k], HD[k], day), 0x8a5a6a, gold * (.35f - k * .08f));
        c = g_mix(c, g_mix(0x141a2a, 0x5a6c78, day), gk * .55f);
        for (int x = 0; x < GW; x++) {
            float y = hill(x, k);
            int yi = (int)y;
            g_rect(x, yi, 1, 1, c, 1 - (y - yi));
            g_rect(x, yi + 1, 1, GH - yi - 1, c, 1);
        }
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

    char b[64], s[64];
    bool trouble = !M.weather_ok && E.wifi == W_LOST;
    if (E.utc) {
        loc_t l = local(E.utc);
        snprintf(b, sizeof(b), "%02d:%02d", l.h, l.mi);
        g_text(F_BOLD, 80, 20, 76, A_LEFT, 0x000000, .16f, b, 0);
        float w = g_text(F_BOLD, 80, 19, 74, A_LEFT, WHITE, 1, b, 0);
        if (!trouble) g_text(F_BOLD, 21, 34 + w, 40, A_LEFT, WHITE, 1, WD[l.wd], 0);
        if (!trouble) g_textf(F_MED, 17, 34 + w, 63, A_LEFT, WHITE, .86f, "%d %s", l.d, MO[l.mo - 1]);
    } else {
        g_text(F_BOLD, 34, 22, 56, A_LEFT, WHITE, 1, E.wifi == W_JOINING ? "Joining Wi-Fi..." : trouble ? "" : "Hello!", 0);
    }
    if (M.weather_ok) {
        float w = g_textf(F_BOLD, 50, 620, 58, A_RIGHT, WHITE, 1, "%d\xC2\xB0", M.temp);
        wx_icon(ic, s_dayf > .5f, 620 - w - 32, 40, 1.15f, t);
        g_textf(F_MED, 15, 620, 82, A_RIGHT, WHITE, .9f, "%s   %d\xC2\xB0 / %d\xC2\xB0", M.weather_label, M.high, M.low);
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
    battery(596, 92);
    if (E.wifi == W_LOST && M.weather_ok) g_textf(F_MED, 12, 620, 104, A_RIGHT, WHITE, .75f, "No Wi-Fi");
    cat_draw(158, .82f, s_light);
    // grass in front of its feet
    uint32_t gc = g_mix(0x0c1530, 0x24563f, s_dayf);
    for (int i = 0; i < 46; i++) {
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
        if (!keep[k].px) keep[k].px = heap_caps_malloc(GW * GH * 4, MALLOC_CAP_SPIRAM);
        if (!keep[k].px) return;
        keep[k].tint = tint, keep[k].gx = gx;
        uint32_t seed = 1, base = 0x0a0d16;
        for (int y = 0; y < GH; y++)
            for (int x = 0; x < GW; x++) {
                float dx = x - gx, dy = y - 60, t = 1 - (dx * dx + dy * dy) / (330 * 330);
                t = t > 0 ? t * t * .22f : 0;
                uint32_t v = 0;
                seed = seed * 1664525u + 1013904223u;
                float n = (seed >> 16) / 65536.0f;
                for (int s = 0; s < 24; s += 8) {
                    int b = base >> s & 255, c = tint >> s & 255;
                    v |= (uint32_t)(b + (c - b) * t + n) << s;
                }
                keep[k].px[y * GW + x] = v;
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
    wx_icon(M.weather_icon, M.is_day, 72, 62, 2.2f, s_time);
    float w = g_textf(F_BOLD, 72, 134, 88, A_LEFT, WHITE, 1, "%d\xC2\xB0", M.temp);
    (void)w;
    g_text(F_BOLD, 18, 26, 128, A_LEFT, TEXT, 1, M.weather_label, 240);
    g_textf(F_MED, 14, 26, 150, A_LEFT, SOFT, 1, "Feels %d\xC2\xB0   Wind %d km/h", M.feels, M.wind);
    for (int i = 0; i < M.n_wx_days; i++) {
        float x = 272 + i * 119, m = x + 55;
        card(x, 14, 110, 118);
        g_text(F_BOLD, 15, m, 36, A_MID, TEXT, 1, M.wx_days[i].day, 0);
        wx_icon(M.wx_days[i].icon, true, m, 63, 1.0f, s_time + i);
        if (M.wx_days[i].high != WX_NONE) {
            float a = g_text_w(F_BOLD, 18, "00\xC2\xB0");
            g_textf(F_BOLD, 18, m - 4 - a / 2, 106, A_MID, WHITE, 1, "%d\xC2\xB0", M.wx_days[i].high);
            g_textf(F_MED, 18, m + 6 + a / 2, 106, A_MID, DIM, 1, "%d\xC2\xB0", M.wx_days[i].low);
        }
        int r = M.wx_days[i].rain;
        if (r != WX_NONE) {
            g_rrect(x + 14, 117, 82, 4, 2, WHITE, .1f);
            if (r > 2) g_rrect(x + 14, 117, 82 * r / 100.0f, 4, 2, BLUE, 1);
        }
    }
    g_textf(F_MED, 13, 276, 151, A_LEFT, SOFT, 1, "Sunrise %s   Sunset %s", M.sunrise, M.sunset);
    g_textf(F_MED, 13, 616, 151, A_RIGHT, M.rain3h >= 40 ? BLUE : SOFT, 1, "Rain next 3 h  %d%%", M.rain3h);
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
    static const uint32_t P[] = {0x3D7DD8, 0xC94F4F, 0x2F9E74, 0x8E63CE, 0xD08A2E, 0x3A9DB0};
    unsigned h = 0;
    for (const char *p = abbr; *p; p++) h = h * 31 + (uint8_t)*p;
    return P[h % 6];
}
static bool pale(uint32_t c) { return ((c >> 16) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10 > 165; }
typedef struct { char id[12]; bool dark; uint32_t *large, *small; } crest_t;
static crest_t s_crests[CRESTS];
static const crest_t *crest(const char *id) {
    for (int i = 0; i < CRESTS && id[0]; i++)
        if (s_crests[i].small && !strcmp(s_crests[i].id, id)) return &s_crests[i];
    return NULL;
}
void scr_crest(int slot, const char *id, const uint32_t *large, const uint32_t *small) {
    crest_t *c = &s_crests[slot];
    if (!c->large) c->large = heap_caps_malloc((CREST * CREST + CREST_S * CREST_S) * 4, MALLOC_CAP_SPIRAM);
    if (!c->large) return;
    c->small = c->large + CREST * CREST;
    memcpy(c->large, large, CREST * CREST * 4), memcpy(c->small, small, CREST_S * CREST_S * 4);
    snprintf(c->id, sizeof(c->id), "%s", id);
    unsigned light = 0, solid = 1;  // a black crest needs light behind it
    for (int i = 0; i < CREST_S * CREST_S; i++) light += (small[i] >> 16 & 255) * 3 + (small[i] >> 8 & 255) * 6 + (small[i] & 255), solid += small[i] >> 24;
    c->dark = light / 10 * 255 / solid < 50;
}
static void badge(float x, float y, float r, const char *id, const char *abbr, uint32_t rgb) {
    uint32_t c = club(abbr, rgb);
    const crest_t *k = crest(id);
    if (k) {
        g_glow(x, y, r * 1.9f, WHITE, k->dark ? .75f : .16f);
        g_image(k->large, CREST, x - CREST / 2, y - CREST / 2, 1);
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
        snprintf(s, sizeof(s), "%02d:%02d", l.h, l.mi);
        g_text(F_BOLD, 42, 190, 82, A_MID, WHITE, 1, s, 0);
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
        if (k) g_image(k->small, CREST_S, 422, y - 14, 1);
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
    g_text(F_BOLD, 22, 180, 42, A_LEFT, TEXT, 1, M.cal_failed ? "Can't read your calendar" : M.cal_configured ? "Nothing in the next few days" : "Public holidays", 0);
    for (int i = 0; i < M.n_holidays; i++) {
        when(M.holidays[i].start, false, s, sizeof(s));
        g_circle(187, 67 + i * 26, 4, i ? BLUE : VIOLET, 1);
        float w = g_text(F_BOLD, 15, 200, 72 + i * 26, A_LEFT, TEXT, 1, M.holidays[i].title, 230);
        g_text(F_MED, 15, 212 + w, 72 + i * 26, A_LEFT, SOFT, 1, s, 0);
    }
    if (!M.n_holidays) g_text(F_MED, 15, 180, 72, A_LEFT, SOFT, 1, E.wifi == W_OK ? "Looking them up" : "Needs Wi-Fi", 0);
    if (!M.cal_configured || M.cal_failed) g_text(F_MED, 12, 180, 155, A_LEFT, M.cal_failed ? AMBER : DIM, 1, M.cal_failed ? "Its link doesn't work. Hold a finger on the screen to change it" : "Hold a finger on the screen to add your own calendar", 340);
    cat_draw_at(570, 154, 1.0f, CAT_SLEEP, s_time, true, 1);
}

// -- Planes --------------------------------------------------------------------------
static void plane(float x, float y, float deg, float s, uint32_t c, float a) {
    float r = deg * PI / 180, fx = sinf(r), fy = -cosf(r), rx = -fy, ry = fx;
#define P(f, q) x + (fx * (f) + rx * (q)) * s, y + (fy * (f) + ry * (q)) * s
    g_limb(P(9, 0), 1.3f * s, P(-8, 0), .9f * s, c, a);
    g_tri(P(3, 0), P(-3.5f, 10), P(-1.5f, 0), c, a);
    g_tri(P(3, 0), P(-3.5f, -10), P(-1.5f, 0), c, a);
    g_tri(P(-5, 0), P(-8.5f, 4), P(-7.5f, 0), c, a);
    g_tri(P(-5, 0), P(-8.5f, -4), P(-7.5f, 0), c, a);
#undef P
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
    snprintf(v[1], 24, "%d km/h", (int)(n->speed * 1.852f));
    snprintf(v[2], 24, "%s %.0f km", n->dir, n->dist * 1.852f);
    for (int i = 0; i < 3; i++) {
        g_text(F_BOLD, 10, 188 + i * 88, 126, A_LEFT, DIM, 1, lab[i], 0);
        g_text(F_BOLD, 15, 188 + i * 88, 145, A_LEFT, TEXT, 1, v[i], 0);
    }
    card(462, 12, 162, 146);
    g_textf(F_BOLD, 12, 476, 31, A_LEFT, SOFT, 1, "%d IN THE AIR", M.pl_count);
    for (int i = 1; i < M.pl_n && i < 5; i++) {
        float y = 54 + (i - 1) * 23;
        g_text(F_BOLD, 13, 476, y, A_LEFT, TEXT, 1, M.pl_list[i].callsign[0] ? M.pl_list[i].callsign : M.pl_list[i].type, 82);
        g_textf(F_MED, 13, 610, y, A_RIGHT, SOFT, 1, "%.0f km", M.pl_list[i].dist * 1.852f);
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
    if (!s_cover.px) s_cover.px = heap_caps_malloc(ART * ART * 4, MALLOC_CAP_SPIRAM);
    if (!s_cover.px) return;
    const float R = 16;
    for (int y = 0; y < ART; y++)
        for (int x = 0; x < ART; x++) {  // round the corners once, here
            float dx = fmaxf(fmaxf(R - x - .5f, x + .5f - (ART - R)), 0), dy = fmaxf(fmaxf(R - y - .5f, y + .5f - (ART - R)), 0);
            unsigned a = (unsigned)(clampf(R + .5f - sqrtf(dx * dx + dy * dy), 0, 1) * 256);
            uint32_t c = px[y * ART + x];
            s_cover.px[y * ART + x] = ((c >> 8 & 0xff00ff) * a & 0xff00ff00) | ((c & 0xff00ff) * a >> 8 & 0xff00ff);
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
static void bars(float x0, float wide, float base, float tall, uint32_t a, uint32_t b, uint32_t c) {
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
        static const float P[][4] = {{0, -36, 0, 36}, {0, -36, 20, -17}, {20, -17, -20, 18}, {0, 36, 20, 17}, {20, 17, -20, -18}};
        for (int i = 0; i < 5; i++) g_limb(86 + P[i][0], 82 + P[i][1], 3.6f, 86 + P[i][2], 82 + P[i][3], 3.6f, WHITE, 1);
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
    if (art) g_image(s_cover.px, ART, 16, 12, s_cover.in);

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
        static const int MIN[3] = {15, 25, 50};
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
    critter_tilt(here ? E.slope : 0, here && E.shook);
    if (here && E.knock) critter_wake();
    loc_t l = local(E.utc);
    critter_step(dt, E.utc && (l.h >= 23 || l.h < 7), playing());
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
static void limits(float y, float a) {
    char t[24] = "left";  // the app counts what's used, so say which one this is
    if (E.claude.five.reset) {
        loc_t l = local(E.claude.five.reset);
        snprintf(t, sizeof(t), "left till %02d:%02d", l.h, l.mi);
    }
    limit_row(y, E.claude.five, t, a);
    if (E.claude.week.reset && E.claude.week.left < 30) snprintf(t, sizeof(t), "left till %.3s", WD[local(E.claude.week.reset).wd]);  // low: until when matters
    else strcpy(t, "left this week");
    limit_row(E.claude.five.left < 0 ? y : y + 21, E.claude.week, t, a);
}
static bool has_limits(void) { return E.claude.five.left >= 0 || E.claude.week.left >= 0; }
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
    critter_draw(gy, 4.4f, s_cl == C_IDLE ? 0 : c);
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
            g_textf(F_BOLD, 30, 620, 42, A_RIGHT, WHITE, .85f, "%02d:%02d", l.h, l.mi);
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
            if (days < 2) snprintf(s, sizeof(s), "%s at %02d:%02d", days < 1 ? "Back" : "Tomorrow", b.h, b.mi);
            else snprintf(s, sizeof(s), "Back %.3s %02d:%02d", WD[b.wd], b.h, b.mi);
        }
        g_text(F_MED, 18, x, 118, A_LEFT, s_cl == C_HELLO ? 0xf1dcc6 : 0xffd6d2, in, s, room);
    }
}
// On every other screen the light is a thin, faint line along the bottom edge.
static void claude_line(void) {
    float away = clampf(fminf(fabsf(s_pos - S_CLAUDE), fabsf(s_pos + S_COUNT - S_CLAUDE)), 0, 1), a;
    if (s_cl == C_IDLE || s_cl == C_HELLO || (s_cl == C_DONE && s_cl_t > 60) || away <= 0) return;
    uint32_t c = claude_light(s_cl, &a);
    g_rect(0, GH - 2, GW, 2, c, .35f * a * away);
}

// -- night -----------------------------------------------------------------------------
static float s_night;             // 0 the normal screens, 1 the night screen; black in between
bool scr_asleep(void) { return rules_asleep(); }
static float mound(float x) { return 137 + (x - 385) * (x - 385) * .00021f; }
static float s_stir, s_up;            // a knock at night: for how long the cat looks up, and how far its head is up
static void night_sky(void) {     // into Home's background, which nobody sees meanwhile
    if (s_sky_key == -2 && s_sky) return;
    if (!s_sky) s_sky = heap_caps_malloc(GW * GH * 4, MALLOC_CAP_SPIRAM);
    if (!s_sky) return;
    s_sky_key = -2;
    uint32_t seed = 7;
    for (int y = 0; y < GH; y++) {
        float t = y / (float)GH;
        uint32_t a = t < .55f ? g_mix(0x04051a, 0x141238, t / .55f) : g_mix(0x141238, 0x35265c, (t - .55f) / .45f), b = a;
        for (int x = 0; x < GW; x++) {  // a pinch of noise, so the sky fades without stripes
            seed = seed * 1664525u + 1013904223u;
            int n = (int)(seed >> 16 & 3) - 1;
            int r = (int)(b >> 16 & 255) + n, g = (int)(b >> 8 & 255) + n, l = (int)(b & 255) + n;
            s_sky[y * GW + x] = (uint32_t)((r < 0 ? 0 : r) << 16 | (g < 0 ? 0 : g) << 8 | (l < 0 ? 0 : l));
        }
    }
    uint32_t *keep = g_px;
    g_px = s_sky;
    g_origin(0, 0), g_clip(0, 0, GW, GH), g_fade(1);
    for (int i = 0; i < 90; i++) g_circle((i * 131 + 17) % 640, (i * 47 + i * i * 3) % 118, i % 7 ? .6f : .95f, 0xdfe4ff, .16f + (i % 5) * .07f);
    g_glow(566, 48, 120, 0x9fa8ff, .24f), g_glow(566, 48, 52, 0xfff0cf, .30f);
    g_crescent(566, 48, 25, 0xf6e9c6, 1);
    static const uint32_t H[3] = {0x1d1a48, 0x15133a, 0x0d0c28};
    for (int k = 0; k < 3; k++)
        for (int x = 0; x < GW; x++) {
            float y = k == 2 ? mound(x) : hill(x + 150 * k, k) + (k ? 6 : 2);
            if (y > GH) continue;
            g_rect(x, (int)y, 1, 1, H[k], 1 - (y - (int)y)), g_rect(x, (int)y + 1, 1, GH, H[k], 1);
        }
    g_px = keep;
}
static void night(void) {
    night_sky();
    if (s_sky) memcpy(g_px, s_sky, GW * GH * 4);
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
        g_textf(F_BOLD, 58, 34, 104, A_LEFT, 0xc9ceff, .5f, "%02d:%02d", l.h, l.mi);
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
static bool can_go_back(void) { return E.ssid[0] && !E.problem[0]; }
static void setup(void) {
    backdrop(0x2f7fd6, 480);
    static uint8_t bits[45 * 45];
    static int size;
    static char made[80];
    char text[80];
    snprintf(text, sizeof(text), "WIFI:T:WPA;S:%s;P:%s;;", E.ap_name, E.ap_pass);
    if (strcmp(made, text)) {
        snprintf(made, sizeof(made), "%s", text);
        if (!app_qr(text, bits, sizeof(bits), &size)) size = 0;
    }
    g_rrect(16, 12, 148, 148, 12, WHITE, 1);
    if (size) {
        int m = 132 / size, o = (148 - m * size) / 2;
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++)
                if (bits[y * size + x]) g_rect(16 + o + x * m, 12 + o + y * m, m, m, 0x000000, 1);
    }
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
enum { TX = 16, TY = 48, TW = 194, TH = 106, TSTEP = 207 };
static void menu(void) {
    float a = s_menu_in;
    g_rect(0, 0, GW, GH, 0x05070d, .95f * a);
    g_fade(a);
    float up = (1 - a) * 14;
    g_text(F_BOLD, 18, 20, 33, A_LEFT, WHITE, 1, "Settings", 0);
    static const char *const T[] = {"Wi-Fi and setup", "Turn it over", "Close"}, *const B[] = {"Town, team and calendar too", "If the picture is upside down", "Back to the screen"};
    static const uint32_t C[] = {0x4d9dff, 0xffb35c, 0x8d97ad};
    for (int i = 0; i < 3; i++) {
        float x = TX + i * TSTEP, cx = x + TW / 2, y = TY + 36 + up;
        g_rrect(x, TY + up, TW, TH, 16, C[i], .17f);
        if (!i) {  // Wi-Fi waves
            g_arc(cx, y + 13, 27, 4.5f, -.125f, .125f, C[i], 1), g_arc(cx, y + 13, 16.5f, 4.5f, -.125f, .125f, C[i], 1);
            g_circle(cx, y + 10, 4.5f, C[i], 1);
        } else if (i == 1) {  // round arrow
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
    if (y < TY || x < TX) i = 2;       // outside the cards closes it too
    if (i != 1) s_menu = false;        // turning over leaves it open, to turn back
    if (i == 0) app_do(DO_SETUP);
    else if (i == 1) app_do(DO_TURN);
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
bool scr_busy(void) { return s_drag || fabsf(s_pos - s_cur) > .001f; }
static uint32_t *s_snap[2];
static int s_snap_of[2] = {-1, -1};
static int s_from_k = 99, s_from_i;  // when the bar changes page itself, the old page stands in this place of the strip
static bool snap(int n) {
    if (!s_snap[n]) s_snap[n] = heap_caps_malloc(GW * GH * 4, MALLOC_CAP_SPIRAM);
    return s_snap[n] != NULL;
}
static void one(int i, float off) {
    if (i == S_HOME) {
        paint_sky();
        if (s_sky) blit(s_sky);
    }
    g_clip(s_from, 0, s_to, GH);
    g_origin(off, 0);
    DRAW[i]();
    g_origin(0, 0), g_clip(0, 0, GW, GH);
}
static void strip(void) {
    int a = (int)floorf(s_pos);
    bool sliding = scr_busy();
    if (!sliding) s_snap_of[0] = s_snap_of[1] = -1, s_from_k = 99;
    for (int k = a; k <= a + 1; k++) {
        float off = roundf((k - s_pos) * GW);
        if (off <= -GW || off >= GW) continue;
        int i = k == s_from_k ? s_from_i : ((k % S_COUNT) + S_COUNT) % S_COUNT, n = k & 1;
        if (sliding && s_snap_of[n] != k && snap(n)) {
            uint32_t *keep = g_px;
            g_px = s_snap[n], s_from = s_off = 0, s_to = GW;
            one(i, 0);
            g_px = keep, s_snap_of[n] = k;
        }
        s_from = off > 0 ? (int)off : 0, s_to = off < 0 ? GW + (int)off : GW, s_off = (int)off;
        if (sliding && s_snap_of[n] == k) blit(s_snap[n]);
        else one(i, off);
    }
    s_from = s_off = 0, s_to = GW;
}

void scr_init(uint32_t seed) {
    cat_init(seed);
    cat_range(46, GW - 46);
    critter_init(seed * 7 + 3);
}
void scr_model(const model_t *m) { M = *m; }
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
void scr_go(screen_t s) { s_cur = s, s_pos = s, s_from_k = 99; }
static int64_t s_touched;         // or a button pressed
void scr_pick(screen_t s) { s_touched = E.ms, rules_wake(), rules_hand(s), scr_go(s), went(s, "picked"); }
static void show(screen_t s) {    // the new page slides in from the right, whichever it is
    if (s == s_cur) return;
    s_from_i = s_cur, s_from_k = (int)s - 1;
    s_snap_of[0] = s_snap_of[1] = -1;
    s_cur = s, s_pos = (int)s - 1 + .001f, s_drag = false;
}
void scr_event(int64_t start) { s_soon = start; }
void scr_step(int d) {
    s_touched = E.ms;
    if (rules_asleep()) {             // like a touch: it only wakes
        rules_wake(), scr_go(S_HOME), went(S_HOME, "woken by button");
        return;
    }
    int to = (int)s_cur + d;
    if (to < 0) to = S_COUNT - 1, s_pos = S_COUNT;
    else if (to >= S_COUNT) to = 0, s_pos = -1;
    s_cur = to, s_from_k = 99;
    rules_hand(to), went(to, "button");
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
            else focus_minutes(x < 521 ? 15 : x < 575 ? 25 : 50);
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
            int to = s_cur + (moved > .16f || s_vx < -7 ? 1 : moved < -.16f || s_vx > 7 ? -1 : 0);
            if (to < 0) to = S_COUNT - 1, s_pos += S_COUNT;       // round the corner
            else if (to >= S_COUNT) to = 0, s_pos -= S_COUNT;
            if (to != (int)s_cur) rules_hand(to), went(to, "swipe");
            s_cur = to;
        } else tap(s_x0, s_y0);
        s_drag = false;
    }
}

bool scr_rules(const env_t *e) {
    E = *e;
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
    rules_in_t in = {.ms = E.ms, .hour = E.utc ? local(E.utc).h : -1, .playing = playing() && has_song(), .song = song, .match_on = on,
                     .kickoff = early ? M.fb_match.start : 0, .event = s_soon > E.utc ? s_soon : 0,
                     .timer = f.phase != FOCUS_IDLE && !f.paused, .claude = E.claude.came, .claude_busy = claude_busy(&E.claude), .claude_here = E.claude.here, .claude_asked = E.claude.asked, .touched = s_touched, .finger = s_down || s_menu};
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
    cat_night(E.utc && (l.h >= 23 || l.h < 7));
    bool here = s_cur == S_HOME && !rules_asleep();
    cat_tilt(here ? E.slope : 0, here && E.shook);
    if (here && E.knock) cat_wake();
    if (sleep && E.knock) s_stir = 3.6f;                     // at night it only lifts its head for a moment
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
        s_pos += (s_cur - s_pos) * (1 - expf(-dt * 13));
        if (fabsf(s_pos - s_cur) < .002f) s_pos = s_cur;
    }
    g_fade(1), g_origin(0, 0), g_clip(0, 0, GW, GH);
    s_from = s_off = 0, s_to = GW;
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
        s_from = s_off = 0, s_to = GW;
        blit(s_snap[0]);
    } else {
        still = false;
        if (s_night > .5f) night();
        else {
            strip();
            for (int i = 0; i < S_COUNT; i++) {
                float n = 1 - clampf(fabsf(s_pos - i), 0, 1);
                g_rrect(320 - S_COUNT * 6 + i * 12 - 5 * n + 3, 163, 5 + 10 * n, 4, 2, WHITE, .3f + .6f * n);
            }
            claude_line();
        }
        if (s_night > 0 && s_night < 1) g_rect(0, 0, GW, GH, 0, 1 - fabsf(2 * s_night - 1));
        if (in > 0) g_rect(0, 0, GW, GH, 0x05070d, .55f * in);
        if (in >= 1 && !scr_busy() && snap(0)) {
            memcpy(s_snap[0], g_px, GW * GH * 4);
            s_snap_of[0] = -1, still = true;
        }
    }
    if (in > 0) banner(in);
    if (s_menu && E.ms - s_menu_t > 15000) s_menu = false;
    s_menu_in = clampf(s_menu_in + (s_menu ? dt : -dt) * 6, 0, 1);
    if (s_menu_in > 0) menu();
}
