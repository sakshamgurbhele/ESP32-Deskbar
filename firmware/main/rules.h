// When the bar changes page by itself, and when it sleeps. Everything else is up
// to the person in front of it: a page they pick stays.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "screens.h"

typedef struct {
    int64_t ms;            // uptime
    int hour, minute;      // local time, hour -1 = not known yet
    bool playing;          // the speaker plays something
    uint32_t song;         // which song: changes with it
    int64_t kickoff;       // your match that has just started, 0 = none
    bool match_on;         // your match is being played
    int64_t event;         // the event that's about to start, 0 = none
    bool timer;            // the focus timer runs
    int64_t claude;        // when you last began using Claude (uptime), 0 = not yet
    bool claude_busy;      // it works, or waits for you
    bool claude_here;      // you are using it now: the night waits. Left to work on its own, it doesn't
    int64_t claude_asked;  // when you last asked it something (uptime): each time brings up its page, at night too
    int64_t touched;       // when the screen was last touched (uptime)
    bool finger;           // a finger is down or the menu is open: don't move now
} rules_in_t;

// page to show, -1 = stay; wake = also when the screen was switched off; why, for the list of changes
typedef struct { int go; bool wake; const char *why; } rules_out_t;

rules_out_t rules_step(const rules_in_t *in, screen_t now);
void rules_hand(screen_t page);   // you changed the page yourself
bool rules_asleep(void);          // show the night screen
void rules_wake(void);            // you touched it at night
void rules_sleep(void);           // now, whatever the time; it stays that way until something wakes it
void rules_prefs(void);           // after g_prefs changed: a short look at a page you've just hidden ends here
void rules_reset(void);           // for tests
