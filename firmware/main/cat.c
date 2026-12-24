#include "cat.h"

#include <math.h>
#include <string.h>
#include "gfx.h"
#include "prefs.h"
#include "tilt.h"

#define PI 3.14159265f
#define TAU 6.2831853f

// Everything that moves, as numbers, so any pose can melt into any other.
// Units are pixels at size 1; the cat stands on y = 0, faces +x, up is negative.
typedef union {
    struct {
        float hipx, hipy, chx, chy, hx, hy, tilt;  // hips, chest, head
        float px[4], py[4];                        // paws: near back, near front, far back, far front
        float ta, tc, tw;                          // tail: angle at the root, curl, wave
        float eye, ears, thigh, squash;            // eye 1 open, 0 shut, -1 happy arcs, 2 spinning
    };
    float v[23];
} pose_t;

static struct {
    float x, dir, face, t, left, right, target, act_t, act_len, lift, vy, blink, phase, fly_x, fly_y, fly_t;
    cat_act_t act;
    bool night, inited, fly, shook, woken;
    float slope, hey, hop;                       // hey: seconds since something startled it; hop: a rabbit doesn't walk
    foot_t foot;
    pose_t p;
    uint32_t rng;
    struct { float x, y, t; } heart[5];
} C;

static float rnd(float a, float b) {
    C.rng = C.rng * 1664525u + 1013904223u;
    return a + (b - a) * ((C.rng >> 8) & 0xffff) / 65535.0f;
}
static float ease(float t) { return t <= 0 ? 0 : t >= 1 ? 1 : t * t * (3 - 2 * t); }

// one paw through a stride: on the ground sliding back, then lifted forward
static void stride(float ph, float len, float high, float *x, float *y) {
    ph -= floorf(ph);
    if (ph < .6f) *x = len * (.5f - ph / .6f), *y = 0;
    else {
        float u = (ph - .6f) / .4f;
        *x = len * (ease(u) - .5f), *y = -high * sinf(u * PI);
    }
}

static pose_t pose_for(cat_act_t act, float t, float phase) {
    pose_t p = {.hipx = -23, .hipy = -34, .chx = 17, .chy = -35, .hx = 37, .hy = -53, .px = {-25, 18, -20, 23},
                .ta = -2.3f, .tc = .9f, .tw = 1, .eye = 1, .ears = 1, .thigh = 0, .squash = 1};
    float x, y;
    switch (act) {
        case CAT_WALK:
        case CAT_RUN:
        case CAT_HUNT: {
            bool run = act == CAT_RUN, low = act == CAT_HUNT;
            static const float OFF_W[4] = {0, .25f, .5f, .75f}, OFF_R[4] = {0, .45f, .1f, .55f};
            for (int i = 0; i < 4; i++) {
                stride(phase + (run ? OFF_R[i] : OFF_W[i]), run ? 40 : low ? 16 : 24, run ? 12 : 7, &x, &y);
                p.px[i] = (i & 1 ? 19 : -24) + x + (i > 1 ? 2 : 0), p.py[i] = y;
            }
            float bob = sinf(phase * 2 * TAU);
            p.hipy += bob * (run ? 3 : 1.1f), p.chy -= bob * (run ? 3 : 1.1f), p.hy += bob * .7f;
            if (run) p.chx += 4, p.hipx -= 3, p.hx = 45, p.hy = -47, p.ta = -2.85f, p.tc = .25f, p.ears = .6f;
            if (low) p.hipy = -27 + 2 * sinf(t * 9), p.chy = -22, p.hx = 40, p.hy = -30, p.ta = -2.9f, p.tc = .3f, p.tw = 2;
            break;
        }
        case CAT_SIT:
        case CAT_LOVE:
        case CAT_WASH:
            p.hipx = -10, p.hipy = -17, p.chx = 6, p.chy = -36, p.hx = 13, p.hy = -60, p.thigh = 1;
            p.px[0] = 5, p.px[1] = 13, p.px[2] = 9, p.px[3] = 18;
            p.ta = 2.75f, p.tc = -1.0f, p.tw = .5f;
            if (act == CAT_LOVE) p.eye = -1, p.tilt = .16f * sinf(t * 3.2f), p.hy += 1.5f * sinf(t * 6), p.ta = -2.0f, p.tc = 1.1f;
            if (act == CAT_WASH) {
                float k = sinf(t * 7);
                p.px[1] = 22 + 2 * k, p.py[1] = -49 - 5 * k, p.tilt = .2f + .1f * k, p.hy = -56 + 2 * k, p.hx = 14, p.eye = 0;
            }
            break;
        case CAT_SLEEP: {
            float br = sinf(t * 1.5f);
            p.hipx = -15, p.hipy = -14.5f - .5f * br, p.chx = 10, p.chy = -13 - .5f * br, p.hx = 27, p.hy = -12.5f, p.tilt = .22f, p.thigh = 1;
            p.px[0] = 2, p.px[1] = 24, p.px[2] = 5, p.px[3] = 29;
            p.ta = 2.95f, p.tc = -1.75f, p.tw = .12f, p.eye = 0, p.ears = .85f, p.squash = 1 + .02f * br;
            break;
        }
        case CAT_STRETCH:
            p.hipy = -38, p.chx = 21, p.chy = -17, p.hx = 40, p.hy = -29, p.px[1] = 41, p.px[3] = 45, p.px[0] = -25, p.px[2] = -20, p.ta = -1.9f, p.tc = .7f, p.eye = 0;
            break;
        case CAT_SLIDE: {  // bottom first, claws out
            float j = sinf(t * 31);
            p.hipx = -19, p.hipy = -19, p.chx = 14, p.chy = -15.5f, p.hx = 33, p.hy = -28, p.tilt = -.12f;
            p.px[0] = -39 - 2 * j, p.px[2] = -33 + 2 * j, p.px[1] = 41 + 2.5f * j, p.px[3] = 46 - 2.5f * j;
            p.ta = -1.9f, p.tc = .35f, p.tw = 2.4f, p.eye = 1.4f, p.ears = -.9f;
            break;
        }
        case CAT_SHAKE: {  // from the head down to the tail
            float k = sinf(t * 40), l = sinf(t * 40 - 1.1f);
            p.tilt = .42f * k, p.hx += 2.2f * k, p.chx += 1.6f * l, p.hipx += 1.4f * sinf(t * 40 - 2.2f), p.squash = 1.05f + .05f * l;
            p.ears = .4f + .6f * l, p.eye = 0, p.ta += .5f * sinf(t * 40 - 3);
            break;
        }
        case CAT_DIZZY:
            p.hipx = -10, p.hipy = -17, p.chx = 6 + 1.5f * cosf(t * 5), p.chy = -36, p.thigh = 1;
            p.hx = 13 + 4.5f * cosf(t * 5), p.hy = -58 + 2.4f * sinf(t * 5), p.tilt = .24f * sinf(t * 5 - .6f);
            p.px[0] = 5, p.px[1] = 13, p.px[2] = 9, p.px[3] = 18;
            p.ta = 2.75f, p.tc = -1.0f, p.tw = .5f, p.eye = 2, p.ears = .2f;
            break;
        case CAT_PERK:   // still lying, but wide awake
            p.hipx = -15, p.hipy = -14.5f, p.chx = 10, p.chy = -15, p.hx = 22 + 1.5f * sinf(t * 3), p.hy = -39, p.tilt = .12f * sinf(t * 3), p.thigh = 1;
            p.px[0] = 2, p.px[1] = 24, p.px[2] = 5, p.px[3] = 29;
            p.ta = 2.95f, p.tc = -1.75f, p.tw = .4f, p.eye = 1.3f, p.ears = 1.35f;
            break;
        case CAT_ALERT:  // sits up straight
            p.hipx = -10, p.hipy = -17, p.chx = 6, p.chy = -38, p.hx = 13 + 1.5f * sinf(t * 3), p.hy = -64, p.tilt = .14f * sinf(t * 3), p.thigh = 1;
            p.px[0] = 5, p.px[1] = 13, p.px[2] = 9, p.px[3] = 18;
            p.ta = 2.75f, p.tc = -1.0f, p.tw = 1.2f, p.eye = 1.3f, p.ears = 1.35f;
            break;
        case CAT_POUNCE:
            p.hipy = -36, p.chx = 21, p.chy = -42, p.hx = 43, p.hy = -56, p.px[0] = -39, p.py[0] = -12, p.px[2] = -34, p.py[2] = -9;
            p.px[1] = 40, p.py[1] = -36, p.px[3] = 44, p.py[3] = -31, p.ta = -2.7f, p.tc = .4f;
            break;
    }
    return p;
}

