// The little orange creature on the Claude screen. On its own it wanders, dances
// to your music, chases sparks and naps; with your laptop on it sits down to work.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { CR_LOOK, CR_WALK, CR_RUN, CR_HOP, CR_NAP, CR_DANCE, CR_CHASE, CR_WAVE, CR_TYPE, CR_CALL, CR_PARTY, CR_SAD, CR_SLIDE, CR_SHAKE, CR_DIZZY, CR_HOLD, CR_PERK } critter_act_t;

void critter_init(uint32_t seed);
void critter_tilt(float slope, bool shook);     // before each step: how the bar is held (tilt.h)
void critter_wake(void);                        // a knock on the desk: up from its nap, or from just looking about
void critter_step(float dt, bool night, bool music);
void critter_job(critter_act_t act, float x);   // go to x and do this (CR_TYPE, CR_CALL, CR_PARTY, CR_WAVE, CR_SAD)
void critter_free(void);                        // no work: it does what it likes again
void critter_touch(float x);                    // stroke it, or call it over
void critter_draw(float ground_y, float unit, uint32_t light);  // light: colour that shines on it, 0 = none
void critter_draw_at(float x, float ground_y, float unit, critter_act_t act, float t, bool left, float bright);
float critter_x(void);
critter_act_t critter_act(void);
bool critter_there(void);                       // it has arrived where it works
void critter_spark(float x, float y, float r, float turn, uint32_t c, float a);  // the starburst
