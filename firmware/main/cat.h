// The cat that lives on the bar, or the dog, fox or rabbit you picked instead. It decides for itself what to do: wander, sit,
// wash, nap, chase a butterfly. No feeding, no buttons: touch it or call it over.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { CAT_WALK, CAT_RUN, CAT_SIT, CAT_WASH, CAT_SLEEP, CAT_LOVE, CAT_STRETCH, CAT_HUNT, CAT_POUNCE, CAT_SLIDE, CAT_SHAKE, CAT_DIZZY, CAT_PERK, CAT_ALERT } cat_act_t;

void cat_init(uint32_t seed);
void cat_range(float left, float right);        // where it may walk, in pixels
void cat_night(bool night);                     // sleeps most of the night
void cat_touch(float x, float y);               // stroke it, or call it over
void cat_do(cat_act_t act, float seconds);      // for reactions (a goal: run about) and checks
void cat_tilt(float slope, bool shook);         // before each step: how the bar is held (tilt.h)
void cat_wake(void);                            // a knock on the desk: up from its nap, or from just sitting about
void cat_step(float dt);
void cat_draw(float ground_y, float size, float light);  // light 0..1: darker at night
void cat_draw_at(float x, float ground_y, float size, cat_act_t act, float t, bool left, float light);  // a still one, same look
void cat_draw_asleep(float x, float ground_y, float size, float up, float t, float light);  // up 0..1: lifts its head
int cat_coats(int pet);                          // how many coats there are for it (prefs.h: pet, coat)
float cat_x(void);
cat_act_t cat_act(void);
