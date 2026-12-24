#include "gfx.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"

static void *big(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#define STBTT_malloc(x, u) ((void)(u), big(x))
#define STBTT_free(x, u) ((void)(u), free(x))
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "stb_truetype.h"
#pragma GCC diagnostic pop

uint32_t *g_px;
static float ox, oy, s_fade = 1;
static int cx0, cy0, cx1 = PW, cy1 = PH;

void g_origin(float x, float y) { ox = x, oy = y; }
void g_fade(float a) { s_fade = a < 0 ? 0 : a > 1 ? 1 : a; }
void g_clip(int x0, int y0, int x1, int y1) {
    cx0 = x0 < 0 ? 0 : x0, cy0 = y0 < 0 ? 0 : y0;
    cx1 = x1 > PW ? PW : x1, cy1 = y1 > PH ? PH : y1;
}

static inline void blend(uint32_t *d, uint32_t c, unsigned a) {  // a 0..256
    if (a >= 256) {
        *d = c;
        return;
    }
    uint32_t b = *d, rb = b & 0xff00ff, g = b & 0x00ff00;
    rb += (((c & 0xff00ff) - rb) * a) >> 8;
    g += (((c & 0x00ff00) - g) * a) >> 8;
    *d = (rb & 0xff00ff) | (g & 0x00ff00);
}
static void span(uint32_t *p, int n, uint32_t c, unsigned a) {  // n pixels of the same colour and strength
    if (a >= 256) {
        while (n-- > 0) *p++ = c;
        return;
    }
    uint32_t crb = (c & 0xff00ff) * a, cg = (c & 0x00ff00) * a, na = 256 - a;
    for (; n-- > 0; p++) {
        uint32_t b = *p;
        *p = (((b & 0xff00ff) * na + crb) >> 8 & 0xff00ff) | (((b & 0x00ff00) * na + cg) >> 8 & 0x00ff00);
    }
}
static inline unsigned alpha(float a) { return (unsigned)(a <= 0 ? 0 : a >= 1 ? 256 : a * 256); }

uint32_t g_mix(uint32_t a, uint32_t b, float t) {
    blend(&a, b, alpha(t));
    return a;
}

typedef struct { int x0, y0, x1, y1; } box_t;
static bool bounds(float x0, float y0, float x1, float y1, box_t *b) {
    b->x0 = (int)floorf(x0), b->y0 = (int)floorf(y0), b->x1 = (int)ceilf(x1) + 1, b->y1 = (int)ceilf(y1) + 1;
    if (b->x0 < cx0) b->x0 = cx0;
    if (b->y0 < cy0) b->y0 = cy0;
    if (b->x1 > cx1) b->x1 = cx1;
    if (b->y1 > cy1) b->y1 = cy1;
    return b->x0 < b->x1 && b->y0 < b->y1;
}

void g_image(const uint32_t *px, int n, float x, float y, float a) {
    int X = (int)roundf((x + ox) * GS), Y = (int)roundf((y + oy) * GS);
    unsigned k = alpha(a * s_fade);
    if (!k) return;
    for (int j = Y < cy0 ? cy0 - Y : 0; j < n && Y + j < cy1; j++) {
        int i = X < cx0 ? cx0 - X : 0, end = X + n > cx1 ? cx1 - X : n;
        const uint32_t *s = px + j * n;
        uint32_t *d = g_px + (Y + j) * PW + X;
        for (; i < end; i++) {
            uint32_t c = s[i], ca = c >> 24;
            if (!ca) continue;
            if (ca == 255 && k == 256) {
                d[i] = c & 0xffffff;
                continue;
            }
            unsigned na = 256 - ((ca + (ca >> 7)) * k >> 8);
            uint32_t b = d[i];
            d[i] = ((((c & 0xff00ff) * k >> 8) & 0xff00ff) + ((b & 0xff00ff) * na >> 8 & 0xff00ff)) |
                   ((((c & 0x00ff00) * k >> 8) & 0x00ff00) + ((b & 0x00ff00) * na >> 8 & 0x00ff00));
        }
    }
}

void g_vgrad(int y0, int y1, uint32_t top, uint32_t bottom) {
    y0 *= GS, y1 *= GS;
    for (int y = y0 < cy0 ? cy0 : y0; y < y1 && y < cy1; y++) {
        uint32_t c = g_mix(top, bottom, (y - y0) / (float)(y1 - y0));
        uint32_t *p = g_px + y * PW;
        for (int x = cx0; x < cx1; x++) p[x] = c;
    }
}

void g_rect(float x, float y, float w, float h, uint32_t c, float a) {
    x = (x + ox) * GS, y = (y + oy) * GS, w *= GS, h *= GS;
    unsigned al = alpha(a * s_fade);
    int x0 = (int)lroundf(x), y0 = (int)lroundf(y), x1 = (int)lroundf(x + w), y1 = (int)lroundf(y + h);
    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 > cx1) x1 = cx1;
    if (y1 > cy1) y1 = cy1;
    for (int j = y0; j < y1; j++)
        span(g_px + j * PW + x0, x1 - x0, c, al);
}