// -- drawing -----------------------------------------------------------------------
static struct { float x, y, s, dir, l, t, wide; } D;
static float X(float x) { return D.x + D.dir * D.s * D.wide * x; }
static float Y(float y) { return D.y + D.s * y; }
static uint32_t lit(uint32_t c) { return g_mix(0x0b1030, c, .42f + .58f * D.l); }
static void limb(float x0, float y0, float r0, float x1, float y1, float r1, uint32_t c) {
    g_limb(X(x0), Y(y0), r0 * D.s, X(x1), Y(y1), r1 * D.s, lit(c), 1);
}
static void oval(float x, float y, float rx, float ry, float rot, uint32_t c, float a) {
    g_ellipse(X(x), Y(y), rx * D.s, ry * D.s, rot * D.dir, lit(c), a);
}

// Who lives here (prefs.h), and in which coat. The first one is the cat it all began with.
enum { CAT, DOG, FOX, RABBIT };
enum { STRIPES = 1, POINTS = 2, PATCHES = 4, SPOTS = 8, UPRIGHT = 16, BIG_EARS = 32, BLAZE = 64 };
typedef struct {
    uint32_t fur, far, mark, light, pink, ink;  // the legs behind; stripes, ears or socks; chest and belly; ears and nose; eyes
    uint32_t line, iris, collar;                // mouth and shut eyes when ink wouldn't show; 0 = none
    int how;
} coat_t;
static const coat_t COATS[4][6] = {
    [CAT] = {{0xF2A154, 0xCF7F3A, 0xD07C34, 0xFFEAD0, 0xF59A94, 0x2A1B22, 0, 0, 0, STRIPES},
             {0x9CA6B8, 0x78829A, 0x6E778D, 0xF3F5F9, 0xF2A7A7, 0x1E222E, 0, 0, 0, STRIPES},
             {0x3F4152, 0x2C2E3C, 0x353746, 0xF4F5F9, 0xE8939A, 0x15161C, 0xC9CCDA, 0xF3D35B, 0, 0},
             {0xF6F2EC, 0xD6D1CB, 0xE6E0D8, 0xFFFFFF, 0xF7A6A8, 0x37414F, 0, 0x7CC3F0, 0, 0},
             {0xF0DDC4, 0xA98668, 0x7A5644, 0xFBF2E4, 0xD69A8C, 0x2A1B22, 0, 0x66B4EC, 0, POINTS},
             {0xF8F3EB, 0xD8D1C7, 0xEE9448, 0xFFFFFF, 0xF59A94, 0x2E2A32, 0, 0, 0, PATCHES}},
    [DOG] = {{0xEBB96E, 0xC4924C, 0xCF9548, 0xFCEBCB, 0xF0837F, 0x2A1B22, 0, 0, 0xE5484D, 0},
             {0x9A6644, 0x744A2F, 0x744528, 0xD9AE86, 0xF0837F, 0x1F1310, 0, 0, 0x4DB6E8, 0},
             {0xFBF7F0, 0xD9D3C9, 0xB97337, 0xFFFFFF, 0xF0837F, 0x2A1B22, 0, 0, 0x3FB37F, PATCHES},
             {0x46424F, 0x302D38, 0x38343F, 0xDFA064, 0xF0837F, 0x15131A, 0xC9C4D4, 0x9A5B2E, 0xF2B84B, 0},
             {0x8E9AAE, 0x6C778B, 0x5F6A80, 0xF8FAFD, 0xF0837F, 0x1B2230, 0, 0x74C5F5, 0x7C6BE0, UPRIGHT},
             {0xFBFBFB, 0xD8D8DC, 0x2D2E38, 0xFFFFFF, 0xF0837F, 0x1D1E26, 0, 0, 0xE5484D, SPOTS}},
    [FOX] = {{0xEC7A3E, 0xB9562B, 0x47302F, 0xFFF4E8, 0x5A3A3A, 0x2A1B22, 0, 0, 0, 0},
             {0xF4F7FC, 0xCCD6E5, 0xC4CFDF, 0xFFFFFF, 0xB9A6B4, 0x26303F, 0, 0, 0, 0},
             {0x5B6579, 0x404859, 0x2A2F3B, 0xE2E7F0, 0x8D8697, 0x14171E, 0xC9CEDA, 0xF5BE4F, 0, 0},
             {0xEDC891, 0xC59F6E, 0xB88A5B, 0xFFF6E4, 0xE7A894, 0x2A1B22, 0, 0, 0, BIG_EARS}},
    [RABBIT] = {{0xC29470, 0x99704E, 0xA97B57, 0xF8EBDD, 0xF2A39B, 0x2A1B22, 0, 0, 0, 0},
                {0xF8F6F3, 0xD6D2CD, 0xEAE6E1, 0xFFFFFF, 0xF7A8B2, 0x4A2736, 0, 0, 0, 0},
                {0x9DA6B6, 0x78818F, 0x8892A3, 0xF3F5F9, 0xF2A7AE, 0x1E222E, 0, 0, 0, 0},
                {0x484A5A, 0x323442, 0x3C3E4C, 0xFFFFFF, 0xF2A7AE, 0x17181F, 0xC9CCDA, 0, 0, BLAZE}},
};
static const int COATS_N[4] = {6, 6, 4, 4};
int cat_coats(int pet) { return COATS_N[pet & 3]; }
static int K;                                   // who's being drawn
static const coat_t *F = &COATS[0][0];
#define FUR F->fur
#define FUR_FAR F->far
#define STRIPE F->mark
#define CREAM F->light
#define PINK F->pink
#define INK F->ink
#define LINE (F->line ? F->line : F->ink)
#define HAS(x) (F->how & (x))

