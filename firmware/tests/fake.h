// A bar that isn't there: what webapi.c and screens.c need from the rest of the
// program, for tests/web_test.c and tests/fakebar.c. Include it once.
#pragma once
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "cast.h"
#include "gfx.h"
#include "model.h"
#include "prefs.h"
#include "sched.h"
#include "screens.h"
#include "settings.h"
#include "webapi.h"

settings_t g_set = {.town = "Dublin", .team = "Barcelona", .speaker = "", .ssid = "Home", .place_ok = true, .tz = "Europe/Dublin", .team_id = "83", .team_name = "Barcelona", .flip = true, .side = 1};
static pthread_mutex_t f_mutex = PTHREAD_MUTEX_INITIALIZER;
static model_t f_model;
static struct { char town[40], team[40], cal[300], speaker[40]; int prefs, touched, awake, kept, towns, teams, cals, speakers; todo_t todo; int music; float music_v; } f;
static uint8_t f_keep[512];
static size_t f_keep_n;
static char f_ip[16] = "192.168.1.23";
static uint32_t f_fixed;                  // when set, the "random" number, so a test knows the code

bool app_lock(int ms) { (void)ms; return pthread_mutex_lock(&f_mutex) == 0; }
void app_unlock(void) { pthread_mutex_unlock(&f_mutex); }
void app_awake(void) { f.awake++; }
void app_status(bar_status_t *s) {
    *s = (bar_status_t){.version = "2.0", .ssid = "Home", .rssi = -52, .up = 5000, .heap = 40000, .heap_low = 38000, .heap_big = 31000, .psram = 2100000, .light = 90, .battery = 3.98f, .fps = 24.1f, .draw_ms = 31, .utc = time(NULL)};
    snprintf(s->ip, sizeof(s->ip), "%s", f_ip);
}
void api_random(void *to, size_t n) {
    if (f_fixed && n == 4) memcpy(to, &f_fixed, 4);
    else arc4random_buf(to, n);
}
bool api_keep(const void *d, size_t n) { memcpy(f_keep, d, n), f_keep_n = n, f.kept++; return true; }
size_t api_kept(void *d, size_t n) { memcpy(d, f_keep, f_keep_n < n ? f_keep_n : n); return f_keep_n; }
void settings_touch(void) { f.touched++; }
bool settings_save(void) { return true; }
void sched_prefs(void) { f.prefs++; }
bool sched_town(const char *t) { snprintf(g_set.town, sizeof(g_set.town), "%s", t), f.towns++; return true; }
bool sched_team(const char *t) { snprintf(g_set.team, sizeof(g_set.team), "%s", t), f.teams++; return true; }
bool sched_calendar(const char *l) { snprintf(g_set.ics, sizeof(g_set.ics), "%s", l), f.cals++; return true; }
void cast_prefer(const char *n) { snprintf(g_set.speaker, sizeof(g_set.speaker), "%s", n), f.speakers++; }
int cast_look(char n[][40], int max) {
    static const char *const N[] = {"Kitchen speaker", "Living room \"big\" one", "Bedroom"};
    int k = 0;
    for (; k < 3 && k < max; k++) snprintf(n[k], 40, "%s", N[k]);
    return k;
}
void cast_do(music_cmd_t c, float v) {
    f.music = c, f.music_v = v;
    app_lock(0);
    if (c == M_TOGGLE) {
        bool p = !strcmp(f_model.music_state, "PLAYING");
        if (p) f_model.music_pos += (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000 - f_model.music_at) / 1000.0f;
        f_model.music_at = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000;
        strcpy(f_model.music_state, p ? "PAUSED" : "PLAYING");
    }
    if (c == M_VOLUME) f_model.music_vol = v;
    if (c >= M_SEEK || c == M_NEXT || c == M_PREV) f_model.music_pos = c == M_SEEK ? v : 0, f_model.music_at = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000;
    if (c == M_MUTE) f_model.music_muted = v != 0;
    scr_model(&f_model);
    app_unlock();
}
void app_music(music_cmd_t c, float v) { (void)c, (void)v; }   // touched on the screen itself
void app_do(todo_t t) { f.todo = t; }
#ifndef FAKE_QR
bool app_qr(const char *t, uint8_t *b, int max, int *size) { (void)t, (void)b, (void)max, (void)size; return false; }
#endif
