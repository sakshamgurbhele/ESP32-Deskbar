// The browser gives the time and the time zone; these are only here so that tz.c compiles.
#pragma once
#include "libc.h"
typedef long long time_t;
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; long tm_gmtoff; };
static inline int setenv(const char *a, const char *b, int c) { (void)a, (void)b, (void)c; return 0; }
static inline void tzset(void) {}
static inline struct tm *localtime_r(const time_t *t, struct tm *l) { (void)t; memset(l, 0, sizeof(*l)); return l; }
