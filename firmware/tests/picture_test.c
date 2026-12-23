// Covers and crests (main/picture.c): every kind of PNG, JPEGs, and thousands of broken files.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "picture.h"
static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
static const char *dir;
static uint8_t *load(const char *n, int *len) {
    char p[300];
    snprintf(p, sizeof(p), "%s/%s", dir, n);
    FILE *f = fopen(p, "rb");
    if (!f) { perror(p); exit(2); }
    fseek(f, 0, 2), *len = (int)ftell(f), rewind(f);
    uint8_t *b = malloc(*len);
    if (fread(b, 1, *len, f) != (size_t)*len) exit(2);
    fclose(f);
    return b;
}
static bool open_file(const char *n, int want, pic_t *p) {
    int len;
    uint8_t *d = load(n, &len);
    bool ok = pic_open(d, len, want, p);
    free(d);
    return ok;
}
static void want(int x, int y, int *o) { o[0] = x * 255 / 39, o[1] = y * 255 / 29, o[2] = (x * 7 + y * 13) % 256, o[3] = x < 20 ? 255 : y * 8; }

int main(int c, char **v) {
    (void)c, dir = v[1];
    pic_t p, q;
    const char *N[] = {"rgba.png", "rgb.png", "grey.png", "greya.png"};
    for (int k = 0; k < 4; k++) {
        CHECK(open_file(N[k], 72, &p) && p.w == 40 && p.h == 30);
        int bad = 0;
        for (int y = 0; y < p.h; y++)
            for (int x = 0; x < p.w; x++) {
                int w[4];
                want(x, y, w);
                if (k > 1) w[1] = w[2] = w[0];
                if (k == 1 || k == 2) w[3] = 255;
                for (int i = 0; i < 4; i++) bad += p.rgba[(y * 40 + x) * 4 + i] != w[i];
            }
        CHECK(bad == 0);
        pic_close(&p);
    }
    CHECK(open_file("pal4.png", 72, &p));
    CHECK(p.rgba[0] == 0 && p.rgba[3] == 100 && p.rgba[5 * 4] == 15 && p.rgba[5 * 4 + 3] == 105 && p.rgba[12 * 4 + 3] == 255);
    pic_close(&p);
    CHECK(!open_file("laced.png", 72, &p) && !p.rgba);
    CHECK(!open_file("huge.png", 72, &p) && !p.rgba);

    // a big JPEG is opened smaller, a small one isn't, and colours survive
    static uint32_t a[140 * 140], b[140 * 140];
    CHECK(open_file("cover.jpg", 140, &p) && p.w == 320 && p.h == 320);
    CHECK(open_file("cover.png", 140, &q) && q.w == 640);
    pic_square(&p, 140, a), pic_square(&q, 140, b);
    double off = 0;
    for (int i = 0; i < 140 * 140; i++)
        for (int s = 0; s < 24; s += 8) off += abs((int)(a[i] >> s & 255) - (int)(b[i] >> s & 255));
    printf("jpeg differs from the original by %.2f of 255\n", off / (140 * 140 * 3));
    CHECK(off / (140 * 140 * 3) < 6);
    CHECK(a[0] >> 24 == 255);
    uint32_t t = pic_tint(a, 140);
    CHECK(fmax(fmax(t >> 16 & 255, t >> 8 & 255), t & 255) >= 220);
    pic_close(&p), pic_close(&q);
    CHECK(open_file("wide.jpg", 140, &p) && p.w == 320 && p.h == 180);
    pic_square(&p, 140, a), pic_close(&p);
    CHECK(open_file("tiny.jpg", 140, &p) && p.w == 9);
    pic_square(&p, 140, a), pic_close(&p);
    memset(a, 0, sizeof(a));
    CHECK(pic_tint(a, 140) != 0);  // black cover: still a usable colour

    // see-through edges: colour is multiplied by opacity
    CHECK(open_file("rgba.png", 72, &p));
    pic_square(&p, 30, a);
    int over = 0;
    for (int i = 0; i < 900; i++)
        for (int s = 0; s < 24; s += 8) over += (a[i] >> s & 255) > (a[i] >> 24) + 1;
    CHECK(!over);
    pic_close(&p);

    // broken files: anything may come out, but never a crash
    const char *F[] = {"rgba.png", "pal4.png", "wide.jpg", "tiny.jpg", "greya.png"};
    unsigned seed = 7, opened = 0;
#define RND (seed = seed * 1664525u + 1013904223u, seed >> 12)
    for (int k = 0; k < 5; k++) {
        int len;
        uint8_t *d = load(F[k], &len);
        for (int i = 0; i < 4000; i++) {
            int n = i & 1 ? len : (int)(RND % (len + 1));
            uint8_t *x = malloc(n + 1);
            memcpy(x, d, n);
            for (int m = RND % 6; m-- > 0 && n;) {
                unsigned at = RND % (i & 2 ? n : n < 700 ? n : 700);
                x[at] = (uint8_t)RND;
            }
            if (pic_open(x, n, 140, &p)) opened++, pic_square(&p, 20, a), pic_close(&p);
            free(x);
        }
        free(d);
    }
    printf("%u of 20000 damaged files could still be shown\n", opened);
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