// thigh and shin with the knee where the bones say it should be
static void leg(float hx, float hy, float px, float py, bool back, bool far, float r) {
    uint32_t c = far ? FUR_FAR : FUR, low = c;   // low: from the knee down
    if (K == FOX) low = far ? g_mix(STRIPE, 0, .25f) : STRIPE;
    if (HAS(POINTS)) low = far ? FUR_FAR : STRIPE;
    float a = 15.5f, b = 15.5f, dx = px - hx, dy = (py - 4) - hy, d = sqrtf(dx * dx + dy * dy);
    if (d > a + b - .2f) d = a + b - .2f;
    if (d < 3) d = 3;
    float base = atan2f(dy, dx), bend = acosf((a * a + d * d - b * b) / (2 * a * d));
    float k = base + (back ? -bend : bend) * (back ? 1 : .55f);
    float kx = hx + a * cosf(k), ky = hy + a * sinf(k);
    limb(hx, hy, r * 1.35f, kx, ky, r, c);
    limb(kx, ky, r, px, py - 4, r * .78f, K == FOX ? c : low);
    if (K == FOX) limb(kx + (px - kx) * .42f, ky + (py - 4 - ky) * .42f, r * .86f, px, py - 4, r * .76f, low);
    if (K == RABBIT && back) limb(px - 5, py - 3.6f, 3.8f, px + 5.4f, py - 3.2f, 3.3f, c);   // a long hind foot
    else limb(px - .5f, py - 3.6f, 3.7f, px + 3.4f, py - 3.2f, 3.3f, HAS(PATCHES) || (HAS(SPOTS) && !far) ? CREAM : low);
}

#define HX(a, b) (p->hx + (a) * cs - (b) * sn)
#define HY(a, b) (p->hy + (a) * sn + (b) * cs)
#define TRI(a, b, c, d, e, f, col) g_tri(X(HX(a, b)), Y(HY(a, b)), X(HX(c, d)), Y(HY(c, d)), X(HX(e, f)), Y(HY(e, f)), lit(col), 1)
#define LIMB(a, b, ra, c, d, rb, col) limb(HX(a, b), HY(a, b), ra, HX(c, d), HY(c, d), rb, col)
#define OVAL(a, b, rx, ry, col) oval(HX(a, b), HY(a, b), rx, ry, p->tilt, col, 1)

static void eyes(const pose_t *p, float cs, float sn, float x0, float x1, float ey) {
    const float EX[2] = {x0, x1};
    for (int i = 0; i < 2; i++) {
        float ex = EX[i];
        if (p->eye > 1.7f) {               // everything goes round
            float cx = X(HX(ex, ey)), cy = Y(HY(ex, ey)), q = D.t * 1.3f - floorf(D.t * 1.3f);
            g_circle(cx, cy, 5.2f * D.s, lit(0xffffff), 1);
            g_arc(cx, cy, 3.5f * D.s, 1.3f * D.s, q, q + .78f, lit(0x2A1B22), 1), g_circle(cx, cy, 1.2f * D.s, lit(0x2A1B22), 1);
        } else if (p->eye > .15f) {
            float o = p->eye;
            if (F->iris) oval(HX(ex, ey), HY(ex, ey), 3.7f, 4.1f * o, p->tilt, F->iris, 1);
            oval(HX(ex, ey), HY(ex, ey), F->iris ? 2.2f : 2.9f, (F->iris ? 3.2f : 3.5f) * o, p->tilt, INK, 1);
            if (o > .6f) g_circle(X(HX(ex, ey)) + 1.0f * D.s, Y(HY(ex, ey)) - 1.3f * D.s, 1.05f * D.s, 0xffffff, .95f);
        } else {
            float bow = p->eye < -.4f ? -2.4f : 1.5f;  // happy arcs up, asleep arcs down
            limb(HX(ex - 3, ey + 1), HY(ex - 3, ey + 1), .75f, HX(ex, ey + 1 + bow), HY(ex, ey + 1 + bow), .75f, LINE);
            limb(HX(ex, ey + 1 + bow), HY(ex, ey + 1 + bow), .75f, HX(ex + 3, ey + 1), HY(ex + 3, ey + 1), .75f, LINE);
        }
    }
    if (p->eye < -.4f) {
        uint32_t blush = K == CAT ? PINK : 0xF59A94;
        oval(HX(x0 - 3.4f, ey + 5.2f), HY(x0 - 3.4f, ey + 5.2f), 2.6f, 1.5f, 0, blush, .7f);
        oval(HX(x1 + 2.8f, ey + 5.2f), HY(x1 + 2.8f, ey + 5.2f), 2.2f, 1.5f, 0, blush, .7f);
    }
}
static void whiskers(const pose_t *p, float cs, float sn, float a) {
    for (int i = 0; i < 2; i++) {
        float w = i ? 1.6f : -1.2f;
        g_limb(X(HX(-4, 5.6f + w)), Y(HY(-4, 5.6f + w)), .4f, X(HX(-15.5f, 4.4f + 2.4f * w)), Y(HY(-15.5f, 4.4f + 2.4f * w)), .3f, 0xffffff, a);
        g_limb(X(HX(11, 5.6f + w)), Y(HY(11, 5.6f + w)), .4f, X(HX(21, 4.4f + 2.4f * w)), Y(HY(21, 4.4f + 2.4f * w)), .3f, 0xffffff, a);
    }
}
static void mouth(const pose_t *p, float cs, float sn, float x, float y, uint32_t c) {
    LIMB(x, y, .45f, x, y + 1.9f, .45f, c);
    LIMB(x, y + 1.9f, .5f, x - 2.3f, y + 2.9f, .45f, c);
    LIMB(x, y + 1.9f, .5f, x + 2.3f, y + 2.9f, .45f, c);
}

