#include "critter.h"

#include <math.h>
#include <string.h>
#include "gfx.h"
#include "tilt.h"

#define PI 3.14159265f
#define BODY 0xD97757
#define SHADE 0xB65D41
#define TOP 0xE89273
#define INK 0x2A1512

// It is built from blocks. Sizes are in its own units: 14 wide, 9.5 tall, on legs of 3.
typedef union {
    struct {
        float lift, sx, sy, lean;       // off the ground; stretched; leaning over (units at the top)
        float ex, ey, eye, brow;        // where it looks; eyes 1 open, 0 shut, -1 happy, 2 spinning
        float al, ar;                   // arms: 0 out to the side, 1 straight up, -1 down
        float leg[4];                   // how far each foot is off the ground
        float fwd[4];                   // and how far forward
        float tuck;                     // legs folded away (lying down)
    };
    float v[19];
} pose_t;

static struct {
    float x, dir, face, t, act_t, act_len, target, phase, blink, vy, lift, look, look_t, jx;
    critter_act_t act, job;
    bool work, night, music, there, shook, carry;
    float slope, hang;               // hang: 1 = holding on to its laptop
    foot_t foot;
    pose_t p;
    uint32_t rng;
    struct { float x, y, t; } heart[5];
    struct { float x, y, t; bool on; } fly;
} C;
#define LEFT 40.0f
#define RIGHT (GW - 40.0f)

static float rnd(float a, float b) {
    C.rng = C.rng * 1664525u + 1013904223u;
    return a + (b - a) * ((C.rng >> 8) & 0xffff) / 65535.0f;
}

static pose_t pose_for(critter_act_t act, float t, float phase) {
    pose_t p = {.sx = 1, .sy = 1, .eye = 1, .al = 0, .ar = 0};
    float s = sinf(t * 2.2f);
    p.sy = 1 + .012f * s, p.sx = 1 - .008f * s;   // breathing
    switch (act) {
        case CR_WALK:
        case CR_RUN: {
            bool run = act == CR_RUN;
            for (int i = 0; i < 4; i++) {
                float a = (phase + (i & 1 ? .5f : 0) + (i > 1 ? .06f : 0)) * 2 * PI;
                p.leg[i] = fmaxf(0, sinf(a)) * (run ? 1.5f : 1.0f), p.fwd[i] = -cosf(a) * (run ? 1.3f : .8f);
            }
            p.lift = fabsf(sinf(phase * 2 * PI)) * (run ? 1.1f : .45f);
            p.lean = run ? 1.2f : .35f, p.ex = 1;
            p.al = run ? .3f * sinf(phase * 2 * PI) : 0, p.ar = -p.al;
            break;
        }
        case CR_HOP: p.eye = -1, p.al = p.ar = .8f + .2f * sinf(t * 14); break;
        case CR_NAP: p.tuck = 1, p.sy = .86f + .025f * sinf(t * 1.4f), p.sx = 1.06f - .012f * sinf(t * 1.4f), p.eye = 0, p.al = p.ar = -1; break;
        case CR_DANCE: {
            float b = sinf(t * 6.2f);
            p.lean = 1.5f * b, p.sy = 1 - .07f * fabsf(b), p.sx = 1 + .05f * fabsf(b), p.al = .5f + .5f * b, p.ar = .5f - .5f * b, p.eye = fmodf(t, 5) < 2.4f ? -1 : 1;
            p.leg[b > 0 ? 0 : 1] = p.leg[b > 0 ? 2 : 3] = fabsf(b) * .9f;
            break;
        }
        case CR_CHASE: p.ey = -1, p.ex = .6f, p.al = p.ar = .25f + .2f * sinf(t * 9); break;
        case CR_WAVE: p.ar = .75f + .3f * sinf(t * 9), p.eye = fmodf(t, 4) < 2.8f ? -1 : 1; break;
        case CR_TYPE: p.al = .1f + .3f * sinf(t * 15), p.ar = .1f + .3f * sinf(t * 15 + 2.4f), p.ex = .9f * sinf(t * 1.3f), p.ey = .15f, p.lift = 1.3f; break;
        case CR_CALL: p.al = .7f + .35f * sinf(t * 11), p.ar = .7f + .35f * sinf(t * 11 + 1.2f), p.lift = 1 + 3.2f * fabsf(sinf(t * 4.6f)), p.brow = 1;
            p.sy = 1.05f - .13f * powf(1 - fabsf(sinf(t * 4.6f)), 3); break;
        case CR_PARTY: p.al = p.ar = .9f + .15f * sinf(t * 10), p.eye = -1, p.lift = 1 + 2.4f * fabsf(sinf(t * 5)), p.lean = 1.1f * sinf(t * 5); break;
        case CR_SAD: p.al = p.ar = -.9f, p.ey = .3f, p.sy = .96f, p.lift = .9f, p.lean = -.5f; break;
        case CR_SLIDE: p.tuck = .7f, p.al = p.ar = .95f + .15f * sinf(t * 17), p.eye = -1, p.lean = .35f * sinf(t * 11); break;   // wheee
        case CR_SHAKE: p.lean = 1.9f * sinf(t * 38), p.eye = 0, p.al = .45f * sinf(t * 38 - 1), p.ar = -p.al, p.sx = 1 + .03f * sinf(t * 38 - 1); break;
        case CR_DIZZY: p.lean = 1.5f * sinf(t * 4.6f), p.eye = 2, p.al = -.35f + .25f * sinf(t * 4.6f), p.ar = -.35f - .25f * sinf(t * 4.6f), p.sy = .95f; break;
        case CR_HOLD: p.lean = .22f * sinf(t * 37), p.eye = 1.35f, p.brow = 1, p.lift = 1.3f, p.al = p.ar = .15f; break;
        case CR_PERK: p.eye = 1.35f, p.brow = 1, p.sy = 1.07f, p.sx = .96f, p.al = p.ar = .3f, p.ex = sinf(t * 4.5f), p.ey = -.3f; break;
        case CR_LOOK: break;
    }
    return p;
}

