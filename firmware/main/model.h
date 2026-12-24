// What the bar knows, filled in by feeds.c, cast.c and sched.c.
// Strings are already cleaned for the fonts (see text.h).
#pragma once

#define WX_NONE (-999)

#include <stdbool.h>
#include <stdint.h>


typedef struct {
    bool valid;
    char league[24];
    char home[8], away[8];          // abbreviations
    char home_name[28], away_name[28];
    char home_id[12], away_id[12];
    uint32_t home_rgb, away_rgb;    // club colours, 0 when unknown
    int home_score, away_score;     // -1 when unknown
    char state[8];                  // pre | in | post
    int64_t start;                  // epoch seconds
    char clock[12];
    char detail[24];
} match_t;

typedef struct {
    int tz_offset;                  // seconds east of UTC, right now

    bool speaker;                   // a Google Home answered
    bool speaker_next, speaker_prev, speaker_seek;  // what it lets us do with this song
    bool music_bt;                  // playing over Bluetooth: it isn't told the song
    bool music_muted;
    uint32_t music_art;             // which cover belongs to this song, 0 = none (see scr_art)
    char music_where[28], music_state[12], music_title[80], music_artist[48], music_app[24];
    float music_pos, music_dur, music_vol;
    int64_t music_at;               // uptime (ms) when music_pos was right

    bool weather_ok;
    char place_note[60];            // why there's no weather
    int temp, feels, wind, high, low, rain3h;
    bool is_day;
    char sunrise[6], sunset[6];     // local "08:38"
    char weather_label[24], weather_icon[12];
    struct {                        // the next three days
        char day[4], icon[10];
        int high, low, rain;        // WX_NONE when the forecast didn't say
    } wx_days[3];
    int n_wx_days;

    bool fb_ok, fb_live;
    char fb_team[28], fb_note[60];
    match_t fb_match, fb_next, fb_last;
    match_t fb_list[4];             // today's other games, or the next matchday
    int fb_n;
    bool fb_list_today;             // fb_list is today's games (else the next matchday)
    struct {
        int rank, played, points, gd;
        char abbr[6], name[20], id[12];
        bool mine;
    } fb_table[5];                  // the league table around your team
    int fb_table_n, fb_table_size, fb_table_rank;
    char fb_table_league[24];

    bool pl_ok;
    int pl_count, pl_ground, pl_radius;
    char pl_source[16];             // who the plane data came from (credited on screen)
    struct {
        bool valid;
        char callsign[12], airline[28], type_name[24], from[6], to[6], from_city[24], to_city[24], dir[4];
        char guess[8];  // "leaving" or "landing" when the route is worked out from height and direction
        int alt, climb, speed, bearing, track;  // bearing: where to look; track: where it's heading
        float dist;
    } pl_near;
    struct {
        char callsign[12], type[8], to[6];
        int alt, bearing, track;
        float dist;
    } pl_list[8];
    int pl_n;

    bool cal_configured, cal_failed;  // cal_failed: the link has never worked
    struct {
        char title[48], location[32];
        int64_t start, end;
        bool all_day;
    } events[6];
    int n_events;
    struct {
        char title[40];
        int64_t start;
    } holidays[3];
    int n_holidays;
    bool holidays_on;               // wanted, and there's a list for this country
} model_t;

int64_t model_iso_to_epoch(const char *iso);  // "2027-01-02T20:00:00Z" -> epoch