static void smile(const pose_t *p, float cs, float sn, float x, float y, float w, uint32_t c) {
    LIMB(x, y, .5f, x, y + 2.2f, .5f, c);
    for (int d = -1; d < 2; d += 2) LIMB(x, y + 2.2f, .5f, x + d * w * .55f, y + 3.3f, .5f, c), LIMB(x + d * w * .55f, y + 3.3f, .5f, x + d * w, y + 2.2f, .45f, c);
}

static void cat_head(const pose_t *p, float cs, float sn) {
    float up = -21.5f * (.7f + .3f * p->ears);
    uint32_t ear = HAS(POINTS) ? STRIPE : FUR, ear2 = HAS(PATCHES) ? 0x3B3A46 : ear;
    TRI(-13.2f, -4, -10.5f, up, -1.5f, -11.5f, HAS(PATCHES) ? STRIPE : ear);
    TRI(12.8f, -4, 11, up, 2.5f, -11.5f, ear2);
    TRI(-10.8f, -8, -9.3f, up + 4.5f, -4, -11, PINK);
    TRI(11, -8, 9.8f, up + 4.5f, 5, -11, PINK);
    oval(p->hx, p->hy, 15.8f, 13.4f, p->tilt, FUR, 1);
    if (HAS(POINTS)) OVAL(4, 3.2f, 11.5f, 8.6f, g_mix(FUR, STRIPE, .55f)), OVAL(4, 4, 9, 7, g_mix(FUR, STRIPE, .8f));
    if (HAS(PATCHES)) OVAL(-6.5f, -6, 7.5f, 5.6f, STRIPE), OVAL(11.2f, -5.4f, 4.4f, 5.2f, 0x3B3A46);
    for (int i = -1; i < 2 && HAS(STRIPES); i++)  // the tabby M
        limb(HX(1.2f + i * 4.2f, -12), HY(1.2f + i * 4.2f, -12), 1.1f, HX(1.2f + i * 3.4f, -7.8f), HY(1.2f + i * 3.4f, -7.8f), .7f, STRIPE);
    if (HAS(STRIPES)) limb(HX(-14.4f, 1), HY(-14.4f, 1), 1, HX(-10.4f, 1.6f), HY(-10.4f, 1.6f), .6f, STRIPE);
    if (!HAS(POINTS)) OVAL(1.2f, 6.2f, 5, 4, CREAM), OVAL(6.6f, 6.2f, 5, 4, CREAM);
    eyes(p, cs, sn, -3.4f, 10.2f, -.6f);
    TRI(2, 3, 5.8f, 3, 3.9f, 5.5f, PINK);
    mouth(p, cs, sn, 3.9f, 5.3f, HAS(POINTS) ? 0x2A1B22 : INK);
    whiskers(p, cs, sn, .55f);
}

// An ear that hangs, and swings with what the dog is doing.
static void flop(const pose_t *p, float cs, float sn, float x, float y, float side, uint32_t c) {
    float up = p->ears > 1 ? (p->ears - 1) * 2.4f : 0, back = p->ears < 0 ? -p->ears : 0;
    float a = PI / 2 + side * (.30f + up + .1f * sinf(D.t * 2.3f + side)) + back * .9f, ex = x + 11.5f * cosf(a), ey = y + 11.5f * sinf(a);
    LIMB(x, y, 4.2f, ex, ey, 5.6f, c);
}
static void dog_head(const pose_t *p, float cs, float sn) {
    bool happy = p->eye < -.4f;
    if (HAS(UPRIGHT)) {
        float up = -22 * (.72f + .28f * p->ears);
        if (p->ears < 0) LIMB(-6, -8, 6, -19, -11, 1.2f, STRIPE), LIMB(4, -9, 5, -10, -14.5f, 1, STRIPE);
        TRI(-13, -4, -11, up, -2, -11.5f, STRIPE), TRI(13, -4, 12.4f, up, 3, -11.5f, STRIPE);
        TRI(-10.8f, -8, -9.8f, up + 5.5f, -4.4f, -11, CREAM), TRI(11.2f, -8, 11, up + 5.5f, 5.6f, -11, CREAM);
    } else flop(p, cs, sn, 11.8f, -8.5f, -1, g_mix(STRIPE, 0, .16f));   // the one further away goes behind
    oval(p->hx, p->hy, 15.4f, 13.6f, p->tilt, FUR, 1);
    if (HAS(PATCHES)) OVAL(9.6f, -3.4f, 6.2f, 7, STRIPE);
    if (HAS(UPRIGHT)) {                                              // a husky's mask
        OVAL(-3.6f, 2.4f, 8.6f, 8.8f, CREAM), OVAL(10, 2.4f, 5.4f, 8.8f, CREAM);
        LIMB(3.4f, -13, 2.6f, 4.4f, -1, 1.6f, FUR);
    } else if (!HAS(SPOTS) && !HAS(PATCHES) && CREAM == 0xDFA064) OVAL(-3.8f, -6.6f, 2.2f, 1.5f, CREAM), OVAL(10.4f, -6.6f, 2, 1.4f, CREAM);
    if (HAS(SPOTS)) OVAL(-8, -7, 2.4f, 2, STRIPE), OVAL(3.4f, -10.4f, 1.8f, 1.5f, STRIPE), OVAL(-11.6f, 2.6f, 1.6f, 1.8f, STRIPE);
    OVAL(4.6f, 6.4f, 9, 6.2f, CREAM);                                // the muzzle
    if (happy || (p->tw > 2.2f && p->eye > 1.2f)) LIMB(5.6f, 11.2f, 2.7f, 6, 14.4f + .7f * sinf(D.t * 9), 2.5f, PINK);
    smile(p, cs, sn, 4.8f, 5.6f, 5, 0x2A1B22);
    OVAL(4.8f, 2.6f, 3.7f, 2.7f, 0x2A2026);
    g_circle(X(HX(4, 1.8f)), Y(HY(4, 1.8f)), .85f * D.s, 0xffffff, .55f);
    eyes(p, cs, sn, -4.6f, 12, -2.2f);
    if (!HAS(UPRIGHT)) flop(p, cs, sn, -12, -8.4f, 1, STRIPE);
}

