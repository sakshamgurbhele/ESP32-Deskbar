#include "tilt.h"

#include <math.h>
#include <string.h>

// -- the sensor ----------------------------------------------------------------------
// Where it stands needn't be level: a cable or a book can lift one end. Standing still
// there, nobody slides. In your hands (never that still) the real level counts.
#define STILL 0.007f           // moves less than this, in g (at rest it's 0.002)
#define STILL_KNOWN 400        // ms: standing the way it usually does
#define STILL_NEW 4000         // ms: somebody has put it somewhere else
#define STILL_HOME 60000       // ms: this is where it usually stands
#define HAND 1.6f              // g a second: hands don't tilt it faster. Knocks do
#define AWAY 0.05f             // g: it's no longer the way it stood
#define KNOCK 0.035f           // g from one look to the next: a knock on the desk is 0.05 and up, typing and leaning on it stay below 0.027
#define JOLT 0.55f             // g, one stroke of a shake

static struct {
    bool on, held;
    int64_t t, still_since, stood, there, stroke, jolt[5], shook, knocked, as_if;
    float fast[3], mean[3], put[3], last[3], dev, rest, home, ref, pretend;   // rest: as it stood last. ref: from there to 0 once you hold it
    int up, shakes, knocks, dir[3];
} T;

void tilt_reset(void) { memset(&T, 0, sizeof(T)); }
static float slope(void) {
    float lo = fminf(0, T.ref), hi = fmaxf(0, T.ref);        // anywhere between how it stood and level is fine
    return -T.up * (T.fast[0] > hi ? T.fast[0] - hi : T.fast[0] < lo ? T.fast[0] - lo : 0);
}
float tilt_slope(void) { return !T.on ? 0 : T.t < T.as_if ? T.pretend : slope(); }
bool tilt_held(void) { return T.on && (T.held || (T.t < T.as_if && T.pretend)); }
int tilt_knocks(void) { return T.knocks; }
int tilt_shakes(void) { return T.shakes; }
void tilt_pretend(float slope, bool shake, bool knock, int64_t ms) { T.pretend = slope, T.as_if = T.t + ms, T.shakes += shake, T.knocks += knock; }
void tilt_state(float *rest, float *restless) { *rest = T.rest, *restless = T.dev; }

void tilt_feed(float x, float y, float z, int up, int64_t ms) {
    const float a[3] = {x, y, z};
    T.up = up;
    if (!T.on || ms - T.t > 1000 || ms < T.t) {   // the first time, or after a pause
        if (!T.on) T.rest = T.home = T.ref = x;
        memcpy(T.fast, a, sizeof(a)), memcpy(T.mean, a, sizeof(a)), memcpy(T.put, a, sizeof(a)), memcpy(T.last, a, sizeof(a));
        T.on = true, T.held = false, T.dev = 1, T.t = T.still_since = T.stood = T.there = ms;
        return;
    }
    float dt = (ms - T.t) / 1000.0f, k = 1 - expf(-dt / .35f), kf = 1 - expf(-dt / .1f), move = 0, off = 0, jump = 0;
    T.t = ms;
    for (int i = 0; i < 3; i++) {
        float d = a[i] - T.mean[i];
        T.mean[i] += d * k;
        T.fast[i] += fmaxf(-HAND * dt, fminf(HAND * dt, (a[i] - T.fast[i]) * kf));
        move = fmaxf(move, fabsf(d)), off = fmaxf(off, fabsf(T.fast[i] - T.put[i]));
        jump = fmaxf(jump, fabsf(a[i] - T.last[i])), T.last[i] = a[i];
        // One stroke of a shake: a hard push the other way than the last one.
        int dir = d > JOLT ? 1 : d < -JOLT ? -1 : 0;
        if (dir && dir != T.dir[i]) {
            if (T.dir[i]) memmove(T.jolt + 1, T.jolt, sizeof(T.jolt) - sizeof(T.jolt[0])), T.jolt[0] = ms;
            T.dir[i] = dir, T.stroke = ms;
        }
    }
    // Five strokes in a second or so. Something falling on the desk is over sooner.
    if (T.jolt[4] && ms - T.jolt[4] < 1300 && T.jolt[0] - T.jolt[4] > 280 && ms - T.shook > 2500)
        T.shakes++, T.shook = ms, memset(T.jolt, 0, sizeof(T.jolt));
    if (ms - T.stroke > 700) memset(T.dir, 0, sizeof(T.dir)), memset(T.jolt, 0, sizeof(T.jolt));

    // A knock on the desk is a sudden jump while it stands there quietly.
    bool knock = jump > fmaxf(KNOCK, 4 * T.dev) && !T.held;
    T.dev += (move - T.dev) * k;
    if (T.dev > STILL) T.still_since = ms;
    int64_t still = ms - T.still_since;
    // In somebody's hands: no longer the way it was put down, and not still either.
    if (still > STILL_KNOWN) memcpy(T.put, T.mean, sizeof(T.put));
    if (off < AWAY) T.there = ms;
    bool held = ms - T.there > 250 && T.dev > STILL;
    if ((knock || (held && !T.held)) && ms - T.knocked > 1000) T.knocks++, T.knocked = ms;
    T.held = held;
    if (still > STILL_KNOWN && fabsf(T.mean[0] - T.home) < .03f) T.rest = T.mean[0];
    if (still > STILL_NEW && fabsf(T.mean[0]) < .42f) T.rest = T.mean[0];
    if (still > STILL_HOME && fabsf(T.mean[0]) < .42f) T.home = T.mean[0];
    if (still > STILL_KNOWN && fabsf(T.mean[0] - T.rest) < .03f) T.ref = T.rest;
    if (fabsf(T.fast[0] - T.rest) < AWAY) T.stood = ms;
    else if (ms - T.stood > 600) T.ref -= T.ref * (1 - expf(-dt / .4f));
}

