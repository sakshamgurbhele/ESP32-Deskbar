// The focus timer: work, then a break. Runs on the bar alone.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { FOCUS_IDLE, FOCUS_WORK, FOCUS_BREAK } focus_phase_t;
typedef struct { focus_phase_t phase; bool paused; int length, left; int minutes, done_today; } focus_t;  // seconds; minutes = chosen length

void focus_minutes(int minutes);          // pick a length (only while idle)
void focus_toggle(int64_t now_ms);        // start, pause, carry on
void focus_stop(void);
void focus_prefs(void);                           // after g_prefs changed: a length you no longer offer becomes the middle one

void focus_flip(bool face_down, int64_t now_ms);  // lying face down runs it; picked up pauses it
int focus_tick(int64_t now_ms, int local_day);    // 1 when work just finished, 2 when the break did
focus_t focus_get(int64_t now_ms);
void focus_put(focus_phase_t phase, bool paused, int64_t left_ms, int length_s, int minutes, int done, int64_t now_ms);  // the browser's copy follows the bar's
