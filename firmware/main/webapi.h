// The bar's side of the control centre: who may in, what it's told, what it may
// change. No sockets here: web.c brings the requests, tests/fakebar.c does so on a Mac.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool post;
    const char *path;                     // "/api/now"
    const char *host, *origin, *cookie;   // as the browser sent them, "" when it didn't
    bool own;                             // has our own header: other sites' pages can't send that
    const char *body;
    int64_t ms;                           // uptime
    bool inside;                          // the bar asks itself, for the check over USB: never set for a visitor
} api_in_t;

typedef struct {
    int status;
    const char *type;
    char *body;                           // room for `cap` bytes, given by the caller
    size_t cap, len;
    char cookie[140];                     // for Set-Cookie, "" = none
} api_out_t;
#define API_CAP (96 * 1024)               // the biggest answer is an album cover

typedef struct {                          // what only main.c knows
    char ip[16], ssid[33], version[33];
    int rssi, up, heap, heap_low, heap_big, psram, light;   // light: percent
    float battery, fps, draw_ms;
    bool off, face_down;                  // the screen
    int64_t utc;
} bar_status_t;
void app_status(bar_status_t *s);
void app_awake(void);                     // switch the screen on

void api_handle(const api_in_t *in, api_out_t *out);
bool api_host_ok(const char *host);       // is it one of the bar's own names? (against other sites pointing their name at it)
void api_pair(int64_t ms);                // shows a fresh code on the bar
void api_load(void);                      // the browsers that were let in before
void api_save(void);

// provided by web.c (and by tests/fakebar.c)
void api_random(void *to, size_t n);
bool api_keep(const void *data, size_t n);        // the tokens, in flash
size_t api_kept(void *data, size_t n);