// -- somebody standing on it ---------------------------------------------------------
#define FEEL 0.07f             // 4 degrees: walks downhill
#define LEVEL 0.045f
#define STEEP 0.28f            // 16 degrees: loses its footing
#define HOLDS 0.19f            // and finds it again

static void become(foot_t *f, foot_is_t is) { f->is = is, f->t = 0; }

foot_is_t foot_step(foot_t *f, float *x, float lo, float hi, float slope, bool shook, bool asleep, float dt) {
    float s = fabsf(slope), down = slope < 0 ? -1 : 1;
    f->t += dt, f->bump = fmaxf(0, f->bump - 3.5f * dt);
    f->lean += (fmaxf(-.34f, fminf(.34f, slope)) - f->lean) * (1 - expf(-dt * 9));
    if (shook) become(f, FOOT_DIZZY), f->v = 0;
    f->tilted = s > (asleep ? 2 * FEEL : FEEL) ? f->tilted + dt : 0;
    f->steep = s > STEEP ? f->steep + dt : 0;
    if (f->steep > .07f && f->is != FOOT_SLIDE && f->is != FOOT_DIZZY) become(f, FOOT_SLIDE), f->v = down * 60, f->slid = 0;
    switch (f->is) {
        case FOOT_FREE:
            if (f->tilted > .13f) become(f, FOOT_WALK);
            break;
        case FOOT_WALK:
            f->v = down * (28 + 640 * (s - LEVEL));
            if (s < LEVEL) {
                become(f, FOOT_FREE), f->v = 0;
                break;
            }
            *x += f->v * dt;
            if (*x <= lo || *x >= hi) *x = *x <= lo ? lo : hi, f->v = 0;   // waits there
            break;
        case FOOT_SLIDE: {
            f->slid += dt;
            if (s > HOLDS) f->v += down * (1500 * s - 230) * dt;
            else {
                float brake = 1100 * dt;
                if (fabsf(f->v) <= brake) {
                    become(f, f->slid > .35f ? FOOT_SHAKE : FOOT_FREE), f->v = 0;
                    break;
                }
                f->v -= f->v < 0 ? -brake : brake;
            }
            f->v = fmaxf(-950, fminf(950, f->v));
            *x += f->v * dt;
            float wall = *x <= lo ? lo : *x >= hi ? hi : *x;
            if (wall != *x || (wall == lo && f->v < 0) || (wall == hi && f->v > 0)) {
                *x = wall;
                if (fabsf(f->v) > 90) f->bump = fminf(1, fabsf(f->v) / 450), f->v *= -.3f;
                else f->v = 0;
            }
            break;
        }
        case FOOT_SHAKE:
            if (f->t > .95f) become(f, FOOT_FREE);
            break;
        case FOOT_DIZZY:
            if (f->t > 3.2f) become(f, FOOT_FREE);
            break;
    }
    return f->is;
}
