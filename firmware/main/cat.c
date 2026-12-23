#include "cat.h"

#include <math.h>
#include <string.h>
#include "gfx.h"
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
    float slope, hey;                            // hey: seconds since something startled it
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

#define FUR 0xF2A154
#define FUR_FAR 0xCF7F3A
#define STRIPE 0xD07C34
#define CREAM 0xFFEAD0
#define PINK 0xF59A94
#define INK 0x2A1B22

// thigh and shin with the knee where the bones say it should be
static void leg(float hx, float hy, float px, float py, bool back, uint32_t c, float r) {
    float a = 15.5f, b = 15.5f, dx = px - hx, dy = (py - 4) - hy, d = sqrtf(dx * dx + dy * dy);
    if (d > a + b - .2f) d = a + b - .2f;
    if (d < 3) d = 3;
    float base = atan2f(dy, dx), bend = acosf((a * a + d * d - b * b) / (2 * a * d));
    float k = base + (back ? -bend : bend) * (back ? 1 : .55f);
    float kx = hx + a * cosf(k), ky = hy + a * sinf(k);
    limb(hx, hy, r * 1.35f, kx, ky, r, c);
    limb(kx, ky, r, px, py - 4, r * .78f, c);
    limb(px - .5f, py - 3.6f, 3.7f, px + 3.4f, py - 3.2f, 3.3f, c);
}

static void head(const pose_t *p) {
    float cs = cosf(p->tilt), sn = sinf(p->tilt);
#define HX(a, b) (p->hx + (a) * cs - (b) * sn)
#define HY(a, b) (p->hy + (a) * sn + (b) * cs)
#define TRI(a, b, c, d, e, f, col) g_tri(X(HX(a, b)), Y(HY(a, b)), X(HX(c, d)), Y(HY(c, d)), X(HX(e, f)), Y(HY(e, f)), lit(col), 1)
    float up = -21.5f * (.7f + .3f * p->ears);
    TRI(-13.2f, -4, -10.5f, up, -1.5f, -11.5f, FUR);
    TRI(12.8f, -4, 11, up, 2.5f, -11.5f, FUR);
    TRI(-10.8f, -8, -9.3f, up + 4.5f, -4, -11, PINK);
    TRI(11, -8, 9.8f, up + 4.5f, 5, -11, PINK);
    oval(p->hx, p->hy, 15.8f, 13.4f, p->tilt, FUR, 1);
    for (int i = -1; i < 2; i++)  // the tabby M
        limb(HX(1.2f + i * 4.2f, -12), HY(1.2f + i * 4.2f, -12), 1.1f, HX(1.2f + i * 3.4f, -7.8f), HY(1.2f + i * 3.4f, -7.8f), .7f, STRIPE);
    limb(HX(-14.4f, 1), HY(-14.4f, 1), 1, HX(-10.4f, 1.6f), HY(-10.4f, 1.6f), .6f, STRIPE);
    oval(HX(1.2f, 6.2f), HY(1.2f, 6.2f), 5, 4, p->tilt, CREAM, 1);
    oval(HX(6.6f, 6.2f), HY(6.6f, 6.2f), 5, 4, p->tilt, CREAM, 1);
    static const float EX[2] = {-3.4f, 10.2f};
    for (int i = 0; i < 2; i++) {
        float ex = EX[i], ey = -.6f;
        if (p->eye > 1.7f) {               // everything goes round
            float cx = X(HX(ex, ey)), cy = Y(HY(ex, ey)), q = D.t * 1.3f - floorf(D.t * 1.3f);
            g_circle(cx, cy, 5.2f * D.s, lit(0xffffff), 1);
            g_arc(cx, cy, 3.5f * D.s, 1.3f * D.s, q, q + .78f, lit(INK), 1), g_circle(cx, cy, 1.2f * D.s, lit(INK), 1);
        } else if (p->eye > .15f) {
            float o = p->eye;
            oval(HX(ex, ey), HY(ex, ey), 2.9f, 3.5f * o, p->tilt, INK, 1);
            if (o > .6f) g_circle(X(HX(ex, ey)) + 1.0f * D.s, Y(HY(ex, ey)) - 1.3f * D.s, 1.05f * D.s, 0xffffff, .95f);
        } else {
            float bow = p->eye < -.4f ? -2.4f : 1.5f;  // happy arcs up, asleep arcs down
            limb(HX(ex - 3, ey + 1), HY(ex - 3, ey + 1), .75f, HX(ex, ey + 1 + bow), HY(ex, ey + 1 + bow), .75f, INK);
            limb(HX(ex, ey + 1 + bow), HY(ex, ey + 1 + bow), .75f, HX(ex + 3, ey + 1), HY(ex + 3, ey + 1), .75f, INK);
        }
    }
    if (p->eye < -.4f) {
        oval(HX(-6.8f, 4.6f), HY(-6.8f, 4.6f), 2.6f, 1.5f, 0, PINK, .7f);
        oval(HX(13, 4.6f), HY(13, 4.6f), 2.2f, 1.5f, 0, PINK, .7f);
    }
    TRI(2, 3, 5.8f, 3, 3.9f, 5.5f, PINK);
    limb(HX(3.9f, 5.3f), HY(3.9f, 5.3f), .45f, HX(3.9f, 7.2f), HY(3.9f, 7.2f), .45f, INK);
    limb(HX(3.9f, 7.2f), HY(3.9f, 7.2f), .5f, HX(1.6f, 8.2f), HY(1.6f, 8.2f), .45f, INK);
    limb(HX(3.9f, 7.2f), HY(3.9f, 7.2f), .5f, HX(6.2f, 8.2f), HY(6.2f, 8.2f), .45f, INK);
    for (int i = 0; i < 2; i++) {
        float w = i ? 1.6f : -1.2f;
        g_limb(X(HX(-4, 5.6f + w)), Y(HY(-4, 5.6f + w)), .4f, X(HX(-15.5f, 4.4f + 2.4f * w)), Y(HY(-15.5f, 4.4f + 2.4f * w)), .3f, 0xffffff, .55f);
        g_limb(X(HX(11, 5.6f + w)), Y(HY(11, 5.6f + w)), .4f, X(HX(21, 4.4f + 2.4f * w)), Y(HY(21, 4.4f + 2.4f * w)), .3f, 0xffffff, .55f);
    }
}

