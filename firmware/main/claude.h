// What Claude Code is doing on your laptop, told by small messages over the home
// Wi-Fi (claude_net.c). Nothing arrives when the laptop is off, and the little
// creature on its screen then just lives there.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { C_IDLE, C_HELLO, C_WORK, C_ASK, C_DONE, C_OOPS, C_LIMIT } claude_state_t;
typedef struct { int left; int64_t reset; } claude_limit_t;   // percent left, -1 = not known; when it's full again (unix), 0 = not known
typedef struct {
    uint32_t session;     // the last two digits are 00; a helper it sends off has the same number with other last digits
    char kind;            // S started, P you asked something, r w b s a u x a tool starts, T back to thinking, A it needs you,
                          // D done, O stopped by an error, F by the limit, I you stopped it, E closed, L only tells the limits
    int64_t t;            // the laptop's clock in ms, for putting messages in order
    char project[28];
    claude_limit_t five, week;   // the 5-hour and the weekly limit
} claude_msg_t;
typedef struct {
    claude_state_t state;
    char project[28];
    char kind;            // while working: r reads, w writes, b runs a command, s searches, a helpers, u browser, x other, 0 thinks
    int secs;             // in this state; for C_DONE how long the work took
    int more;             // other sessions working or waiting (not helpers)
    int done_today;
    claude_limit_t five, week;
    int64_t came;         // when you last began using it (uptime in ms), 0 = not since the bar started
    int64_t asked;        // when you last asked it something (uptime in ms), 0 = not yet
    bool here;            // you are using it now, not just leaving it to work
} claude_view_t;

#define CLAUDE_KEY 32
#define CLAUDE_MAX 220    // the longest message

bool claude_event(const claude_msg_t *m, int64_t now_ms, int day);   // true when it has just started waiting for you
claude_view_t claude_look(int64_t now_ms, int day, int64_t utc);
static inline bool claude_busy(const claude_view_t *v) { return v->state == C_WORK || v->state == C_ASK; }
void claude_reset(void);

// Opens one message: checks it was made with the key and reads it. ack gets 8 bytes
// that prove to the laptop that this is its bar.
bool claude_open(const uint8_t key[CLAUDE_KEY], const uint8_t *msg, size_t n, claude_msg_t *m, uint8_t ack[8]);
bool claude_hex(const char *hex, uint8_t key[CLAUDE_KEY]);  // 64 hex digits
