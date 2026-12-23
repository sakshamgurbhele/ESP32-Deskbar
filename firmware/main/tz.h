// Time zones by name ("Europe/Dublin"), so clocks change by themselves.
#pragma once
#include <stdint.h>

const char *tz_posix(const char *iana);              // POSIX rule, or NULL when the zone isn't in the list
int64_t tz_to_utc(int64_t wall, const char *posix);  // local seconds (as if they were UTC) -> epoch
int tz_offset(int64_t utc, const char *posix);       // seconds east of UTC at that moment

int64_t civil_days(int y, int m, int d);             // days since 1970-01-01
void civil_from_days(int64_t z, int *y, int *m, int *d);
static inline int civil_weekday(int64_t days) { return (int)(((days % 7) + 10) % 7); }  // Monday = 0