// -- drawing ----------------------------------------------------------------------
static struct { float x, y, u, dir, bright; uint32_t light; float w, h, base, lean, t; } D;
static uint32_t tone(uint32_t c) {
    c = g_mix(0x0b0a14, c, D.bright);
    return D.light ? g_mix(c, D.light, .13f) : c;
}
// a block of the body, sheared with it. x and y in units; y up from the feet
static void block(float x0, float y0, float x1, float y1, float round, uint32_t c, float a) {
    float px0 = x0 * D.w, px1 = x1 * D.w, top = D.y - D.base - y1 * D.h, bot = D.y - D.base - y0 * D.h, r = round * D.u;
    for (int y = (int)roundf(top); y < (int)roundf(bot); y++) {
        float up = (D.y - D.base - y - .5f) / D.h, k = D.lean * D.u * up / 9.5f, in = 0, e = fminf(y + .5f - top, bot - y - .5f);
        if (e < r) in = r - sqrtf(fmaxf(0, r * r - (r - e) * (r - e)));
        float a0 = D.x + D.dir * (px0 + in + k), a1 = D.x + D.dir * (px1 - in + k), l = fminf(a0, a1), w = fabsf(a1 - a0);
        int i0 = (int)ceilf(l), i1 = (int)floorf(l + w);
        if (i1 < i0) continue;
        g_rect(i0, y, i1 - i0, 1, c, a);              // whole pixels, then the two soft ends
        g_rect(i0 - 1, y, 1, 1, c, a * (i0 - l)), g_rect(i1, y, 1, 1, c, a * (l + w - i1));
    }
}