static void fox_head(const pose_t *p, float cs, float sn) {
    float big = HAS(BIG_EARS) ? 1.42f : 1.12f, up = -23 * (.7f + .3f * p->ears) * big, w = HAS(BIG_EARS) ? 2.4f : 0;
    if (p->ears < 0) {                                               // laid back
        LIMB(-6, -8, 6, -20 - w * 2, -11 - w, 1.2f, FUR), LIMB(4, -9, 5, -10 - w * 2, -15 - w, 1, FUR_FAR);
        w = -6, up = -8;
    }
    uint32_t tip = HAS(BIG_EARS) || STRIPE == 0xC4CFDF ? FUR : STRIPE;
    TRI(-14.4f - w, -3, -12.5f - w, up, -1.5f, -11.5f, FUR), TRI(13.6f + w, -3, 13 + w, up, 3, -11.5f, FUR);
    TRI(-13.4f - w, up * .62f - 2, -12.5f - w, up - .4f, -7.6f - w * .8f, up * .62f - 3, tip), TRI(13.3f + w, up * .62f - 2, 13 + w, up - .4f, 8 + w * .8f, up * .62f - 3, tip);
    TRI(-11.6f - w, -8, -11 - w, up + 6, -4.5f, -11.5f, HAS(BIG_EARS) ? PINK : CREAM), TRI(11.4f + w, -8, 11.4f + w, up + 6, 5.4f, -11.5f, HAS(BIG_EARS) ? PINK : CREAM);
    TRI(-15.4f, -1, -8, 11.6f, 4, 2, CREAM), TRI(15.4f, -1, 13.4f, 10.6f, 4, 2, CREAM);   // cheeks that end in a point
    oval(p->hx, p->hy, 15.4f, 12.6f, p->tilt, FUR, 1);
    OVAL(-5.4f, 5.4f, 8, 6, CREAM), OVAL(12, 5, 4.6f, 5.6f, CREAM), OVAL(4.4f, 7.4f, 7, 5.4f, CREAM);
    TRI(-2.4f, -6, 10.6f, -6, 4.4f, 6, FUR);                         // the fur runs down to the nose
    OVAL(4.4f, 4.6f, 2.8f, 2.1f, 0x2A1B22);
    smile(p, cs, sn, 4.4f, 6.4f, 3.4f, 0x2A1B22);
    eyes(p, cs, sn, -4, 11.2f, -1.4f);
}

static void rabbit_head(const pose_t *p, float cs, float sn) {
    float droop = p->ears < 0 ? 1.15f : p->ears < .9f ? .75f : 0, sway = .05f * sinf(D.t * 1.7f), perk = p->ears > 1.2f ? 1.1f : 1;
    for (int i = 1; i >= 0; i--) {                                   // the far ear first
        float x = i ? 6.2f : -4.6f, a = -PI / 2 + (i ? .10f : -.26f) - droop * (i ? .75f : 1) + (i ? -sway : sway), l = 23 * perk;
        float ex = x + l * cosf(a), ey = -9.5f + l * sinf(a);
        LIMB(x, -9.5f, 3.9f, ex, ey, 3.5f, i ? g_mix(FUR, FUR_FAR, .5f) : FUR);
        LIMB(x + 2.2f * cosf(a), -9.5f + 6 * sinf(a), 1.7f, x + (l - 1) * cosf(a), -9.5f + (l - 1) * sinf(a), 1.5f, PINK);
    }
    oval(p->hx, p->hy, 14.4f, 12.8f, p->tilt, FUR, 1);
    if (HAS(BLAZE)) TRI(1.4f, -12.6f, 6.4f, -12.6f, 11, 6, CREAM), TRI(1.4f, -12.6f, 11, 6, -3, 6, CREAM), OVAL(4, 7, 8.6f, 5.4f, CREAM);
    OVAL(1.4f, 6, 4.8f, 3.9f, CREAM), OVAL(6.6f, 6, 4.8f, 3.9f, CREAM);
    g_rrect(X(HX(4, 9.6f)) - 1.7f * D.s, Y(HY(4, 8.6f)), 3.4f * D.s, 3.2f * D.s, .8f * D.s, lit(0xffffff), 1);   // two teeth
    eyes(p, cs, sn, -4.6f, 11.4f, -1.4f);
    float sniff = p->eye > .15f && fmodf(D.t, 2.6f) < .5f ? .5f * sinf(D.t * 26) : 0;
    TRI(2.2f, 2.8f + sniff, 5.8f, 2.8f + sniff, 4, 5 + sniff, PINK);
    smile(p, cs, sn, 4, 4.8f, 2.8f, 0x2A1B22);
    whiskers(p, cs, sn, .4f);
}

static void head(const pose_t *p) {
    float cs = cosf(p->tilt), sn = sinf(p->tilt);
    (K == DOG ? dog_head : K == FOX ? fox_head : K == RABBIT ? rabbit_head : cat_head)(p, cs, sn);
}

static void tail(const pose_t *p, float t) {
    float x = p->hipx - 10 * (1 - .4f * p->thigh), y = p->hipy - 4 + 9 * p->thigh, a = p->ta;
    if (K == RABBIT) {
        g_circle(X(p->hipx - 13), Y(p->hipy + 2 + 5 * p->thigh), 6.2f * D.s, lit(CREAM), 1);
        return;
    }
    bool glad = p->eye < -.4f || p->tw > 1.6f;
    const int n = K == DOG ? 7 : 11;
    if (K == DOG && p->ta > 2) a = -2.4f, y -= 6 * p->thigh;          // a dog holds it up, and wags
    for (int i = 0; i < n; i++) {
        float u = i / (float)n, step = K == DOG ? 4.4f : 4.7f;
        a += (p->tc + p->tw * .38f * sinf(t * 2.1f - u * 3.2f)) * step / 32;
        if (K == DOG) a += (.55f * sinf(t * (glad ? 17 : 5) - u * 1.5f) * (glad ? 1 : .5f) - p->tc + .9f) * step / 32;
        float nx = x + step * cosf(a), ny = y + step * sinf(a);
        if (ny > -3.6f) ny = -3.6f;  // lies on the ground
        float w0 = 4.6f - u * 1.1f, w1 = 4.5f - u * 1.1f;
        if (K == DOG) w0 = 4.3f - u * 2.2f, w1 = 4.1f - u * 2.2f;
        if (K == FOX) w0 = 4 + 6 * sinf(PI * powf(u, .8f)) * (1 - .25f * u), w1 = 4 + 6 * sinf(PI * powf(u + .09f, .8f)) * (1 - .25f * u);
        uint32_t c = K == FOX ? (i >= n - 3 ? CREAM : FUR) : K == DOG ? (i >= n - 2 && !HAS(SPOTS) ? CREAM : FUR) :
                     HAS(POINTS) ? STRIPE : HAS(PATCHES) ? (i % 6 < 3 ? STRIPE : 0x3B3A46) : HAS(STRIPES) ? (i >= n - 2 ? CREAM : (i % 3 == 1) ? STRIPE : FUR) : i >= n - 2 ? CREAM : FUR;
        limb(x, y, w0, nx, ny, w1, c);
        x = nx, y = ny;
    }
}