void g_land(float (*top)(float x, int k), int k, uint32_t c) {
    for (int x = cx0; x < cx1; x++) {
        float y = top((x + (GS - 1) * .5f) / GS, k) * GS;
        int yi = (int)y;
        if (yi >= cy0 && yi < cy1) blend(g_px + yi * PW + x, c, alpha(1 - (y - yi)));
        for (int j = yi + 1 < cy0 ? cy0 : yi + 1; j < cy1; j++) g_px[j * PW + x] = c;
    }
}

void g_rrect(float x, float y, float w, float h, float r, uint32_t c, float a) {
    x = (x + ox) * GS, y = (y + oy) * GS, w *= GS, h *= GS, r *= GS;
    box_t b;
    if (w <= 0 || h <= 0 || !bounds(x - 1, y - 1, x + w, y + h, &b)) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    a *= s_fade;
    unsigned full = alpha(a);
    for (int j = b.y0; j < b.y1; j++) {
        float py = j + .5f, dy = py < y + r ? y + r - py : py > y + h - r ? py - (y + h - r) : 0;
        uint32_t *p = g_px + j * PW;
        int s0 = b.x1, s1 = b.x1;  // the solid middle of this row
        if (dy <= r - .5f) {
            float in = dy > 0 ? r - sqrtf(r * r - dy * dy) : 0;
            s0 = (int)ceilf(x + in + 1), s1 = (int)floorf(x + w - in - 1);
            if (s0 < b.x0) s0 = b.x0;
            if (s1 > b.x1) s1 = b.x1;
            if (s1 > s0) span(p + s0, s1 - s0, c, full);
            else s0 = s1 = b.x1;
        }
        for (int i = b.x0; i < b.x1; i++) {
            if (i == s0 && s1 > s0) {
                i = s1 - 1;
                continue;
            }
            float px = i + .5f, dx = px < x + r ? x + r - px : px > x + w - r ? px - (x + w - r) : 0;
            float d;
            if (dx > 0 && dy > 0) {
                float q = dx * dx + dy * dy;
                if (q < (r - .5f) * (r - .5f) && r > .5f) {
                    blend(p + i, c, full);
                    continue;
                }
                d = sqrtf(q) - r;
            } else d = (dx > dy ? dx : dy) - r;
            if (d <= -.5f) blend(p + i, c, full);
            else if (d < .5f) blend(p + i, c, alpha(a * (.5f - d)));
        }
    }
}

void g_circle(float x, float y, float r, uint32_t c, float a) { g_limb(x, y, r, x, y, r, c, a); }

void g_glow(float x, float y, float r, uint32_t c, float a) {
    x = (x + ox) * GS, y = (y + oy) * GS, r *= GS;
    box_t b;
    if (!bounds(x - r, y - r, x + r, y + r, &b)) return;
    float k = 1 / (r * r);
    a *= s_fade;
    if (a * 256 <= 1) return;
    float seen = (1 - sqrtf(1 / (256 * a))) * r * r;  // further out it's too faint to change a pixel
    for (int j = b.y0; j < b.y1; j++) {
        float dy = j + .5f - y, w = seen - dy * dy;
        if (w <= 0) continue;
        w = sqrtf(w);
        int i0 = (int)(x - w), i1 = (int)(x + w) + 1;
        if (i0 < b.x0) i0 = b.x0;
        if (i1 > b.x1) i1 = b.x1;
        float row = 1 - dy * dy * k, dx = i0 + .5f - x;
        for (uint32_t *p = g_px + j * PW + i0, *end = g_px + j * PW + i1; p < end; p++, dx += 1) {
            float t = row - dx * dx * k;
            if (t > 0) blend(p, c, alpha(a * t * t));
        }
    }
}