static void body(const pose_t *p) {
    const float legh = 3.0f * (1 - p->tuck);
    static const float LX[4] = {-4.2f, 3.0f, -1.9f, 5.3f};
    D.w = D.u * p->sx, D.h = D.u * p->sy, D.lean = p->lean;
    float air = p->lift * D.u;
    g_ellipse(D.x, D.y + 1, 8.6f * D.u * (1 - fminf(.45f, p->lift / 22)), 1.25f * D.u, 0, 0x000000, .34f);
    // legs: the far pair is darker
    for (int k = 0; k < 4 && legh > .2f; k++) {
        int i = k ^ 2;
        float lx = LX[i] + p->fwd[i] * .8f, bottom = air + p->leg[i] * D.u;
        D.base = bottom;
        D.lean = 0;
        block(lx - .95f, 0, lx + .95f, legh + .8f - p->leg[i] * .6f, .15f, tone(i > 1 ? 0x9A4B34 : SHADE), 1);
    }
    D.lean = p->lean, D.base = air + legh * D.u;
    // arms
    for (int i = 0; i < 2; i++) {
        float a = i ? p->ar : p->al, side = i ? 1 : -1, y = 4.2f + 3.6f * fmaxf(a, 0) + 1.6f * fminf(a, 0), len = 2.3f - .6f * fabsf(a), tall = 1.9f + 2.4f * fmaxf(a, 0);
        float x0 = side * 6.6f, x1 = side * (7 + len);
        block(fminf(x0, x1), y - .95f, fmaxf(x0, x1), y - .95f + tall, .35f, tone(BODY), 1);
    }
    block(-7, 0, 7, 9.5f, .9f, tone(BODY), 1);
    block(-7, 0, 7, 1.5f, .9f, tone(SHADE), .55f);
    block(-6.2f, 8.55f, 6.2f, 9.2f, .3f, tone(TOP), .8f);
    // eyes
    float lx = p->ex * 1.1f, ly = -p->ey * .9f;
    for (int i = -1; i < 2; i += 2) {
        float ex = i * 3.3f + lx, ey = 5.3f + ly;
        if (p->eye > 1.7f) {            // everything goes round
            float k = D.lean * D.u * ey / 9.5f, q = D.t * 1.3f - floorf(D.t * 1.3f), cx = D.x + D.dir * (ex * D.w + k), cy = D.y - D.base - ey * D.h;
            g_circle(cx, cy, 1.85f * D.u, tone(0xffffff), 1);
            g_arc(cx, cy, 1.2f * D.u, .42f * D.u, q, q + .78f, INK, 1), g_circle(cx, cy, .4f * D.u, INK, 1);
        } else if (p->eye > .15f) {
            float h = 1.45f * p->eye * (1 + .15f * p->brow);
            block(ex - .72f, ey - h, ex + .72f, ey + h, .3f, INK, 1);
            if (p->eye > .7f) block(ex - .1f, ey + h * .25f, ex + .45f, ey + h * .7f, .1f, 0xffffff, .9f * D.bright);
        } else {
            float b = p->eye < -.3f ? .95f : -.55f, k = D.lean * D.u * ey / 9.5f, r = .32f * D.u;
#define EX(q) (D.x + D.dir * ((ex + (q)) * D.w + k))
#define EY(q) (D.y - D.base - (ey + (q)) * D.h)
            g_limb(EX(-1.15f), EY(-.4f), r, EX(0), EY(-.4f + b), r, INK, 1), g_limb(EX(0), EY(-.4f + b), r, EX(1.15f), EY(-.4f), r, INK, 1);
        }
    }
}

void critter_spark(float x, float y, float r, float turn, uint32_t c, float a) {
    for (int i = 0; i < 8; i++) {
        float k = turn + i * PI / 4, l = i & 1 ? .72f : 1;
        g_limb(x + cosf(k) * r * .12f, y + sinf(k) * r * .12f, r * .13f, x + cosf(k) * r * l, y + sinf(k) * r * l, r * .085f, c, a);
    }
}

static void place(float x, float y, float u, float dir, float bright, uint32_t light) {
    D.x = x, D.y = y, D.u = u, D.dir = dir, D.bright = bright, D.light = light;
}

static void zzz(float x, float y, float u, float dir, float t) {
    for (int i = 0; i < 3; i++) {
        float k = fmodf(t * .3f + i / 3.0f, 1);
        g_text(F_BOLD, (2.2f + 2 * k) * u, x + dir * (8 + 3.5f * k) * u, y - (9.5f + 9 * k) * u, A_MID, 0xffffff, .7f * sinf(k * PI), "z", 0);
    }
}

void critter_draw(float gy, float u, uint32_t light) {
    pose_t p = C.p;
    if (p.eye > .5f && p.eye < 1.2f && C.blink < 0) p.eye = .16f;
    p.lift += C.lift / u;
    // It stands upright on the real ground; when it holds on to its laptop it hangs down the slope.
    float dir = C.face >= 0 ? 1 : -1, tip = C.foot.lean, x = C.x + 40 * tip * C.hang;
    p.lean += dir * 9.5f * tip * (2 * C.hang - 1);
    p.sx *= 1 - .2f * C.foot.bump, p.sy *= 1 + .12f * C.foot.bump;
    place(x, gy, u, dir, 1, light), D.t = C.t;
    body(&p);
    if (C.act == CR_DIZZY)
        for (int i = 0; i < 3; i++) {
            float q = C.t * 4.2f + i * 2 * PI / 3;
            critter_spark(x + 8 * u * cosf(q), gy - 16.5f * u + 1.6f * u * sinf(q), (1.5f + .3f * sinf(q)) * u, C.t * 3, 0xffd75e, 1);
        }
    if (C.act == CR_NAP && C.act_t > 2) zzz(C.x, gy, u, C.dir, C.t);
    for (int i = 0; i < 5; i++)
        if (C.heart[i].t >= 0) critter_spark(C.heart[i].x, gy - 13 * u - C.heart[i].y - 30 * C.heart[i].t, 7, C.t * 2 + i, 0xffc9a8, 1 - C.heart[i].t / 1.4f);
    if (C.fly.on) {
        float fx = C.fly.x + 10 * sinf(C.t * 1.9f), fy = gy - C.fly.y - 7 * sinf(C.t * 3.1f);
        g_glow(fx, fy, 26, 0xffb27a, .4f), critter_spark(fx, fy, 9, C.t * 2.4f, 0xffd9bd, 1);
    }
}

