// Decides what to download and when, and hands the results to the screens.
#pragma once
#include <stdbool.h>
#include "model.h"

void sched_start(void);
void sched_online(void);              // just joined the Wi-Fi: get going now
void sched_feed(const char *kind, char *text);  // USB checks: treat text as if it had been downloaded
bool sched_calendar(const char *link);  // save a new calendar address and read it now (USB)
uint32_t sched_art(const char *url);  // fetch this album cover next; returns its id (0 for "")
int sched_report(char *out, int n);   // "weather ok 32s ago, ..." for the USB console

// in main.c
void app_feeds(const model_t *m);     // everything but the music
void app_music_state(const model_t *m);
void app_banner(const char *kind, const char *title, const char *body);
void app_event(int64_t start);        // the event starting then is minutes away
void app_art(uint32_t id, const uint32_t *px, uint32_t tint);
void app_crest(int slot, const char *team_id, const uint32_t *large, const uint32_t *small);
int app_screen(void);