void g_ellipse(float x, float y, float rx, float ry, float rot, uint32_t c, float a) {
    x = (x + ox) * GS, y = (y + oy) * GS, rx *= GS, ry *= GS;
    float m = rx > ry ? rx : ry, cs = cosf(rot), sn = sinf(rot), soft = .5f / (rx < ry ? rx : ry);
    box_t b;
    if (rx <= 0 || ry <= 0 || !bounds(x - m - 1, y - m - 1, x + m, y + m, &b)) return;
    a *= s_fade;
    float lo = (1 - soft) * (1 - soft), hi = (1 + soft) * (1 + soft);
    unsigned full = alpha(a);
    for (int j = b.y0; j < b.y1; j++)
        for (int i = b.x0; i < b.x1; i++) {
            float dx = i + .5f - x, dy = j + .5f - y;
            float u = (dx * cs + dy * sn) / rx, v = (dy * cs - dx * sn) / ry, q = u * u + v * v;
            if (q <= lo) blend(g_px + j * PW + i, c, full);
            else if (q < hi) blend(g_px + j * PW + i, c, alpha(a * (1 + soft - sqrtf(q)) / (2 * soft)));
        }
}

void g_limb(float x0, float y0, float r0, float x1, float y1, float r1, uint32_t c, float a) {
    x0 = (x0 + ox) * GS, x1 = (x1 + ox) * GS, y0 = (y0 + oy) * GS, y1 = (y1 + oy) * GS, r0 *= GS, r1 *= GS;
    float m = r0 > r1 ? r0 : r1;
    box_t b;
    if (!bounds(fminf(x0, x1) - m - 1, fminf(y0, y1) - m - 1, fmaxf(x0, x1) + m, fmaxf(y0, y1) + m, &b)) return;
    a *= s_fade;
    unsigned full = alpha(a);
    float dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy, inv = l2 > 1e-4f ? 1 / l2 : 0;
    for (int j = b.y0; j < b.y1; j++) {
        int i0 = b.x0, i1 = b.x1;
        if (fabsf(dy) > 1) {  // only the stretch of this row the limb can reach
            float ta = (j - .5f - m - y0) / dy, tb = (j + 1.5f + m - y0) / dy;
            ta = ta < 0 ? 0 : ta > 1 ? 1 : ta, tb = tb < 0 ? 0 : tb > 1 ? 1 : tb;
            float xa = x0 + dx * ta, xb = x0 + dx * tb;
            int lo = (int)floorf(fminf(xa, xb) - m - 1), hi = (int)ceilf(fmaxf(xa, xb) + m + 1);
            if (lo > i0) i0 = lo;
            if (hi < i1) i1 = hi;
        }
        for (int i = i0; i < i1; i++) {
            float px = i + .5f - x0, py = j + .5f - y0, t = (px * dx + py * dy) * inv;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float qx = px - t * dx, qy = py - t * dy, q = qx * qx + qy * qy, r = r0 + (r1 - r0) * t;
            if (r > .5f && q <= (r - .5f) * (r - .5f)) blend(g_px + j * PW + i, c, full);
            else if (q < (r + .5f) * (r + .5f)) blend(g_px + j * PW + i, c, alpha(a * (r + .5f - sqrtf(q))));
        }
    }
}

static float disc(float px, float py, float x, float y, float r) {  // how much of the pixel is inside
    float dx = px - x, dy = py - y, q = dx * dx + dy * dy;
    if (q >= (r + .5f) * (r + .5f)) return 0;
    if (r > .5f && q <= (r - .5f) * (r - .5f)) return 1;
    return r + .5f - sqrtf(q);
}

void g_crescent(float x, float y, float r, uint32_t c, float a) {
    x = (x + ox) * GS, y = (y + oy) * GS, r *= GS, a *= s_fade;
    box_t b;
    if (!bounds(x - r - 1, y - r - 1, x + r, y + r, &b)) return;
    for (int j = b.y0; j < b.y1; j++)
        for (int i = b.x0; i < b.x1; i++) {
            float k = disc(i + .5f, j + .5f, x, y, r) - disc(i + .5f, j + .5f, x + r * .5f, y - r * .3f, r * .84f);
            if (k > 0) blend(g_px + j * PW + i, c, alpha(a * k));
        }
}

