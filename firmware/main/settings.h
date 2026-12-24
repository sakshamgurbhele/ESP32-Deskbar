// What you set on the setup page, plus what the bar looked up from it. Kept in flash.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char ssid[33], pass[65];
    char town[40], team[40], speaker[40], ics[300];
    char claude[65];  // key shared with the laptop that tells what Claude is doing, 64 hex digits
    bool flip;
    bool joined;  // this Wi-Fi has worked at least once
    // looked up once and remembered
    bool place_ok;
    int32_t lat_e4, lon_e4;
    char tz[40], team_id[12], team_name[28], team_league[24];
    int32_t side;  // which long edge it lies on when gravity reads +y: 1 or 3
} settings_t;

extern settings_t g_set;
void settings_load(void);
bool settings_save(void);       // writes flash: only from a task whose stack is in internal memory
void settings_touch(void);      // from anywhere: the main loop saves it in a moment, and g_prefs with it
void settings_tick(void);       // the main loop
