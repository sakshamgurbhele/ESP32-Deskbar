#include "ical.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_heap_caps.h"
#include "text.h"
#include "tz.h"

#define MAX_EXDATES 64
#define MAX_MOVED 400
#define MAX_STEPS 6000

typedef struct { int64_t wall; const char *tz; bool all_day; } when_t;  // wall clock in zone tz

typedef struct {
    uint32_t uid;
    char title[96], location[96], rule[160];
    when_t start, end, recur_id;
    bool has_start, has_end, has_recur, cancelled;
    int64_t dur;  // from DURATION, -1 when absent
    int64_t ex[MAX_EXDATES];
    int n_ex;
} ev_t;

typedef struct { uint32_t uid; int64_t at; } moved_t;

typedef struct {
    int64_t from, to;
    const char *tz;
    ical_event_t *out;
    int n, max;
    moved_t *moved;
    int n_moved;
} ctx_t;

static uint32_t hash(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

// joins folded lines in place; returns the next line and moves *p on
static char *next_line(char **p) {
    char *s = *p;
    if (!*s) return NULL;
    char *r = s, *w = s;
    for (;;) {
        while (*r && *r != '\n') {
            if (*r != '\r') *w++ = *r;
            r++;
        }
        if (!*r) break;
        r++;
        if (*r != ' ' && *r != '\t') break;
        r++;
    }
    *p = r;
    *w = 0;  // w <= r - 1 whenever a newline was eaten; at the end of the text it is the terminator
    return s;
}

static void unescape(const char *in, char *out, size_t n) {
    char tmp[256];
    size_t k = 0;
    for (; *in && k + 1 < sizeof(tmp); in++) {
        if (*in == '\\' && in[1]) {
            in++;
            if (*in == 'n' || *in == 'N') {
                tmp[k++] = '\n';
                continue;
            }
        }
        tmp[k++] = *in;
    }
    tmp[k] = 0;
    char *nl = strchr(tmp, '\n');  // first line only
    if (nl) *nl = 0;
    text_clean(tmp, out, n);
}

static bool parse_when(const char *v, const char *params, const char *own, when_t *w) {
    int y, mo, d, h = 0, mi = 0, s = 0;
    if (sscanf(v, "%4d%2d%2d", &y, &mo, &d) != 3 || mo < 1 || mo > 12 || d < 1 || d > 31) return false;
    w->all_day = v[8] != 'T';
    if (!w->all_day && sscanf(v + 9, "%2d%2d%2d", &h, &mi, &s) < 2) return false;
    w->wall = civil_days(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
    w->tz = own;
    if (!w->all_day && strlen(v) > 15 && v[15] == 'Z') {
        w->tz = "UTC0";
    } else if (!w->all_day && params) {
        const char *t = strstr(params, "TZID=");
        if (t) {
            char name[48];
            size_t k = 0;
            for (t += 5; *t && *t != ';' && k + 1 < sizeof(name); t++)
                if (*t != '"') name[k++] = *t;
            name[k] = 0;
            const char *rule = tz_posix(name);
            if (rule) w->tz = rule;
        }
    }
    return true;
}

static int64_t utc(const when_t *w) { return tz_to_utc(w->wall, w->tz); }

static int64_t parse_duration(const char *s) {
    int sign = *s == '-' ? -1 : 1;
    if (*s == '-' || *s == '+') s++;
    if (*s++ != 'P') return 0;
    int64_t total = 0;
    long n = 0;
    bool t = false;
    for (; *s; s++) {
        if (isdigit((unsigned char)*s)) n = n * 10 + (*s - '0');
        else if (*s == 'T') t = true;
        else {
            total += (int64_t)n * (*s == 'W' ? 604800 : *s == 'D' ? 86400 : *s == 'H' ? 3600 : *s == 'M' && t ? 60 : *s == 'S' ? 1 : 0);
            n = 0;
        }
    }
    return sign * total;
}

static void add(ctx_t *c, const ev_t *e, int64_t start, int64_t end) {
    if (start >= c->to || (end <= c->from && !(end == start && start >= c->from))) return;
    int i = c->n;
    while (i > 0 && c->out[i - 1].start > start) i--;
    if (i >= c->max) return;
    int keep = (c->n < c->max ? c->n : c->max - 1) - i;
    memmove(&c->out[i + 1], &c->out[i], keep * sizeof(c->out[0]));
    ical_event_t *o = &c->out[i];
    memset(o, 0, sizeof(*o));
    snprintf(o->title, sizeof(o->title), "%.47s", e->title[0] ? e->title : "(busy)");
    snprintf(o->location, sizeof(o->location), "%.31s", strncmp(e->location, "http", 4) ? e->location : "Online");
    o->start = start, o->end = end, o->all_day = e->start.all_day;
    if (c->n < c->max) c->n++;
}

// -- repeats -------------------------------------------------------------------
static bool rule_value(const char *rule, const char *key, char *out, size_t n) {
    size_t kl = strlen(key);
    for (const char *p = rule; p && *p; p = strchr(p, ';'), p = p ? p + 1 : NULL) {
        if (strncasecmp(p, key, kl) || p[kl] != '=') continue;
        p += kl + 1;
        size_t len = strcspn(p, ";");
        if (len >= n) len = n - 1;
        memcpy(out, p, len);
        out[len] = 0;
        return true;
    }
    out[0] = 0;
    return false;
}

static int weekday(const char *s) {
    static const char *const D[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
    for (int i = 0; i < 7; i++)
        if (!strncasecmp(s, D[i], 2)) return i;
    return -1;
}

static int days_in(int y, int m) {
    return (int)(civil_days(m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1, 1) - civil_days(y, m, 1));
}

// sets a bit per day of the month that BYDAY picks ("1MO", "-1FR", "TU")
static uint32_t month_days(const char *byday, int y, int m) {
    uint32_t set = 0;
    int dim = days_in(y, m), first = civil_weekday(civil_days(y, m, 1));
    for (const char *p = byday; p && *p; p = strchr(p, ','), p = p ? p + 1 : NULL) {
        char *e;
        long nth = strtol(p, &e, 10);
        int wd = weekday(e);
        if (wd < 0) continue;
        int d0 = 1 + (wd - first + 7) % 7, last = d0 + (dim - d0) / 7 * 7;
        if (!nth) for (int d = d0; d <= dim; d += 7) set |= 1u << d;
        else {
            long d = nth > 0 ? d0 + (nth - 1) * 7 : last + (nth + 1) * 7;
            if (d >= 1 && d <= dim) set |= 1u << d;
        }
    }
    return set;
}

typedef struct { ctx_t *c; const ev_t *e; int64_t len, until; long count, made; bool stop; } run_t;

static void occurrence(run_t *r, int64_t wall) {
    if (r->stop || wall < r->e->start.wall) return;
    if (r->count >= 0 && r->made >= r->count) {
        r->stop = true;
        return;
    }
    r->made++;
    ctx_t *c = r->c;
    if (wall < c->from - r->len - 2 * 86400) return;  // long before the window: no time zone sums needed
    int64_t s = tz_to_utc(wall, r->e->start.tz);
    if (s > r->until || s >= c->to) {
        r->stop = true;
        return;
    }
    for (int i = 0; i < r->e->n_ex; i++)
        if (r->e->ex[i] == s) return;
    for (int i = 0; i < c->n_moved; i++)
        if (c->moved[i].uid == r->e->uid && c->moved[i].at == s) return;
    add(c, r->e, s, tz_to_utc(wall + r->len, r->e->start.tz));  // wall clock, so a clock change doesn't move the end
}

static void expand_rule(ctx_t *c, const ev_t *e, int64_t len) {
    char v[96], byday[64], bymd[64], bymonth[40], freq[12];
    rule_value(e->rule, "FREQ", freq, sizeof(freq));
    rule_value(e->rule, "BYDAY", byday, sizeof(byday));
    rule_value(e->rule, "BYMONTHDAY", bymd, sizeof(bymd));
    rule_value(e->rule, "BYMONTH", bymonth, sizeof(bymonth));
    int every = rule_value(e->rule, "INTERVAL", v, sizeof(v)) ? atoi(v) : 1;
    if (every < 1) every = 1;
    run_t r = {.c = c, .e = e, .len = len, .until = INT64_MAX, .count = -1};
    if (rule_value(e->rule, "COUNT", v, sizeof(v))) r.count = atol(v);
    when_t u;
    if (rule_value(e->rule, "UNTIL", v, sizeof(v)) && parse_when(v, NULL, e->start.tz, &u)) r.until = utc(&u) + (u.all_day ? 86399 : 0);

    int64_t day0 = e->start.wall / 86400, tod = e->start.wall % 86400;
    // without a COUNT the early repeats don't matter: jump close to the window
    int64_t skip_to = r.count < 0 ? (c->from - len) / 86400 - 3 : day0;
    int y, m, d;
    civil_from_days(day0, &y, &m, &d);
    if (!strcasecmp(freq, "DAILY")) {
        int64_t k = skip_to > day0 ? (skip_to - day0) / every : 0;
        for (int i = 0; i < MAX_STEPS && !r.stop; i++, k++) {
            int64_t day = day0 + k * every;
            bool ok = !byday[0];
            for (const char *p = byday; !ok && p && *p; p = strchr(p, ','), p = p ? p + 1 : NULL) ok = weekday(p) == civil_weekday(day);
            if (ok) occurrence(&r, day * 86400 + tod);
            else if ((day - 2) * 86400 > c->to) break;
        }
    } else if (!strcasecmp(freq, "WEEKLY")) {
        uint8_t set = 0;
        for (const char *p = byday; p && *p; p = strchr(p, ','), p = p ? p + 1 : NULL)
            if (weekday(p) >= 0) set |= 1 << weekday(p);
        if (!set) set = 1 << civil_weekday(day0);
        int64_t week0 = day0 - civil_weekday(day0);
        int64_t k = skip_to > week0 ? (skip_to - week0) / 7 / every : 0;
        for (int i = 0; i < MAX_STEPS && !r.stop; i++, k++)
            for (int wd = 0; wd < 7; wd++)
                if (set & (1 << wd)) occurrence(&r, (week0 + k * every * 7 + wd) * 86400 + tod);
    } else if (!strcasecmp(freq, "MONTHLY") || !strcasecmp(freq, "YEARLY")) {
        bool yearly = !strcasecmp(freq, "YEARLY");
        for (int i = 0; i < 1500 && !r.stop; i++) {
            for (int mo = yearly ? 1 : m; mo <= (yearly ? 12 : m) && !r.stop; mo++) {
                bool use = !yearly || (!bymonth[0] && mo == m);
                for (const char *p = bymonth; yearly && !use && p && *p; p = strchr(p, ','), p = p ? p + 1 : NULL) use = atoi(p) == mo;
                if (!use) continue;
                int dim = days_in(y, mo);
                uint32_t set = 0;
                if (bymd[0]) {
                    for (const char *p = bymd; p && *p; p = strchr(p, ','), p = p ? p + 1 : NULL) {
                        int x = atoi(p);
                        if (x < 0) x += dim + 1;
                        if (x >= 1 && x <= dim) set |= 1u << x;
                    }
                } else if (byday[0]) {
                    set = month_days(byday, y, mo);
                } else if (d <= dim) {
                    set = 1u << d;
                }
                for (int x = 1; x <= dim; x++)
                    if (set & (1u << x)) occurrence(&r, civil_days(y, mo, x) * 86400 + tod);
            }
            if (civil_days(y, 1, 1) * 86400 > c->to) break;
            if (yearly) y += every;
            else {
                m += every;
                while (m > 12) m -= 12, y++;
            }
        }
    } else {
        occurrence(&r, e->start.wall);
    }
}

static void finish(ctx_t *c, const ev_t *e, bool collect) {
    if (!e->has_start) return;
    if (collect) {
        if (e->has_recur && c->n_moved < MAX_MOVED) c->moved[c->n_moved++] = (moved_t){e->uid, utc(&e->recur_id)};
        return;
    }
    if (e->cancelled) return;
    int64_t s = utc(&e->start), len;
    bool same = e->start.all_day || e->start.tz == e->end.tz;
    if (e->has_end) len = same ? e->end.wall - e->start.wall : utc(&e->end) - s;
    else len = e->dur >= 0 ? e->dur : e->start.all_day ? 86400 : 0;
    if (len < 0) len = 0;
    if (e->rule[0] && !e->has_recur) expand_rule(c, e, len);
    else add(c, e, s, e->has_end && !e->start.all_day ? utc(&e->end) : tz_to_utc(e->start.wall + len, e->start.tz));
}

// One pass over the file. The first only notes which single repeats were moved
// or cancelled, so the second can leave them out of their series.
static void pass(ctx_t *c, char *text, ev_t *e, bool collect) {
    bool in = false;
    int depth = 0;
    for (char *p = text, *line; (line = next_line(&p));) {
        char *colon = NULL;
        bool q = false;
        for (char *s = line; *s; s++) {
            if (*s == '"') q = !q;
            else if (*s == ':' && !q) {
                colon = s;
                break;
            }
        }
        if (colon) {
            *colon = 0;
            char *val = colon + 1, *params = strchr(line, ';');
            if (params) *params = 0;
#define IS(k) (!strcasecmp(line, k))
            const char *par = params ? params + 1 : NULL;
            if (IS("BEGIN")) {
                if (!in && !strcasecmp(val, "VEVENT")) {
                    memset(e, 0, sizeof(*e));
                    e->dur = -1;
                    in = true, depth = 0;
                } else if (in) depth++;
            } else if (IS("END")) {
                if (in && depth) depth--;
                else if (in) {
                    in = false;
                    finish(c, e, collect);
                }
            } else if (in && !depth) {
                if (IS("UID")) e->uid = hash(val);
                else if (IS("SUMMARY")) unescape(val, e->title, sizeof(e->title));
                else if (IS("LOCATION")) unescape(val, e->location, sizeof(e->location));
                else if (IS("DTSTART")) e->has_start = parse_when(val, par, c->tz, &e->start);
                else if (IS("DTEND")) e->has_end = parse_when(val, par, c->tz, &e->end);
                else if (IS("DURATION")) e->dur = parse_duration(val);
                else if (IS("RRULE")) snprintf(e->rule, sizeof(e->rule), "%s", val);
                else if (IS("RECURRENCE-ID")) e->has_recur = parse_when(val, par, c->tz, &e->recur_id);
                else if (IS("STATUS")) e->cancelled = !strcasecmp(val, "CANCELLED");
                else if (IS("EXDATE")) {
                    for (char *v = val; v && *v; v = strchr(v, ','), v = v ? v + 1 : NULL) {
                        when_t w;
                        char one[24];
                        snprintf(one, sizeof(one), "%.*s", (int)strcspn(v, ","), v);
                        if (e->n_ex < MAX_EXDATES && parse_when(one, par, c->tz, &w)) e->ex[e->n_ex++] = utc(&w);
                    }
                }
            }
            if (params) *params = ';';
            *colon = ':';
        }
        // next_line cut the text here; put a newline back so the second pass sees it.
        // (Folded lines were squeezed together: fill what's left with newlines.)
        for (char *s = line + strlen(line); s < p; s++) *s = '\n';
    }
}

int ical_expand(char *text, int64_t from, int64_t to, const char *posix, ical_event_t *out, int max) {
    ctx_t c = {.from = from, .to = to, .tz = posix ? posix : "UTC0", .out = out, .max = max};
    c.moved = heap_caps_malloc(MAX_MOVED * sizeof(moved_t), MALLOC_CAP_SPIRAM);
    ev_t *e = heap_caps_malloc(sizeof(ev_t), MALLOC_CAP_SPIRAM);
    if (c.moved && e) {
        pass(&c, text, e, true);
        pass(&c, text, e, false);
    }
    free(c.moved);
    free(e);
    return c.n;
}