void g_cloud(float x, float y, float s, uint32_t c, float a) {
    x = (x + ox) * GS, y = (y + oy) * GS, s *= GS, a *= s_fade;
    box_t b;
    if (!bounds(x - 20 * s, y - 16 * s, x + 21 * s, y + 11 * s, &b)) return;
    for (int j = b.y0; j < b.y1; j++)
        for (int i = b.x0; i < b.x1; i++) {
            float px = i + .5f, py = j + .5f, k = disc(px, py, x - s, y - 4 * s, 11 * s);
            if (k < 1) k = fmaxf(k, disc(px, py, x - 11 * s, y + 2 * s, 7.6f * s));
            if (k < 1) k = fmaxf(k, disc(px, py, x + 11 * s, y + s, 8.6f * s));
            if (k < 1 && px > x - 11 * s && px < x + 11 * s && py > y) k = fmaxf(k, fminf(1, y + 9.6f * s - py + .5f));
            if (k > 0) blend(g_px + j * PW + i, c, alpha(a * k));
        }
}

void g_tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c, float a) {
    x0 = (x0 + ox) * GS, x1 = (x1 + ox) * GS, x2 = (x2 + ox) * GS, y0 = (y0 + oy) * GS, y1 = (y1 + oy) * GS, y2 = (y2 + oy) * GS;
    if ((x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0) < 0) {
        float t = x1;
        x1 = x2, x2 = t, t = y1, y1 = y2, y2 = t;
    }
    box_t b;
    if (!bounds(fminf(x0, fminf(x1, x2)) - 1, fminf(y0, fminf(y1, y2)) - 1, fmaxf(x0, fmaxf(x1, x2)), fmaxf(y0, fmaxf(y1, y2)), &b)) return;
    a *= s_fade;
    float X[3] = {x0, x1, x2}, Y[3] = {y0, y1, y2}, nx[3], ny[3], k[3];
    for (int e = 0; e < 3; e++) {
        int f = (e + 1) % 3;
        float ex = X[f] - X[e], ey = Y[f] - Y[e], l = sqrtf(ex * ex + ey * ey);
        if (l < 1e-3f) return;
        nx[e] = -ey / l, ny[e] = ex / l, k[e] = -(nx[e] * X[e] + ny[e] * Y[e]) + .5f;
    }
    for (int j = b.y0; j < b.y1; j++)
        for (int i = b.x0; i < b.x1; i++) {
            float cov = 1;
            for (int e = 0; e < 3; e++) {
                float d = nx[e] * (i + .5f) + ny[e] * (j + .5f) + k[e];
                if (d < cov) cov = d;
            }
            if (cov > 0) blend(g_px + j * PW + i, c, alpha(a * cov));
        }
}

void g_arc(float x, float y, float r, float width, float from, float to, uint32_t c, float a) {
    if (to <= from) return;
    x = (x + ox) * GS, y = (y + oy) * GS, r *= GS, width *= GS;
    float hw = width / 2, tau = 2 * (float)M_PI;
    box_t b;
    if (!bounds(x - r - hw - 1, y - r - hw - 1, x + r + hw, y + r + hw, &b)) return;
    a *= s_fade;
    bool whole = to - from >= 1;
    float ax = x + r * sinf(from * tau), ay = y - r * cosf(from * tau), bx = x + r * sinf(to * tau), by = y - r * cosf(to * tau);
    float in2 = (r - hw - 1) * (r - hw - 1), out2 = (r + hw + 1) * (r + hw + 1);
    for (int j = b.y0; j < b.y1; j++)
        for (int i = b.x0; i < b.x1; i++) {
            float dx = i + .5f - x, dy = j + .5f - y, q = dx * dx + dy * dy;
            if (q < in2 || q > out2) continue;
            float d;
            bool on = whole;
            if (!whole) {
                float t = atan2f(dx, -dy) / tau - from;
                t -= floorf(t);
                on = t <= to - from;
            }
            if (on) d = fabsf(sqrtf(q) - r) - hw;
            else {
                float ux = i + .5f - ax, uy = j + .5f - ay, vx = i + .5f - bx, vy = j + .5f - by;
                d = sqrtf(fminf(ux * ux + uy * uy, vx * vx + vy * vy)) - hw;
            }
            if (d < .5f) blend(g_px + j * PW + i, c, alpha(a * (d <= -.5f ? 1 : .5f - d)));
        }
}

