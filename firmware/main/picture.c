#include "picture.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "miniz.h"
#include "tjpgd.h"

#define MAX_SIDE 1500

static void *big(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

// -- PNG -----------------------------------------------------------------------
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static bool unpack(const uint8_t *in, size_t n, uint8_t *out, size_t want) {
    tinfl_decompressor *t = big(sizeof(*t));
    if (!t) return false;
    tinfl_init(t);
    size_t got = want;
    tinfl_status s = tinfl_decompress(t, in, &n, out, out, &got, TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    free(t);
    return s >= TINFL_STATUS_DONE && got == want;
}

static bool unfilter(uint8_t *raw, int stride, int h, int bpp) {
    for (int y = 0; y < h; y++) {
        uint8_t *r = raw + (size_t)y * (stride + 1), f = *r++;
        const uint8_t *up = y ? r - stride - 1 : NULL;
        if (f > 4) return false;
        for (int x = 0; x < stride; x++) {
            int a = x >= bpp ? r[x - bpp] : 0, b = up ? up[x] : 0, c = up && x >= bpp ? up[x - bpp] : 0, add = 0;
            if (f == 1) add = a;
            else if (f == 2) add = b;
            else if (f == 3) add = (a + b) / 2;
            else if (f == 4) {
                int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
                add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            }
            r[x] = (uint8_t)(r[x] + add);
        }
    }
    return true;
}

static bool png(const uint8_t *d, int len, pic_t *p) {
    uint8_t *z = NULL, *raw = NULL, pal[256][4];
    size_t zn = 0;
    int w = 0, h = 0, type = -1, bits = 0;
    bool ok = false;
    memset(pal, 255, sizeof(pal));
    for (int at = 8; at + 12 <= len;) {
        uint32_t n = be32(d + at);
        const uint8_t *id = d + at + 4, *b = d + at + 8;
        if (n > (uint32_t)(len - at - 12)) break;
        if (!memcmp(id, "IHDR", 4)) {
            if (n < 13 || type >= 0) goto out;
            uint32_t ww = be32(b), hh = be32(b + 4);
            bits = b[8], type = b[9];
            if (!ww || !hh || ww > MAX_SIDE || hh > MAX_SIDE || b[12]) goto out;  // interlaced ones aren't worth it
            if (!(type == 3 ? bits == 1 || bits == 2 || bits == 4 || bits == 8 : (type == 0 || type == 2 || type == 4 || type == 6) && bits == 8)) goto out;
            w = ww, h = hh;
            if (!(z = big(len))) goto out;
        } else if (!memcmp(id, "PLTE", 4)) {
            for (uint32_t i = 0; i < n / 3 && i < 256; i++) memcpy(pal[i], b + i * 3, 3);
        } else if (!memcmp(id, "tRNS", 4) && type == 3) {
            for (uint32_t i = 0; i < n && i < 256; i++) pal[i][3] = b[i];
        } else if (!memcmp(id, "IDAT", 4) && z) {
            memcpy(z + zn, b, n);
            zn += n;
        } else if (!memcmp(id, "IEND", 4)) break;
        at += 12 + n;
    }
    if (!zn) goto out;
    int ch = type == 6 ? 4 : type == 2 ? 3 : type == 4 ? 2 : 1, stride = (w * ch * bits + 7) / 8;
    size_t rn = (size_t)(stride + 1) * h;
    if (!(raw = big(rn)) || !unpack(z, zn, raw, rn) || !unfilter(raw, stride, h, ch)) goto out;
    if (!(p->rgba = big((size_t)w * h * 4))) goto out;
    for (int y = 0; y < h; y++) {
        const uint8_t *r = raw + (size_t)y * (stride + 1) + 1;
        uint8_t *o = p->rgba + (size_t)y * w * 4;
        for (int x = 0; x < w; x++, o += 4) {
            const uint8_t *s = r + x * ch;
            if (type == 3) memcpy(o, pal[r[x * bits / 8] >> (8 - bits - x * bits % 8) & ((1 << bits) - 1)], 4);
            else if (ch > 2) o[0] = s[0], o[1] = s[1], o[2] = s[2], o[3] = ch == 4 ? s[3] : 255;
            else o[0] = o[1] = o[2] = s[0], o[3] = ch == 2 ? s[1] : 255;
        }
    }
    p->w = w, p->h = h, ok = true;
out:
    free(z), free(raw);
    return ok;
}

// -- JPEG ----------------------------------------------------------------------
typedef struct { const uint8_t *d; size_t left; pic_t *p; } jpg_t;
static size_t jpg_in(JDEC *j, uint8_t *to, size_t n) {
    jpg_t *g = j->device;
    if (n > g->left) n = g->left;
    if (to) memcpy(to, g->d, n);
    g->d += n, g->left -= n;
    return n;
}
static int jpg_out(JDEC *j, void *bits, JRECT *r) {
    pic_t *p = ((jpg_t *)j->device)->p;
    const uint8_t *s = bits;
    for (int y = r->top; y <= r->bottom; y++)
        for (int x = r->left; x <= r->right; x++, s += 3)
            if (x < p->w && y < p->h) {
                uint8_t *o = p->rgba + ((size_t)y * p->w + x) * 4;
                o[0] = s[0], o[1] = s[1], o[2] = s[2], o[3] = 255;
            }
    return 1;
}
static bool jpg(const uint8_t *d, int len, int want, pic_t *p) {
    enum { POOL = 8 * 1024 };
    jpg_t g = {d, (size_t)len, p};
    JDEC *j = big(sizeof(*j));
    void *pool = big(POOL);
    bool ok = false;
    if (!j || !pool || jd_prepare(j, jpg_in, pool, POOL, &g) != JDR_OK || !j->width || !j->height) goto out;
    int small = j->width < j->height ? j->width : j->height, s = 0;
    while (s < 3 && (small >> (s + 1)) >= want * 3 / 2) s++;
    p->w = j->width >> s, p->h = j->height >> s;
    if (p->w > MAX_SIDE || p->h > MAX_SIDE || !p->w || !p->h || !(p->rgba = big((size_t)p->w * p->h * 4))) goto out;
    memset(p->rgba, 0, (size_t)p->w * p->h * 4);
    ok = jd_decomp(j, jpg_out, s) == JDR_OK;
out:
    free(j), free(pool);
    return ok;
}

bool pic_open(const uint8_t *d, int len, int want, pic_t *p) {
    memset(p, 0, sizeof(*p));
    bool ok = false;
    if (len > 24 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8)) ok = png(d, len, p);
    else if (len > 24 && d[0] == 0xff && d[1] == 0xd8) ok = jpg(d, len, want, p);
    if (!ok) pic_close(p);
    return ok;
}
void pic_close(pic_t *p) {
    free(p->rgba);
    memset(p, 0, sizeof(*p));
}

void pic_square(const pic_t *p, int n, uint32_t *out) {
    int side = p->w < p->h ? p->w : p->h;
    float left = (p->w - side) / 2, top = (p->h - side) / 2, step = side / (float)n;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {  // average of everything under this pixel
            float x0 = left + x * step, x1 = x0 + step, y0 = top + y * step, y1 = y0 + step, r = 0, g = 0, b = 0, a = 0, all = 0;
            for (int sy = (int)y0; sy < y1 && sy < p->h; sy++) {
                float hy = fminf(y1, sy + 1) - fmaxf(y0, sy);
                const uint8_t *s = p->rgba + ((size_t)sy * p->w + (int)x0) * 4;
                for (int sx = (int)x0; sx < x1 && sx < p->w; sx++, s += 4) {
                    float k = hy * (fminf(x1, sx + 1) - fmaxf(x0, sx)), ka = k * s[3] / 255;
                    r += s[0] * ka, g += s[1] * ka, b += s[2] * ka, a += ka, all += k;
                }
            }
            if (all <= 0) all = 1;
            out[y * n + x] = (uint32_t)(a / all * 255 + .5f) << 24 | (uint32_t)(r / all + .5f) << 16 | (uint32_t)(g / all + .5f) << 8 | (uint32_t)(b / all + .5f);
        }
}

uint32_t pic_tint(const uint32_t *px, int n) {
    float r = 0, g = 0, b = 0, w = 0;
    for (int i = 0; i < n * n; i++) {
        int R = px[i] >> 16 & 255, G = px[i] >> 8 & 255, B = px[i] & 255;
        int hi = R > G ? R > B ? R : B : G > B ? G : B, lo = R < G ? R < B ? R : B : G < B ? G : B;
        float k = (float)(hi - lo) * (hi - lo) / 255;  // colourful pixels count, greys don't
        r += R * k, g += G * k, b += B * k, w += k;
    }
    if (w < n * n * .6f) return 0x7f8fb5;  // black and white cover
    r /= w, g /= w, b /= w;
    float up = 225 / fmaxf(fmaxf(r, g), fmaxf(b, 1));
    return (uint32_t)(r * up) << 16 | (uint32_t)(g * up) << 8 | (uint32_t)(b * up);
}
