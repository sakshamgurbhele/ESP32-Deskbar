#include "claude.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mbedtls/md.h"
#include "text.h"

#define MIN 60000LL
#define SESSIONS 12
static struct {
    uint32_t id;
    claude_state_t st;
    char project[28], kind;
    int64_t t, since, began, heard;   // laptop's clock; ours: this state, this piece of work, last message
} S[SESSIONS];
static int s_done, s_day = -1, s_took;
static int64_t s_heard = -1, s_you = -1, s_asked = -1, s_came;   // last message; you opened it or asked; you asked; you began using it
static struct { claude_limit_t five, week; int64_t t, at; } L = {{-1, 0}, {-1, 0}, 0, -1};

void claude_reset(void) {
    memset(S, 0, sizeof(S)), s_done = s_took = 0, s_day = -1, s_heard = s_you = s_asked = -1, s_came = 0;
    L.five = L.week = (claude_limit_t){-1, 0}, L.t = 0, L.at = -1;
}

// A laptop that was shut says nothing any more: each state fades by itself.
static claude_state_t faded(int i, int64_t now) {
    static const int64_t LIFE[] = {[C_IDLE] = 0, [C_HELLO] = 2 * MIN, [C_WORK] = 15 * MIN, [C_ASK] = 60 * MIN, [C_DONE] = 10 * MIN, [C_OOPS] = 10 * MIN, [C_LIMIT] = 10 * MIN};
    return now - S[i].heard > LIFE[S[i].st] ? C_IDLE : S[i].st;
}

bool claude_event(const claude_msg_t *m, int64_t now, int day) {
    const uint32_t id = m->session;
    const char kind = m->kind;
    const int64_t t = m->t;
    int at = -1, old = 0;
    if (t >= L.t) L.five = m->five, L.week = m->week, L.t = t, L.at = now;
    if (kind == 'L') return false;
    for (int i = 0; i < SESSIONS; i++) {
        if (S[i].heard && S[i].id == id) at = i;
        if (S[i].heard < S[old].heard) old = i;
    }
    if (at < 0) {
        if (kind == 'E') return false;
        at = old;
        memset(&S[at], 0, sizeof(S[at]));
        S[at].id = id, S[at].since = now;
    } else if (t < S[at].t || (t == S[at].t && kind == S[at].kind)) return false;  // overtaken on the way, or sent twice
    if (day != s_day) s_day = day, s_done = 0;
    claude_state_t was = faded(at, now), st = was;
    bool tool = strchr("rwbsaux", kind) && kind;
    if (kind == 'S') {
        if (was == C_WORK || was == C_ASK) st = was;   // it says so again when it tidies its memory
        else st = C_HELLO;
    } else if (kind == 'A') st = C_ASK;
    else if (kind == 'D') st = C_DONE;
    else if (kind == 'O') st = C_OOPS;
    else if (kind == 'F') st = C_LIMIT;
    else if (kind == 'I' || kind == 'E') st = C_IDLE;
    else if (kind == 'T' && S[at].kind == 'I' && t - S[at].t < 3000) return false;  // the tool you interrupted
    else if (kind == 'P' || kind == 'T' || tool) {
        // "may I?" and the tool it's about are sent at the same moment and can swap places
        st = tool && was == C_ASK && t - S[at].t < 1500 ? C_ASK : C_WORK;
    } else return false;
    if (st == C_WORK && was != C_WORK && was != C_ASK) S[at].began = now;
    if (st == C_DONE && was != C_DONE) s_done++, s_took = (was == C_WORK || was == C_ASK) ? (int)((now - S[at].began) / 1000) : 0;
    if (st != was) S[at].since = now;
    S[at].st = st, S[at].kind = kind, S[at].t = t, S[at].heard = now;
    if (kind != 'E') {                     // closing it isn't using it
        // You begin using it: when it was quiet for half an hour, or worked for hours on its own.
        bool you = kind == 'P' || kind == 'S';
        if (you ? s_you < 0 || now - s_heard > 30 * MIN || now - s_you > 180 * MIN : s_heard < 0) s_came = now;
        if (you || s_you < 0) s_you = now;
        if (kind == 'P') s_asked = now;
        s_heard = now;
    }
    if ((kind == 'E' || kind == 'I') && !(id & 0xff))
        for (int i = 0; i < SESSIONS; i++) if (i != at && S[i].heard && S[i].id >> 8 == id >> 8) S[i].st = C_IDLE;  // its helpers stop too
    text_clean(m->project, S[at].project, sizeof(S[at].project));
    return st == C_ASK && was != C_ASK;
}

// Past its reset a limit is full again: the laptop stops telling it as soon as Claude is used after that.
static claude_limit_t left(claude_limit_t l, int64_t now, int64_t utc) {
    if (L.at < 0 || now - L.at > 12 * 60 * MIN) return (claude_limit_t){-1, 0};
    return l.left >= 0 && l.reset && utc >= l.reset ? (claude_limit_t){100, 0} : l;
}

