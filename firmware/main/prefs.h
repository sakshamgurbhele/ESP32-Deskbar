// What you can change in the control centre. One list says what there is, how it
// starts and what's allowed; the bar, the tests and the browser all use it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// X(name, at first, lowest, highest)
#define PREF_NUMBERS(X)                                                                 \
    X(pet, 0, 0, 3)               /* cat, dog, fox, rabbit */                           \
    X(coat, 0, 0, 5)                                                                    \
    X(scene, 0, 0, 3)             /* Home: hills, city, seaside, mountains */           \
    X(dots, 1, 0, 1)              /* the row of dots under the pages */                 \
    X(clock12, 0, 0, 1)                                                                 \
    X(fahrenheit, 0, 0, 1)                                                              \
    X(miles, 0, 0, 1)                                                                   \
    X(sleep, 1, 0, 2)             /* at night: stay awake, night screen, dark */        \
    X(sleep_from, 1380, 0, 1439)  /* minutes after midnight */                          \
    X(sleep_to, 420, 0, 1439)                                                           \
    X(sleep_after, 60, 15, 3600)  /* seconds without anything going on */               \
    X(bright_day, 90, 10, 100)    /* percent */                                         \
    X(bright_night, 20, 3, 100)                                                         \
    X(bright_sleep, 8, 1, 60)                                                           \
    X(auto_event, 1, 0, 1)        /* what may change the page */                        \
    X(auto_match, 1, 0, 1)                                                              \
    X(auto_song, 1, 0, 1)                                                               \
    X(auto_claude, 1, 0, 1)                                                             \
    X(visit_s, 10, 5, 120)        /* how long a short look lasts */                     \
    X(song_s, 10, 5, 120)         /* and one at a new song while Claude works */        \
    X(idle_min, 20, 0, 240)       /* back to Home after this; 0 = never */              \
    X(remind_min, 10, 1, 60)      /* how long before an event */                        \
    X(pop_goal, 1, 0, 1)          /* pop-ups */                                         \
    X(pop_against, 1, 0, 1)                                                             \
    X(pop_claude, 1, 0, 1)                                                              \
    X(pop_timer, 1, 0, 1)                                                               \
    X(focus_a, 15, 1, 180)        /* the three lengths on the Focus page */             \
    X(focus_b, 25, 1, 180)                                                              \
    X(focus_c, 50, 1, 180)                                                              \
    X(break_min, 0, 0, 60)        /* 0 = 5, and 10 after a long one */                  \
    X(visual, 0, 0, 2)            /* the music picture: bars, wave, dots */             \
    X(mic, 1, 0, 1)               /* may listen to draw it */                           \
    X(radius, 25, 5, 100)         /* planes, in nautical miles */                       \
    X(holidays, 1, 0, 1)                                                                \
    X(claude_line, 1, 0, 1)                                                             \
    X(claude_limits, 1, 0, 1)                                                           \
    X(tilt, 1, 0, 1)                                                                    \
    X(knock, 1, 0, 1)

#define PREFS_MAX 1200            // prefs_text() fits in this
#define PREF_PAGES 8              // as many as there are in screen_t

typedef struct {
#define X(name, first, low, high) int32_t name;
    PREF_NUMBERS(X)
#undef X
    char name[13];                // the pet's
    uint8_t n, page[PREF_PAGES];  // the pages in the order you swipe through them; the ones left out are hidden
    int8_t slot[PREF_PAGES];      // where each page is in that row, -1 = hidden
} prefs_t;

extern prefs_t g_prefs;

void prefs_reset(void);                                // everything as it was at first
bool prefs_set(const char *key, const char *value);    // false: there's no such thing, or that isn't allowed
void prefs_read(const char *text);                     // "key=value" lines; skips what it doesn't know
int prefs_text(char *out, size_t n);                   // the same lines, only for what you changed
int prefs_json(char *out, size_t n);                   // all of it, for the control centre
bool prefs_night(int hour, int minute);                // is it one of the night hours? hour -1 = don't know
const char *prefs_page_name(int page);                 // "home", "calendar", ...
int prefs_page(const char *name);                      // -1 = no such page