static void tail(const pose_t *p, float t) {
    float x = p->hipx - 10 * (1 - .4f * p->thigh), y = p->hipy - 4 + 9 * p->thigh, a = p->ta;
    const int n = 11;
    for (int i = 0; i < n; i++) {
        float u = i / (float)n, step = 4.7f;
        a += (p->tc + p->tw * .38f * sinf(t * 2.1f - u * 3.2f)) * step / 32;
        float nx = x + step * cosf(a), ny = y + step * sinf(a);
        if (ny > -3.6f) ny = -3.6f;  // lies on the ground
        limb(x, y, 4.6f - u * 1.1f, nx, ny, 4.5f - u * 1.1f, i >= n - 2 ? CREAM : (i % 3 == 1) ? STRIPE : FUR);
        x = nx, y = ny;
    }
}

static void draw(const pose_t *p, float x, float y, float s, float dir, float light, float t, float lift) {
    D.x = x, D.y = y, D.s = s, D.dir = dir, D.l = light, D.t = t;
    float sh = 1 - lift / 90;
    g_ellipse(x + dir * 4 * s, y + 1.5f, 36 * s * sh, 4.2f * s * sh, 0, 0x000000, .28f);
    D.y -= lift;
    bool curled = p->thigh > .5f;
    if (!curled) tail(p, t);
    leg(p->hipx + 3, p->hipy + 5, p->px[2], p->py[2], true, FUR_FAR, 4.4f);
    leg(p->chx + 3, p->chy + 6, p->px[3], p->py[3], false, FUR_FAR, 4.1f);
    float q = p->squash;
    limb(p->hipx, p->hipy, 14.2f * q, p->chx, p->chy, 13 * q, FUR);
    limb(p->chx + 2, p->chy - 2, 10.5f, p->hx - 3, p->hy + 5, 8.5f, FUR);
    // cream chest and belly, just inside the outline
    float bx = p->chx - p->hipx, by = p->chy - p->hipy, bl = sqrtf(bx * bx + by * by) + .01f, nx = -by / bl, ny = bx / bl;
    limb(p->hipx + bx * .25f + nx * 7.5f, p->hipy + by * .25f + ny * 7.5f, 4.6f, p->chx + nx * 6.5f, p->chy + ny * 6.5f, 5.4f, CREAM);
    limb(p->chx + nx * 6, p->chy + ny * 5.5f, 5.8f, p->hx + 1 + nx, p->hy + 11, 4.8f, CREAM);
    for (int i = 0; i < 4; i++) {  // stripes down the back
        float u = -.08f + i * .3f, sx = p->hipx + bx * u, sy = p->hipy + by * u, r = (13.9f - i * .3f) * q;
        limb(sx - nx * r * .97f, sy - ny * r * .97f, 1.7f, sx - nx * r * .42f + 1, sy - ny * r * .42f, .8f, STRIPE);
    }
    leg(p->hipx - 1, p->hipy + 5, p->px[0], p->py[0], true, FUR, 4.7f);
    if (p->thigh > .05f) {
        oval(p->hipx + 2, p->hipy + 3.2f, 13.5f * p->thigh, 13 * p->thigh, 0, FUR, 1);
        g_arc(X(p->hipx + 2), Y(p->hipy + 3.2f), 11.6f * s, 1.3f * s, dir > 0 ? .02f : .70f, dir > 0 ? .30f : .98f, lit(STRIPE), .6f * p->thigh);
    }
    leg(p->chx, p->chy + 7, p->px[1], p->py[1], false, FUR, 4.4f);
    if (curled) tail(p, t);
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
    pose_t want = pose_for(C.act, C.t, C.phase);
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
    draw(&p, C.x, gy, s, dir, light, C.t, C.lift);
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
    pose_t p = pose_for(CAT_SLEEP, t, t), q = pose_for(CAT_PERK, t, t);
    q.eye = fmodf(t, 1.9f) < .13f ? .1f : .85f;               // still sleepy
    for (size_t i = 0; i < sizeof(p.v) / sizeof(float); i++) p.v[i] += (q.v[i] - p.v[i]) * up;
    D.wide = 1;
    draw(&p, x, gy, s, 1, light, t, 0);
}

void cat_draw_at(float x, float gy, float s, cat_act_t act, float t, bool left, float light) {
    pose_t p = pose_for(act, t, t);
    D.wide = 1;
    draw(&p, x, gy, s, left ? -1 : 1, light, t, act == CAT_POUNCE ? 18 * s : 0);
}