void critter_draw_at(float x, float gy, float u, critter_act_t act, float t, bool left, float bright) {
    pose_t p = pose_for(act, t, t);
    place(x, gy, u, left ? -1 : 1, bright, 0), D.t = t;
    body(&p);
    if (act == CR_NAP) zzz(x, gy, u, left ? -1 : 1, t);
}

// -- what it does ------------------------------------------------------------------
static void begin(critter_act_t a, float len) { C.act = a, C.act_t = 0, C.act_len = len; }
static void go(float x, bool run) {
    C.target = x < LEFT ? LEFT : x > RIGHT ? RIGHT : x;
    C.dir = C.target >= C.x ? 1 : -1;
    begin(run ? CR_RUN : CR_WALK, 30);
}
static void choose(void) {
    float r = rnd(0, 1);
    if (C.work) {
        if (fabsf(C.x - C.jx) > 3) go(C.jx, true), C.target = C.jx;
        else C.x = C.jx, C.dir = 1, C.there = true, begin(C.job, 1e6f);
        return;
    }
    if (C.night) {
        begin(CR_NAP, rnd(60, 200));
        return;
    }
    if (C.act == CR_NAP) begin(CR_LOOK, 3);
    else if (C.music && r < .6f) begin(CR_DANCE, rnd(8, 16));
    else if (r < .42f) {
        float x = rnd(LEFT, RIGHT);
        if (fabsf(x - C.x) < 90) x = C.x < GW / 2 ? RIGHT - 30 : LEFT + 30;
        go(x, false);
    } else if (r < .66f) begin(CR_LOOK, rnd(4, 9));
    else if (r < .84f) {
        C.fly.on = true, C.fly.t = 0, C.fly.x = fminf(C.x + (C.x < GW / 2 ? 1 : -1) * rnd(110, 200), 425), C.fly.y = 88;  // left of the clock and the limits
        C.dir = C.fly.x > C.x ? 1 : -1;
        begin(CR_CHASE, rnd(1.5f, 3));
    } else if (r < .92f) begin(CR_WAVE, 3);
    else begin(CR_NAP, rnd(20, 50));
}

// On a slope it doesn't get to choose. True while that lasts.
static bool carried(float dt) {
    bool holds = C.work && C.there && C.job != CR_NAP;       // at its laptop it stays put, and holds on when it gets steep
    float x = C.x;
    foot_is_t is = foot_step(&C.foot, holds ? &x : &C.x, LEFT, RIGHT, C.slope, C.shook, C.act == CR_NAP, dt);
    C.shook = false;
    if (holds) C.foot.v = 0;
    if (is == FOOT_FREE || (holds && is == FOOT_WALK)) {
        if (!C.carry) return false;
        C.carry = false;
        if (holds) begin(C.job, 1e6f);
        else begin(CR_LOOK, C.work ? 0 : 2);                 // then back to work
        return false;
    }
    C.carry = true, C.fly.on = false;
    float v = C.foot.v, fast = fabsf(v);
    critter_act_t a = is == FOOT_SHAKE ? CR_SHAKE : CR_DIZZY;
    if (is == FOOT_WALK) {
        a = !v ? CR_LOOK : fast > (C.act == CR_RUN ? 105 : 135) ? CR_RUN : CR_WALK;
        if (v) C.dir = v < 0 ? -1 : 1, C.phase += fast * dt / (a == CR_RUN ? 48 : 30);
    } else if (is == FOOT_SLIDE) {
        a = holds ? CR_HOLD : fast < 20 && (C.x <= LEFT || C.x >= RIGHT) ? CR_LOOK : CR_SLIDE;
        if (!holds) C.dir = C.slope < 0 ? -1 : 1;
    }
    if (a != C.act) begin(a, 1e6f);
    return true;
}

void critter_wake(void) {
    bool idle = C.act == CR_NAP || C.act == CR_LOOK || C.act == CR_PERK;
    if (!idle || (C.work && C.job != CR_NAP) || C.foot.is != FOOT_FREE) return;             // it's busy
    if (C.lift <= 0) C.vy = 95, C.lift = .1f;
    begin(CR_PERK, 2);
}

