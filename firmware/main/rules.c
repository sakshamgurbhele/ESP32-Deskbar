#include "rules.h"

#include <string.h>
#include "prefs.h"

#define P g_prefs
#define VISIT (P.visit_s * 1000)      // how long a page shows before it goes back
#define SONG (P.song_s * 1000)        // the same for a new song while Claude works
#define QUIET (P.sleep_after * 1000)  // nothing happening for this long at night: sleep
#define IDLE (P.idle_min * 60000LL)   // nothing going on for this long on a page you didn't pick: Home
#define NEW_SONG 30000                // music that was off for this long counts as started again

static struct {
    int hand;             // the page you picked, -1 when the bar went where it is by itself
    int64_t until;        // a short visit ends then, 0 = none
    int visit, back, back_hand;
    uint32_t song;
    int64_t played, sung, kickoff, event, claude, asked, moved, busy;   // sung: when the last new song began; busy: when something last went on
    bool skip;            // you moved on during a short visit: what waited for its end is old news
    bool asleep, sent;    // sent: you sent it to sleep, so it doesn't wait for the night
} R = {.hand = -1, .played = -NEW_SONG};

void rules_reset(void) { memset(&R, 0, sizeof(R)), R.hand = -1, R.played = -NEW_SONG; }
void rules_hand(screen_t page) { R.skip |= R.until != 0, R.hand = page, R.until = 0; }
bool rules_asleep(void) { return R.asleep; }
void rules_wake(void) { R.asleep = R.sent = false, R.hand = -1, R.until = 0; }
void rules_sleep(void) { R.asleep = R.sent = true, R.hand = -1, R.until = 0; }
static bool shown(int page) { return P.slot[page] >= 0; }
void rules_prefs(void) {
    if (!R.until) return;
    if (!shown(R.visit)) R.until = 0;
    else if (!shown(R.back)) R.back = S_HOME, R.back_hand = -1;
}

// Something you're in the middle of: a short visit goes back there instead of Home.
static bool busy_here(const rules_in_t *in, screen_t p) {
    return (p == S_CLAUDE && in->claude_busy) || (p == S_FOCUS && in->timer) || (p == S_FOOTBALL && in->match_on);
}
static int move(const rules_in_t *in, int to, int hand) {
    R.hand = hand, R.until = 0, R.asleep = R.sent = false, R.moved = in->ms;
    return to;
}
// A short look at a page. While Claude works a new song always ends on Claude's page.
static int visit(const rules_in_t *in, screen_t now, int to, bool work) {
    bool on = R.until && (int)now == R.visit, keep = busy_here(in, now);  // on: straight from one look to the next
    int back = on ? R.back : keep ? (int)now : S_HOME, hand = on ? R.back_hand : keep || now == S_HOME ? R.hand : -1;
    if (to == S_MUSIC && work) back = S_CLAUDE, hand = -1;
    move(in, to, -1);
    R.visit = to, R.back = back, R.back_hand = hand;
    R.until = in->ms + (to == S_MUSIC && back == S_CLAUDE ? SONG : VISIT);
    return to;
}

rules_out_t rules_step(const rules_in_t *given, screen_t now) {
    rules_out_t o = {-1, false, NULL};
    rules_in_t want = *given, *in = &want;                          // what you switched off or hid never happened
    bool songs = P.auto_song && shown(S_MUSIC), claude = P.auto_claude && shown(S_CLAUDE), work = in->claude_busy && claude;
    if (!P.auto_event || !shown(S_CALENDAR)) want.event = 0;
    if (!P.auto_match || !shown(S_FOOTBALL)) want.kickoff = 0;
    if (!claude || R.skip) R.claude = in->claude, R.asked = in->claude_asked;
    R.skip = false;
    if (in->finger || in->playing || in->claude_busy || in->match_on || in->timer) R.busy = in->ms;
    if (in->finger) return o;            // everything new waits until you let go
    bool night = P.sleep && prefs_night(in->hour, in->minute);
    if (night) R.sent = false;           // from here on it's the usual night, with a usual morning
    bool fresh = songs && in->playing && (in->song != R.song || in->ms - R.played >= NEW_SONG);
    if (fresh) R.sung = in->ms;
    if (R.until && (int)now == S_MUSIC && R.visit == S_MUSIC && in->playing) {  // you're looking at the song: it's seen
        if (fresh) visit(in, now, S_MUSIC, work);
        R.song = in->song, R.played = in->ms, fresh = false;
    }
    if (R.until) {
        if ((int)now != R.visit) R.until = 0;
        else if (in->ms >= R.until) {
            o.go = move(in, R.back, R.back_hand), o.why = "back";
            return o;
        } else if (in->event == R.event || !in->event) return o;
    }
    if (in->playing) R.song = in->song, R.played = in->ms;
    bool came = in->claude != R.claude && in->claude, asked = in->claude_asked != R.asked;
    if (R.asleep) R.claude = in->claude;

    if (in->event && in->event != R.event) {
        R.event = in->event;
        o.wake = true, o.why = "event";
        if (now != S_CALENDAR || R.asleep) o.go = visit(in, now, S_CALENDAR, work);
        else if (R.until) R.until = in->ms + VISIT;
        if (fresh) R.song = 0, R.played = -NEW_SONG;  // the new song has its turn afterwards
    } else if (in->kickoff && in->kickoff != R.kickoff) {
        R.kickoff = in->kickoff;
        o.wake = true, o.go = move(in, S_FOOTBALL, -1), o.why = "match";
    } else if (asked || (came && !R.asleep)) {   // every message you send, and opening it after a break
        R.claude = in->claude, R.asked = in->claude_asked;
        o.wake = true, o.why = "Claude";
        if (!(now == S_FOCUS && in->timer)) o.go = move(in, S_CLAUDE, -1);
    } else if (fresh && !R.asleep && (now != S_MUSIC || work) && !(now == S_HOME && R.hand == S_HOME && !work) && !(now == S_FOCUS && in->timer)) {
        o.go = work || busy_here(in, now) ? visit(in, now, S_MUSIC, work) : move(in, S_MUSIC, -1), o.why = "song";
    } else if (work && !R.asleep && now == S_MUSIC && R.hand != S_MUSIC && in->ms - R.sung >= SONG) {
        o.go = move(in, S_CLAUDE, -1), o.why = "Claude";   // a song brought Music up before Claude began to work
    } else if (R.asleep && !night && !R.sent) o.go = move(in, S_HOME, -1), o.why = "morning";
    else if (!R.asleep && night && !in->playing && !in->match_on && !in->timer && !in->claude_here && in->ms - in->touched > QUIET && in->ms - R.moved > QUIET)
        R.asleep = true, R.hand = -1, o.why = "sleep";
    else if (!R.asleep && P.idle_min && now != S_HOME && R.hand != (int)now && in->ms - R.busy >= IDLE && in->ms - in->touched >= IDLE && in->ms - R.moved >= IDLE)
        o.go = move(in, S_HOME, -1), o.why = "nothing going on";
    if (o.go == (int)now) o.go = -1;
    return o;
}