// The others have the cat's bones, held their own way.
static pose_t suit(pose_t p, cat_act_t act, float phase, float *hop) {
    bool walks = act == CAT_WALK || act == CAT_RUN || act == CAT_HUNT;
    *hop = 0;
    if (K == DOG && !p.thigh) p.hx += 1.5f, p.hy += 1;
    if (K == FOX && act != CAT_SLEEP && act != CAT_PERK) p.ta = p.ta > 2 ? 2.9f : p.ta - .12f, p.tc *= .8f;
    if (K != RABBIT) return p;
    if (p.thigh > .9f && p.hy < -45) p.chy += 9, p.hy += 12, p.hx -= 1, p.hipy += 1.5f;   // sits lower, and rounder
    if (act == CAT_WASH) p.py[1] += 11, p.px[1] -= 1;
    if (walks || act == CAT_POUNCE || act == CAT_SLIDE || act == CAT_STRETCH || (act == CAT_SHAKE && p.hipy < -25)) {   // low, on big haunches
        float u = phase * (act == CAT_RUN ? 1.4f : 1.15f), h = walks && act != CAT_HUNT ? fabsf(sinf(u * PI)) : 0;
        if (act != CAT_SLIDE) p.hipx = -15, p.hipy = -19 - 3 * h, p.chx = 9 + 2 * h, p.chy = -20 - 2 * h, p.hx = 21 + 3 * h, p.hy = -39 - 2 * h;
        p.thigh = 1 - .35f * h;
        if (walks && act != CAT_HUNT) p.px[0] = -6 - 14 * h, p.px[2] = -2 - 14 * h, p.py[0] = p.py[2] = -5 * h, p.px[1] = 14 + 8 * h, p.px[3] = 18 + 8 * h, p.py[1] = p.py[3] = -7 * h;
        if (act == CAT_HUNT) p.px[0] = -6, p.px[2] = -2, p.py[0] = p.py[2] = 0, p.px[1] = 14, p.px[3] = 18, p.py[1] = p.py[3] = 0, p.hy = -34;
        if (act == CAT_POUNCE) p.px[0] = -30, p.px[2] = -26, p.px[1] = 24, p.px[3] = 28, p.hx = 25, p.hy = -41;
        p.ears = act == CAT_RUN || act == CAT_POUNCE ? .6f : p.ears;
        *hop = h * (act == CAT_RUN ? 17 : 9);
    }
    return p;
}
static void choose_coat(void) { K = g_prefs.pet & 3, F = &COATS[K][g_prefs.coat % COATS_N[K]]; }

static void draw(const pose_t *p, float x, float y, float s, float dir, float light, float t, float lift) {
    D.x = x, D.y = y, D.s = s, D.dir = dir, D.l = light, D.t = t;
    float sh = 1 - lift / 90;
    g_ellipse(x + dir * 4 * s, y + 1.5f, 36 * s * sh, 4.2f * s * sh, 0, 0x000000, .28f);
    D.y -= lift;
    bool curled = p->thigh > .5f;
    if (!curled) tail(p, t);
    leg(p->hipx + 3, p->hipy + 5, p->px[2], p->py[2], true, true, 4.4f);
    leg(p->chx + 3, p->chy + 6, p->px[3], p->py[3], false, true, 4.1f);
    float q = p->squash;
    limb(p->hipx, p->hipy, 14.2f * q, p->chx, p->chy, 13 * q, FUR);
    limb(p->chx + 2, p->chy - 2, 10.5f, p->hx - 3, p->hy + 5, 8.5f, FUR);
    // cream chest and belly, just inside the outline
    float bx = p->chx - p->hipx, by = p->chy - p->hipy, bl = sqrtf(bx * bx + by * by) + .01f, nx = -by / bl, ny = bx / bl;
    limb(p->hipx + bx * .25f + nx * 7.5f, p->hipy + by * .25f + ny * 7.5f, 4.6f, p->chx + nx * 6.5f, p->chy + ny * 6.5f, 5.4f, CREAM);
    limb(p->chx + nx * 6, p->chy + ny * 5.5f, 5.8f, p->hx + 1 + nx, p->hy + 11, 4.8f, CREAM);
    if (HAS(PATCHES)) {            // two big patches on the back
        limb(p->hipx - nx * 5, p->hipy - ny * 5, 8.8f * q, p->hipx + bx * .22f - nx * 6, p->hipy + by * .22f - ny * 6, 7.4f * q, STRIPE);
        limb(p->hipx + bx * .74f - nx * 6.5f, p->hipy + by * .74f - ny * 6.5f, 6 * q, p->chx - nx * 6, p->chy - ny * 6, 6.4f * q, K == CAT ? 0x3B3A46 : STRIPE);
    }
    for (int i = 0; i < 7 && HAS(SPOTS); i++) {
        static const float S[7][3] = {{-.12f, 5, 2.4f}, {.12f, -4, 2.9f}, {.34f, 6, 2.1f}, {.52f, -1, 2.6f}, {.72f, 6.5f, 2.3f}, {.9f, -3, 2.7f}, {.06f, 9.5f, 1.6f}};
        oval(p->hipx + bx * S[i][0] - nx * S[i][1], p->hipy + by * S[i][0] - ny * S[i][1], S[i][2], S[i][2] * .86f, i, STRIPE, 1);
    }
    for (int i = 0; i < 4 && HAS(STRIPES); i++) {  // stripes down the back
        float u = -.08f + i * .3f, sx = p->hipx + bx * u, sy = p->hipy + by * u, r = (13.9f - i * .3f) * q;
        limb(sx - nx * r * .97f, sy - ny * r * .97f, 1.7f, sx - nx * r * .42f + 1, sy - ny * r * .42f, .8f, STRIPE);
    }
    leg(p->hipx - 1, p->hipy + 5, p->px[0], p->py[0], true, false, 4.7f);
    if (p->thigh > .05f) {
        oval(p->hipx + 2, p->hipy + 3.2f, 13.5f * p->thigh, 13 * p->thigh, 0, FUR, 1);
        g_arc(X(p->hipx + 2), Y(p->hipy + 3.2f), 11.6f * s, 1.3f * s, dir > 0 ? .02f : .70f, dir > 0 ? .30f : .98f, lit(HAS(STRIPES) ? STRIPE : FUR_FAR), .6f * p->thigh);
    }
    leg(p->chx, p->chy + 7, p->px[1], p->py[1], false, false, 4.4f);
    if (curled) tail(p, t);
    if (F->collar) {               // across the neck, with a tag
        float ax = p->chx + 2, ay = p->chy - 2, ex = p->hx - 3 - ax, ey = p->hy + 5 - ay, el = sqrtf(ex * ex + ey * ey) + .01f, u = .62f, mx = ax + ex * u, my = ay + ey * u;
        float ox = -ey / el * 9.4f, oy = ex / el * 9.4f;
        limb(mx - ox, my - oy, 2, mx + ox, my + oy, 2, F->collar);
        g_circle(X(mx + ox * .95f + 1.5f), Y(my + oy * .95f + 3), 2.5f * s, lit(0xFFD45E), 1);
    }
    head(p);
}