// -- text ------------------------------------------------------------------------
static stbtt_fontinfo s_font[2];
typedef struct glyph { struct glyph *next; uint32_t key; int16_t w, h, x, y; float adv; uint8_t *bits; } glyph_t;
static glyph_t *s_glyphs[256];

bool g_init(const uint8_t *medium_ttf, const uint8_t *bold_ttf) {
    g_px = big(PW * PH * 4);
    if (!g_px) return false;
    memset(g_px, 0, PW * PH * 4);
    return stbtt_InitFont(&s_font[0], medium_ttf, 0) && stbtt_InitFont(&s_font[1], bold_ttf, 0);
}

bool g_has(font_t f, uint32_t cp) { return stbtt_FindGlyphIndex(&s_font[f], (int)cp) != 0; }

static glyph_t *glyph(font_t f, float size, uint32_t cp) {
    uint32_t key = cp | (uint32_t)lroundf(size * 2) << 21 | (uint32_t)f << 31;
    glyph_t **slot = &s_glyphs[(key * 2654435761u) >> 24];
    for (glyph_t *g = *slot; g; g = g->next)
        if (g->key == key) return g;
    glyph_t *g = big(sizeof(*g));
    if (!g) return NULL;
    float k = stbtt_ScaleForMappingEmToPixels(&s_font[f], size * GS);
    int idx = stbtt_FindGlyphIndex(&s_font[f], cp), adv, lsb, w = 0, h = 0, x = 0, y = 0;
    stbtt_GetGlyphHMetrics(&s_font[f], idx, &adv, &lsb);
    uint8_t *bits = stbtt_GetGlyphBitmap(&s_font[f], k, k, idx, &w, &h, &x, &y);
    *g = (glyph_t){.next = *slot, .key = key, .w = w, .h = h, .x = x, .y = y, .adv = adv * k, .bits = bits};
    return *slot = g;
}

static uint32_t next_cp(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = *p++;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (more) c &= 0x3F >> more;
    while (more-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 0x3F);
    *s = (const char *)p;
    return c;
}

static float width_to(font_t f, float size, const char *s, const char *end) {
    float w = 0;
    while (*s && (!end || s < end)) {
        glyph_t *g = glyph(f, size, next_cp(&s));
        if (g) w += g->adv;
    }
    return w / GS;
}
float g_text_w(font_t f, float size, const char *s) { return width_to(f, size, s, NULL); }

float g_text(font_t f, float size, float x, float y, align_t al, uint32_t c, float a, const char *s, float max_w) {
    float w = g_text_w(f, size, s);
    char cut[160];
    if (max_w > 0 && w > max_w) {
        float room = max_w - g_text_w(f, size, "..."), used = 0;
        const char *p = s, *keep = s;
        while (*p) {
            glyph_t *g = glyph(f, size, next_cp(&p));
            used += g ? g->adv / GS : 0;
            if (used > room) break;
            keep = p;
        }
        while (keep > s && keep[-1] == ' ') keep--;
        snprintf(cut, sizeof(cut), "%.*s...", (int)(keep - s > 150 ? 150 : keep - s), s);
        s = cut, w = g_text_w(f, size, s);
    }
    x = (x + ox - (al == A_MID ? w / 2 : al == A_RIGHT ? w : 0)) * GS, y = (y + oy) * GS;
    a *= s_fade;
    int yy = (int)lroundf(y);
    unsigned strong = (unsigned)(a * 258);  // 255 x this / 256 reaches 256: fully covered
    while (*s) {
        glyph_t *g = glyph(f, size, next_cp(&s));
        if (!g) continue;
        int gx = (int)lroundf(x) + g->x, gy = yy + g->y;
        for (int j = gy < cy0 ? cy0 - gy : 0; g->bits && j < g->h && gy + j < cy1; j++) {
            const uint8_t *b = g->bits + j * g->w;
            uint32_t *p = g_px + (gy + j) * PW + gx;
            for (int i = gx < cx0 ? cx0 - gx : 0; i < g->w && gx + i < cx1; i++)
                if (b[i]) blend(p + i, c, b[i] * strong >> 8);
        }
        x += g->adv;
    }
    return w;
}

float g_textf(font_t f, float size, float x, float y, align_t al, uint32_t c, float a, const char *fmt, ...) {
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    return g_text(f, size, x, y, al, c, a, b, 0);
}
