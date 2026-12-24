#include "focus.h"
#include "prefs.h"

static focus_phase_t s_phase;
static bool s_paused, s_by_flip;
static int s_minutes = 25, s_done, s_day = -1;
static int64_t s_ends, s_left_ms, s_len_ms;

static void run(focus_phase_t p, int64_t ms, int64_t now) {
    s_phase = p, s_paused = false, s_len_ms = ms, s_ends = now + ms;
}
void focus_minutes(int m) {
    if (s_phase == FOCUS_IDLE && m > 0 && m <= 180) s_minutes = m;
}
void focus_prefs(void) {
    if (s_minutes != g_prefs.focus_a && s_minutes != g_prefs.focus_b && s_minutes != g_prefs.focus_c) focus_minutes(g_prefs.focus_b);
}
void focus_toggle(int64_t now) {
    s_by_flip = false;
    if (s_phase == FOCUS_IDLE) run(FOCUS_WORK, s_minutes * 60000LL, now);
    else if (s_paused) s_ends = now + s_left_ms, s_paused = false;
    else s_left_ms = s_ends - now, s_paused = true;
}
void focus_stop(void) { s_phase = FOCUS_IDLE, s_paused = s_by_flip = false; }
void focus_flip(bool down, int64_t now) {
    if (down) {
        if (s_phase == FOCUS_IDLE || s_paused) focus_toggle(now), s_by_flip = true;
    } else if (s_by_flip && s_phase == FOCUS_WORK && !s_paused) {
        focus_toggle(now);
        s_by_flip = false;
    }
}
int focus_tick(int64_t now, int day) {
    if (day != s_day) s_day = day, s_done = 0;
    if (s_phase == FOCUS_IDLE || s_paused || now < s_ends) return 0;
    if (s_phase == FOCUS_WORK) {
        s_done++;
        run(FOCUS_BREAK, (g_prefs.break_min ? g_prefs.break_min : s_minutes >= 45 ? 10 : 5) * 60000LL, now);
        return 1;
    }
    focus_stop();
    return 2;
}
void focus_put(focus_phase_t phase, bool paused, int64_t left, int length, int minutes, int done, int64_t now) {
    s_phase = phase, s_paused = paused, s_minutes = minutes, s_done = done, s_len_ms = length * 1000LL, s_left_ms = left, s_ends = now + left;
}
focus_t focus_get(int64_t now) {
    focus_t f = {.phase = s_phase, .paused = s_paused, .minutes = s_minutes, .done_today = s_done};
    f.length = s_phase == FOCUS_IDLE ? s_minutes * 60 : (int)(s_len_ms / 1000);
    int64_t left = s_phase == FOCUS_IDLE ? s_minutes * 60000LL : s_paused ? s_left_ms : s_ends - now;
    f.left = left < 0 ? 0 : (int)((left + 999) / 1000);
    return f;
}