// -- what it does ----------------------------------------------------------------
static void begin(cat_act_t a, float len) {
    C.act = a, C.act_t = 0, C.act_len = len;
}

static void go(float x, bool run) {
    C.target = x < C.left ? C.left : x > C.right ? C.right : x;
    C.dir = C.target >= C.x ? 1 : -1;
    begin(run ? CAT_RUN : CAT_WALK, 30);
}

// On a slope it doesn't get to choose. True while that lasts.
static bool carried(float dt) {
    foot_is_t was = C.foot.is, is = foot_step(&C.foot, &C.x, C.left, C.right, C.slope, C.shook, C.act == CAT_SLEEP, dt);
    C.shook = false;
    if (is == FOOT_FREE) {
        if (was != FOOT_FREE) begin(CAT_SIT, rnd(2, 4));
        return false;
    }
    if (C.fly) C.fly_t = 99;                                 // the butterfly leaves
    float v = C.foot.v, fast = fabsf(v);
    cat_act_t a = is == FOOT_SHAKE ? CAT_SHAKE : CAT_DIZZY;
    if (is == FOOT_WALK) {
        a = !v ? CAT_SIT : fast > (C.act == CAT_RUN ? 100 : 130) ? CAT_RUN : CAT_WALK;   // at the end it sits and waits
        if (v) C.dir = v < 0 ? -1 : 1, C.phase += fast * dt / (a == CAT_RUN ? 66 : 40);
    } else if (is == FOOT_SLIDE) {
        C.dir = C.slope < 0 ? 1 : -1;                        // looks uphill
        a = fast < 20 && (C.x <= C.left || C.x >= C.right) ? CAT_SIT : CAT_SLIDE;
    }
    if (a != C.act) begin(a, 1e6f);
    return true;
}

static void pick(float r) {   // 0..1: from restless to sleepy
    if (C.night) {
        if (C.act != CAT_SLEEP && r < .8f) begin(CAT_SLEEP, rnd(120, 400));
        else if (r < .9f) begin(CAT_STRETCH, 1.6f);
        else go(rnd(C.left, C.right), false);
        return;
    }
    if (C.act == CAT_SLEEP) begin(CAT_STRETCH, 1.6f);
    else if (r < .44f) {
        float x = rnd(C.left, C.right);
        if (fabsf(x - C.x) < 90) x = C.x < (C.left + C.right) / 2 ? C.right : C.left;
        go(x, false);
    } else if (r < .66f) begin(CAT_SIT, rnd(5, 14));
    else if (r < .80f) begin(CAT_WASH, rnd(4, 7));
    else if (r < .90f) {
        C.fly = true, C.fly_t = 0, C.fly_x = C.x < (C.left + C.right) / 2 ? C.x + rnd(110, 190) : C.x - rnd(110, 190);
        C.fly_y = 40;
        C.dir = C.fly_x > C.x ? 1 : -1;
        begin(CAT_HUNT, rnd(2.5f, 4));
    } else begin(CAT_SLEEP, rnd(20, 60));
}

static void choose(void) {
    if (C.act == CAT_PERK) begin(C.night ? CAT_ALERT : CAT_STRETCH, C.night ? 3 : 1.6f);
    else if (C.woken && !C.night) C.woken = false, pick(rnd(0, 1) < .65f ? 0 : .85f);     // now that it's up: a walk, or a hunt
    else C.woken = false, pick(rnd(0, 1));
}

void cat_wake(void) {
    bool nap = C.act == CAT_SLEEP || C.act == CAT_PERK, idle = C.act == CAT_SIT || C.act == CAT_WASH || C.act == CAT_STRETCH || C.act == CAT_ALERT;
    if ((!nap && !idle) || C.foot.is != FOOT_FREE) return;  // it's busy
    if (!nap && C.lift <= 0) C.vy = 78, C.lift = .1f;
    begin(nap ? CAT_PERK : CAT_ALERT, nap ? 1.7f : 2.4f), C.woken = true, C.hey = 0;
}

void cat_init(uint32_t seed) {
    memset(&C, 0, sizeof(C));
    C.rng = seed | 1, C.left = 60, C.right = GW - 60, C.x = 320, C.dir = C.face = 1, C.blink = 3;
    begin(CAT_SIT, 4), C.hey = 9;
    C.p = pose_for(CAT_SIT, 0, 0);
    for (int i = 0; i < 5; i++) C.heart[i].t = -1;
}
void cat_range(float l, float r) { C.left = l, C.right = r; }
void cat_night(bool n) { C.night = n; }
void cat_tilt(float slope, bool shook) { C.slope = slope, C.shook |= shook; }
float cat_x(void) { return C.x; }
cat_act_t cat_act(void) { return C.act; }
void cat_do(cat_act_t a, float s) {
    if (a == CAT_RUN) go(C.x < (C.left + C.right) / 2 ? C.right : C.left, true);
    else begin(a, s);
}

void cat_touch(float x, float y) {
    (void)y;
    if (fabsf(x - C.x) < 52) {
        begin(CAT_LOVE, 3.2f);
        for (int i = 0; i < 5; i++) C.heart[i].t = -.25f * i - .01f;
    } else go(x, true);
}

