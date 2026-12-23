// Mac stand-in for ESP-IDF's esp_timer: the test moves the clock (tests only)
#pragma once
#include <stdint.h>
extern int64_t shim_us;
static inline int64_t esp_timer_get_time(void) { return shim_us; }
