// Calendar (.ics) files: what's on between two moments, repeats included.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char title[48], location[32];
    int64_t start, end;  // epoch seconds
    bool all_day;
} ical_event_t;

// Fills out (soonest first, at most max) with everything that overlaps
// [from, to). Changes text while reading it. posix is your own time zone, used
// for all-day events and times without a zone. Returns how many.
int ical_expand(char *text, int64_t from, int64_t to, const char *posix, ical_event_t *out, int max);