void cat_step(float dt) {
    if (dt > .2f) dt = .2f;
    if (C.act == CAT_ALERT && C.act_t < 1.2f && C.act_t + dt >= 1.2f) C.dir = -C.dir;      // and behind it?
    C.t += dt, C.act_t += dt, C.hey += dt;
    bool carry = carried(dt);
    float speed = carry ? 0 : C.act == CAT_WALK ? 34 : C.act == CAT_RUN ? 165 : C.act == CAT_HUNT ? 13 : C.act == CAT_POUNCE ? 190 : 0;
    if (speed) {
        C.x += C.dir * speed * dt;
        C.phase += speed * dt / (C.act == CAT_RUN ? 66 : C.act == CAT_HUNT ? 27 : 40);
        if ((C.act == CAT_WALK || C.act == CAT_RUN) && (C.target - C.x) * C.dir <= 0) begin(CAT_SIT, C.act == CAT_RUN ? 3 : rnd(1.5f, 6));
    }
    if (C.x < C.left) C.x = C.left;
    if (C.x > C.right) C.x = C.right;
    if (C.act == CAT_POUNCE || C.lift > 0) {
        C.lift += C.vy * dt, C.vy -= 420 * dt;
        if (C.lift <= 0) {
            C.lift = C.vy = 0;
            if (C.act == CAT_POUNCE) begin(CAT_SIT, 4);
        }
    }
    if (!carry && C.act_t > C.act_len) {
        if (C.act == CAT_HUNT) {
            begin(CAT_POUNCE, 3);
            C.vy = 150, C.lift = .1f;
        } else choose();
    }
    C.face += (C.dir - C.face) * (1 - expf(-dt * 14));
    if (C.fly) {
        C.fly_t += dt;
        if (C.act == CAT_POUNCE || C.fly_t > 6) C.fly_y += 70 * dt, C.fly_x += C.dir * 40 * dt;
        if (C.fly_y > 190) C.fly = false;
    }
    C.blink -= dt;
    if (C.blink < -.16f) C.blink = rnd(2, 6);
    for (int i = 0; i < 5; i++) {
        if (C.heart[i].t <= -1) continue;
        bool wait = C.heart[i].t < 0;
        if (wait && C.heart[i].t + dt >= 0) C.heart[i].x = C.x + C.dir * 14 + rnd(-20, 20), C.heart[i].y = 74;
        C.heart[i].t += dt;
        if (C.heart[i].t > 1.5f) C.heart[i].t = -1;
    }
    choose_coat();
    pose_t want = suit(pose_for(C.act, C.t, C.phase), C.act, C.phase, &C.hop);
    float k = 1 - expf(-dt * (speed > 20 || carry || C.hey < 1 ? 22 : 8));
    for (size_t i = 0; i < sizeof(want.v) / sizeof(float); i++) C.p.v[i] += (want.v[i] - C.p.v[i]) * k;
}

static void heart(float x, float y, float s, float a) {
    g_circle(x - s * .48f, y, s * .55f, 0xff6f8b, a);
    g_circle(x + s * .48f, y, s * .55f, 0xff6f8b, a);
    g_tri(x - s * .98f, y + s * .22f, x + s * .98f, y + s * .22f, x, y + s * 1.25f, 0xff6f8b, a);
}

static void star(float x, float y, float r) {
    for (int i = 0; i < 4; i++) g_limb(x, y, r * .3f, x + r * cosf(i * PI / 2), y + r * sinf(i * PI / 2), r * .08f, 0xffd75e, 1);
}

void cat_draw(float gy, float s, float light) {
    pose_t p = C.p;
    if (p.eye > .5f && p.eye < 1.2f && C.blink < 0) p.eye = .2f;
    float dir = C.face >= 0 ? 1 : -1, k = dir * C.foot.lean;
    p.hipx += k * p.hipy, p.chx += k * p.chy, p.hx += k * p.hy, p.tilt -= k;  // it stands upright on the real ground
    D.wide = 1 - .22f * C.foot.bump;
    choose_coat();
    draw(&p, C.x, gy, s, dir, light, C.t, C.lift + C.hop * s);
    if (C.act == CAT_LOVE && g_prefs.name[0]) {               // its name, while you stroke it
        float a = ease(C.act_t * 3) * ease((C.act_len - C.act_t) * 3), w = g_text_w(F_BOLD, 13, g_prefs.name) + 20;
        g_rrect(C.x + dir * 10 * s - w / 2, gy - 108 * s - 6 * a, w, 21, 10.5f, 0x060a18, .42f * a);
        g_text(F_BOLD, 13, C.x + dir * 10 * s, gy - 108 * s - 6 * a + 15, A_MID, 0xffffff, a, g_prefs.name, 0);
    }
    if (C.act == CAT_SLIDE)                                   // what its claws leave behind
        for (int i = 0; i < 3; i++) g_limb(C.x + dir * 45 * s, gy - 2.5f + 2 * i, .8f, C.x + dir * (47 * s + fminf(46, fabsf(C.foot.v) * .11f)), gy - 2.5f + 2 * i, .2f, 0xffffff, .42f);
    if (C.act == CAT_DIZZY)
        for (int i = 0; i < 3; i++) {
            float q = C.t * 4.2f + i * TAU / 3;
            star(C.x + dir * p.hx * s + 22 * s * cosf(q), gy + (p.hy - 25) * s + 5 * s * sinf(q), (4.6f + sinf(q)) * s);
        }
    if (C.hey < 1.1f) {                                       // !
        float up = ease(C.hey / .14f), a = 1 - ease((C.hey - .75f) / .35f), x = C.x + dir * (p.hx + 21) * s, y = gy - C.lift + (p.hy - 14 - 7 * up) * s;
        g_limb(x, y - 15 * s * up, 2.7f * s, x, y - 5.5f * s, 1.6f * s, 0xffd75e, a), g_circle(x, y, 2.1f * s, 0xffd75e, a);
    }
    if (C.act == CAT_SLEEP && C.act_t > 2)
        for (int i = 0; i < 3; i++) {
            float u = fmodf(C.t * .35f + i / 3.0f, 1);
            g_text(F_BOLD, 9 + 7 * u, C.x + dir * (34 + 14 * u) * s, gy - (24 + 34 * u) * s, A_MID, 0xffffff, .75f * sinf(u * PI), "z", 0);
        }
    for (int i = 0; i < 5; i++)
        if (C.heart[i].t >= 0) heart(C.heart[i].x, gy - C.heart[i].y * s - 26 * C.heart[i].t, 5.5f, 1 - C.heart[i].t / 1.5f);
    if (C.fly) {
        float fx = C.fly_x + 12 * sinf(C.t * 2.3f), fy = gy - C.fly_y * s - 8 * sinf(C.t * 3.7f), w = 2 + 4.5f * fabsf(sinf(C.t * 13));
        g_ellipse(fx - w * .8f, fy - 1, w, 5.2f, -.3f, 0x9fd8ff, .95f);
        g_ellipse(fx + w * .8f, fy - 1, w, 5.2f, .3f, 0x9fd8ff, .95f);
        g_limb(fx, fy - 4, 1, fx, fy + 4, .8f, 0x26324a, 1);
    }
}

void cat_draw_asleep(float x, float gy, float s, float up, float t, float light) {
    choose_coat();
    pose_t p = pose_for(CAT_SLEEP, t, t), q = pose_for(CAT_PERK, t, t);
    q.eye = fmodf(t, 1.9f) < .13f ? .1f : .85f;               // still sleepy
    for (size_t i = 0; i < sizeof(p.v) / sizeof(float); i++) p.v[i] += (q.v[i] - p.v[i]) * up;
    D.wide = 1;
    draw(&p, x, gy, s, 1, light, t, 0);
}

void cat_draw_at(float x, float gy, float s, cat_act_t act, float t, bool left, float light) {
    float hop;
    choose_coat();
    pose_t p = suit(pose_for(act, t, t), act, t, &hop);
    D.wide = 1;
    draw(&p, x, gy, s, left ? -1 : 1, light, t, act == CAT_POUNCE ? 18 * s : hop * s);
}
