// Turns what the public services answer into what the bar draws. No network
// here: plain C over the JSON text, tested on the Mac by tests/run.sh.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "model.h"

typedef struct { char id[12], league[24], name[28]; } feed_team_t;
typedef struct { double lat, lon; char name[28], tz[40]; } feed_place_t;

bool feed_place(const char *json, feed_place_t *out);                    // Open-Meteo place search
bool feed_weather(const char *json, model_t *m, char *tz, int tz_len);   // also the zone's name and offset

bool feed_team(const char *json, const char *want, feed_team_t *out);    // ESPN team search
// Your team's fixtures (upcoming) or results. Fills fb_next (fixtures) or fb_last
// (results), and league with where the next game is played.
bool feed_fixtures(const char *json, bool results, model_t *m, char *league, int league_len);
// One competition's scoreboard: your game if it's on today, and up to 4 others.
bool feed_scoreboard(const char *json, const char *team_id, int64_t now, int tz_offset, model_t *m);
bool feed_table(const char *json, const char *team_id, model_t *m);

typedef struct { bool valid; char callsign[12]; char from[6], to[6], from_city[24], to_city[24], airline[28]; double flat, flon, tlat, tlon; } feed_route_t;
bool feed_planes(const char *json, model_t *m, double *lat, double *lon);  // where the nearest one is
bool feed_route(const char *json, feed_route_t *r);
void feed_apply_route(model_t *m, const feed_route_t *r, double lat, double lon);  // only if it fits where the plane is

const char *feed_weather_label(int code, const char **icon);