void critter_tilt(float slope, bool shook) { C.slope = slope, C.shook |= shook; }
void critter_init(uint32_t seed) {
    memset(&C, 0, sizeof(C));
    C.rng = seed | 1, C.x = 210, C.dir = C.face = 1, C.blink = 2;
    begin(CR_LOOK, 3);
    C.p = pose_for(CR_LOOK, 0, 0);
    for (int i = 0; i < 5; i++) C.heart[i].t = -1;
}
void critter_job(critter_act_t a, float x) {
    if (C.work && C.job == a && C.jx == x) return;
    C.work = true, C.job = a, C.jx = x, C.fly.on = false;
    if (fabsf(C.x - x) < 3) begin(a, 1e6f), C.there = true, C.dir = 1;
    else C.there = false, go(x, true), C.target = x;
}
void critter_free(void) {
    if (!C.work) return;
    C.work = C.there = false;
    begin(CR_LOOK, 2);
}
float critter_x(void) { return C.x; }
critter_act_t critter_act(void) { return C.act; }
bool critter_there(void) { return C.work && C.there; }

void critter_touch(float x) {
    if (C.work || fabsf(x - C.x) < 56) {
        if (!C.work) begin(CR_HOP, 1.6f);
        if (C.lift <= 0) C.vy = 170, C.lift = .1f;
        for (int i = 0; i < 5; i++) C.heart[i].t = -.12f * i - .01f;
    } else go(x, true);
}

void critter_step(float dt, bool night, bool music) {
    if (dt > .2f) dt = .2f;
    if (music != C.music && music && !C.work && !night && C.act != CR_NAP) begin(CR_DANCE, 10);
    if (C.night && !night && C.act == CR_NAP) C.act_len = 0;
    C.night = night, C.music = music;
    if (!music && C.act == CR_DANCE) C.act_len = 0;
    C.t += dt, C.act_t += dt;
    bool carry = carried(dt);
    C.hang += ((C.act == CR_HOLD) - C.hang) * (1 - expf(-dt * 10));
    float speed = carry ? 0 : C.act == CR_WALK ? 42 : C.act == CR_RUN ? 190 : 0;
    if (speed) {
        C.x += C.dir * speed * dt;
        C.phase += speed * dt / (C.act == CR_RUN ? 48 : 30);
        if ((C.target - C.x) * C.dir <= 0) C.x = C.target, C.act_len = 0;
    }
    if (C.lift > 0) {
        C.lift += C.vy * dt, C.vy -= 620 * dt;
        if (C.lift <= 0) C.lift = C.vy = 0;
    }
    if (C.fly.on) {
        C.fly.t += dt;
        if (C.act == CR_RUN && fabsf(C.x - C.fly.x) < 30 && C.lift <= 0) C.vy = 235, C.lift = .1f;  // got it?
        if (C.lift > 26 && fabsf(C.x - C.fly.x) < 44) {
            C.fly.on = false;
            for (int i = 0; i < 5; i++) C.heart[i].t = -.05f * i - .01f;
            begin(CR_HOP, 1.4f);
        } else if (C.fly.t > 9) C.fly.on = false;
    }
    if (!carry && C.act_t > C.act_len) {
        if (C.act == CR_CHASE && C.fly.on) go(C.fly.x, true);
        else choose();
    }
    C.face += (C.dir - C.face) * (1 - expf(-dt * 16));
    C.blink -= dt;
    if (C.blink < -.14f) C.blink = rnd(1.8f, 5);
    C.look_t -= dt;
    if (C.look_t < 0) C.look_t = rnd(.9f, 2.6f), C.look = rnd(-1, 1);
    for (int i = 0; i < 5; i++) {
        if (C.heart[i].t <= -1) continue;
        if (C.heart[i].t < 0 && C.heart[i].t + dt >= 0) C.heart[i].x = C.x + rnd(-34, 34), C.heart[i].y = rnd(-12, 10);
        C.heart[i].t += dt;
        if (C.heart[i].t > 1.4f) C.heart[i].t = -1;
    }
    pose_t want = pose_for(C.act, C.t, C.phase);
    if (C.act == CR_LOOK) want.ex = C.look, want.ey = C.look * C.look > .6f ? -.5f : 0;
    float k = 1 - expf(-dt * (speed || carry || C.act == CR_TYPE || C.act == CR_CALL ? 26 : 12));
    for (size_t i = 0; i < sizeof(want.v) / sizeof(float); i++) C.p.v[i] += (want.v[i] - C.p.v[i]) * k;
}
