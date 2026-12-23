// How the bar is being held, felt by its motion sensor, and what that does to
// somebody standing on it: the cat on Home and Claude's creature on its page.
#pragma once
#include <stdbool.h>
#include <stdint.h>

// -- the sensor ----------------------------------------------------------------------
// About 50 times a second. up: 1 when the sensor's y points up as the bar stands, else -1.
void tilt_feed(float x, float y, float z, int up, int64_t ms);
float tilt_slope(void);        // how far the right end is down, in g (0.17 = 10 degrees). 0 also when it just stands on a crooked spot
bool tilt_held(void);          // somebody has it in their hands: it's no longer the way it was put down
int tilt_shakes(void);         // goes up by one each time the bar is shaken
int tilt_knocks(void);         // the same for a knock on the desk, and for hands that take it
void tilt_state(float *rest, float *restless);  // for checks: what counts as level, and how much it moves
void tilt_pretend(float slope, bool shake, bool knock, int64_t ms);  // for checks on the desk: as if, for so long
void tilt_reset(void);

// -- somebody standing on it ---------------------------------------------------------
typedef enum { FOOT_FREE, FOOT_WALK, FOOT_SLIDE, FOOT_SHAKE, FOOT_DIZZY } foot_is_t;
typedef struct {
    foot_is_t is;              // free: does what it likes. Then: walks downhill, slides, shakes itself off, is dizzy
    float t, v, lean, bump;    // seconds in this state; speed in pixels a second; the slope, softened; 1 = just hit the end
    float slid;                // how long it has been sliding
    float tilted, steep;       // how long it has been that way: a knock on the desk is over sooner
} foot_t;
// Moves *x between lo and hi. shook: the bar was shaken just now. asleep: a small slope doesn't wake it.
foot_is_t foot_step(foot_t *f, float *x, float lo, float hi, float slope, bool shook, bool asleep, float dt);
