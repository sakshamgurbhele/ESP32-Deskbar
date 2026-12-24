// The bar's screens, composed for 640 x 172. All drawing and touch handling runs
// on one task; other tasks hand over data with app.c's mailbox.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "claude.h"
#include "model.h"

// In the order you swipe through them; after the last one it's Home again.
typedef enum { S_HOME, S_CALENDAR, S_WEATHER, S_CLAUDE, S_FOCUS, S_FOOTBALL, S_PLANES, S_MUSIC, S_COUNT } screen_t;
typedef enum { M_TOGGLE, M_NEXT, M_PREV, M_VOLUME, M_MUTE, M_SEEK } music_cmd_t;
#define ART 140        // album cover
#define CREST 72       // club crest beside the score
#define CREST_S 18     // and in the table
#define CRESTS 12      // how many are kept
typedef enum { DO_NOTHING, DO_SETUP, DO_TURN, DO_BACK, DO_PAIR, DO_RESTART } todo_t;  // from the menu: setup page, picture the other way up, leave setup, the code for the control centre
typedef enum { W_OK, W_SETUP, W_JOINING, W_LOST } wifi_view_t;

typedef struct {
    int64_t utc, ms;      // time of day (0 = not known yet) and uptime
    float battery;        // volts, 0 = unknown
    wifi_view_t wifi;
    const char *ap_name, *ap_pass, *ssid, *problem;  // setup hotspot; home network
    bool mic;             // band[] is fresh
    float band[14];
    claude_view_t claude;
    float slope;          // how far the right end is down (tilt.h)
    bool shook;           // the bar was shaken just now
    bool held;            // somebody has it in their hands
    bool knock;           // somebody knocked on the desk just now, or took it
} env_t;

void scr_init(uint32_t seed);
void scr_model(const model_t *m);
void scr_art(uint32_t id, const uint32_t *px, uint32_t tint);  // ART x ART cover; shown while model_t.music_art == id
void scr_crest(int slot, const char *team_id, const uint32_t *large, const uint32_t *small);
bool scr_rules(const env_t *e);                // every time round, before scr_frame: changes page by the rules (rules.c); true = light up
void scr_frame(const env_t *e, float dt);      // moves everything on and draws it into g_px
void scr_touch(bool down, float x, float y);   // every frame
void scr_go(screen_t s);                       // at once
void scr_pick(screen_t s);                     // at once, as if you had swiped there
void scr_step(int dir);                        // next / previous screen, as if you had swiped
void scr_show(screen_t s);                     // slides in, as if you had picked it: from the control centre
void scr_prefs(void);                          // after g_prefs changed (prefs.h)
void scr_event(int64_t start);                 // the event starting then is about to begin
void scr_history(char *out, size_t n);          // the last page changes and why
bool scr_asleep(void);                         // the night screen is showing
screen_t scr_now(void);
void scr_banner(const char *kind, const char *title, const char *body);
void scr_message(const char *title, const char *body);   // covers everything; NULL takes it away
void scr_look(model_t *m, claude_view_t *c);              // copies of what it shows, for the control centre
uint32_t scr_cover(uint32_t *px, uint32_t *tint);         // the album cover: its number, 0 = none
bool scr_crest_look(int slot, char id[12], uint32_t *px); // CREST x CREST pixels, then CREST_S x CREST_S
void scr_changed(void);                                  // counts one up: a setting that isn't on any screen
uint32_t scr_rev(void);                                   // another number when what it knows changed
uint32_t scr_crests(void);                                // another number when a crest came in
bool scr_pet(const char *what);                           // "call", "play", ...: false = it doesn't know that
void scr_sleep(bool on);                                  // now
void scr_pair(const char *url, const char *code);        // the way into the control centre; NULL takes it away
bool scr_pairing(void);                        // it's still showing
bool scr_busy(void);                           // something is sliding: draw at full speed

// provided by the app (and by tests/draw.c)
void app_music(music_cmd_t c, float v);  // v: volume 0..1, or seconds into the song
void app_do(todo_t what);
bool app_qr(const char *text, uint8_t *bits, int max, int *size);  // 1 byte per module