claude_view_t claude_look(int64_t now, int day, int64_t utc) {
    static const int RANK[] = {[C_IDLE] = 0, [C_HELLO] = 1, [C_DONE] = 2, [C_OOPS] = 3, [C_LIMIT] = 3, [C_WORK] = 4, [C_ASK] = 5};
    claude_view_t v = {.done_today = day == s_day ? s_done : 0};
    int best = -1;
    uint32_t busy[SESSIONS];
    int n = 0;
    for (int i = 0; i < SESSIONS; i++) {
        if (!S[i].heard) continue;
        claude_state_t s = faded(i, now);
        if (s == C_WORK || s == C_ASK) {
            int k = 0;
            while (k < n && busy[k] != S[i].id >> 8) k++;
            if (k == n) busy[n++] = S[i].id >> 8;
        }
        bool hidden = false;               // a helper at work while its session works: that's one thing
        for (int k = 0; s == C_WORK && (S[i].id & 0xff) && k < SESSIONS; k++) hidden |= S[k].heard && S[k].id == (S[i].id & ~0xffu) && faded(k, now) == C_WORK;
        if (s && !hidden && (best < 0 || RANK[s] > RANK[v.state] || (s == v.state && S[i].since > S[best].since))) best = i, v.state = s;
    }
    if (best >= 0) {
        snprintf(v.project, sizeof(v.project), "%s", S[best].project);
        if (v.state == C_WORK && (S[best].id & 0xff)) v.kind = 'a';
        else if (v.state == C_WORK && strchr("rwbsaux", S[best].kind)) v.kind = S[best].kind;
        v.secs = v.state == C_DONE ? s_took : (int)((now - (v.state == C_WORK ? S[best].began : S[best].since)) / 1000);
        v.more = n - (v.state == C_WORK || v.state == C_ASK);
    }
    v.five = left(L.five, now, utc), v.week = left(L.week, now, utc);
    v.came = s_came, v.asked = s_asked < 0 ? 0 : s_asked;
    v.here = s_asked >= 0 && now - s_asked < 60 * MIN && now - s_heard < 10 * MIN;
    return v;
}

// -- messages: "DC2", 12 random bytes, the text scrambled, 16 bytes of proof ---------------
// Scrambled so nothing can be read on somebody else's Wi-Fi, where the laptop may
// still try the bar's old address.
static void hmac(const uint8_t *key, size_t kn, const uint8_t *in, size_t n, uint8_t out[32]) {
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, kn, in, n, out);
}

// "71@1766500000" or "-"
static const char *limit(const char *p, claude_limit_t *l) {
    *l = (claude_limit_t){-1, 0};
    if (*p == '-') return p + 1;
    char *q;
    long v = strtol(p, &q, 10);
    if (q == p || *q != '@' || v < 0 || v > 100) return NULL;
    l->left = (int)v, l->reset = strtoll(q + 1, &q, 10);
    return q;
}

bool claude_open(const uint8_t key[CLAUDE_KEY], const uint8_t *m, size_t n, claude_msg_t *o, uint8_t ack[8]) {
    enum { HEAD = 3 + 12, MAC = 16 };
    if (n <= HEAD + MAC || n > CLAUDE_MAX || memcmp(m, "DC2", 3)) return false;
    uint8_t kenc[32], kmac[32], h[32], pad[13];
    hmac(key, CLAUDE_KEY, (const uint8_t *)"scramble", 8, kenc);
    hmac(key, CLAUDE_KEY, (const uint8_t *)"proof", 5, kmac);
    hmac(kmac, 32, m, n - MAC, h);
    uint8_t diff = 0;
    for (int i = 0; i < MAC; i++) diff |= h[i] ^ m[n - MAC + i];
    if (diff) return false;
    char text[CLAUDE_MAX + 1];
    int len = (int)(n - HEAD - MAC);
    memcpy(pad, m + 3, 12);
    for (int i = 0; i < len; i++) {
        if (i % 32 == 0) pad[12] = i / 32, hmac(kenc, 32, pad, 13, h);
        text[i] = (char)(m[HEAD + i] ^ h[i % 32]);
    }
    text[len] = 0;
    // "<ms> <session, 8 hex digits> <kind> <5-hour limit>,<weekly limit> <folder>"
    char *p, *q;
    long long ms = strtoll(text, &p, 10);
    if (p == text || *p != ' ') return false;
    unsigned long s = strtoul(p + 1, &q, 16);
    if (q != p + 9 || *q != ' ' || !q[1] || q[2] != ' ') return false;
    const char *l = limit(q + 3, &o->five);
    if (!l || *l != ',' || !(l = limit(l + 1, &o->week)) || *l != ' ') return false;
    o->t = ms, o->session = (uint32_t)s, o->kind = q[1];
    text_clean(l + 1, o->project, sizeof(o->project));
    uint8_t a[15] = "ack";
    memcpy(a + 3, m + 3, 12);
    hmac(kmac, 32, a, 15, h);
    memcpy(ack, h, 8);
    return true;
}

bool claude_hex(const char *x, uint8_t key[CLAUDE_KEY]) {
    if (strlen(x) != 2 * CLAUDE_KEY || strspn(x, "0123456789abcdef") != 2 * CLAUDE_KEY) return false;
    for (int i = 0; i < CLAUDE_KEY; i++) {
        char b[3] = {x[2 * i], x[2 * i + 1], 0};
        key[i] = (uint8_t)strtoul(b, NULL, 16);
    }
    return true;
}
