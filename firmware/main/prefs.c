#include "prefs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

prefs_t g_prefs;

static const char *const PAGE[PREF_PAGES] = {"home", "calendar", "weather", "claude", "focus", "football", "planes", "music"};
static const struct { const char *key; size_t at; int32_t first, low, high; } T[] = {
#define X(name, first, low, high) {#name, offsetof(prefs_t, name), first, low, high},
    PREF_NUMBERS(X)
#undef X
};
#define MANY (sizeof(T) / sizeof(T[0]))
static int32_t *num(size_t i) { return (int32_t *)((char *)&g_prefs + T[i].at); }

const char *prefs_page_name(int p) { return p >= 0 && p < PREF_PAGES ? PAGE[p] : ""; }
int prefs_page(const char *name) {
    for (int i = 0; i < PREF_PAGES; i++)
        if (!strcmp(PAGE[i], name)) return i;
    return -1;
}

static bool set_pages(const char *v) {      // "home,music,weather": Home has to be there, nothing twice
    uint8_t page[PREF_PAGES] = {0}, n = 0;
    int8_t slot[PREF_PAGES];
    memset(slot, -1, sizeof(slot));
    for (const char *p = v; *p;) {
        char one[12];
        size_t len = strcspn(p, ",");
        if (!len || len >= sizeof(one) || n == PREF_PAGES) return false;
        memcpy(one, p, len), one[len] = 0;
        int k = prefs_page(one);
        if (k < 0 || slot[k] >= 0) return false;
        slot[k] = (int8_t)n, page[n++] = (uint8_t)k;
        p += len;
        if (*p == ',' && !*++p) return false;
    }
    if (slot[0] < 0) return false;
    memcpy(g_prefs.page, page, sizeof(page)), memcpy(g_prefs.slot, slot, sizeof(slot)), g_prefs.n = n;
    return true;
}
static int pages_text(char *o, size_t n) {
    int at = 0;
    for (int i = 0; i < g_prefs.n && at < (int)n; i++) at += snprintf(o + at, n - at, "%s%s", i ? "," : "", PAGE[g_prefs.page[i]]);
    return at;
}

void prefs_reset(void) {
    memset(&g_prefs, 0, sizeof(g_prefs));
    for (size_t i = 0; i < MANY; i++) *num(i) = T[i].first;
    set_pages("home,calendar,weather,claude,focus,football,planes,music");
}

bool prefs_set(const char *key, const char *v) {
    if (!strcmp(key, "pages")) return set_pages(v);
    if (!strcmp(key, "name")) {             // letters the bar can draw, and nothing that would break the list
        size_t len = strlen(v);
        if (len >= sizeof(g_prefs.name)) return false;
        for (const char *p = v; *p; p++)
            if ((uint8_t)*p < 32 || (uint8_t)*p > 126 || *p == '"' || *p == '\\') return false;
        memcpy(g_prefs.name, v, len + 1);
        return true;
    }
    for (size_t i = 0; i < MANY; i++)
        if (!strcmp(T[i].key, key)) {
            char *end;
            long n = strtol(v, &end, 10);
            if (end == v || *end || n < T[i].low || n > T[i].high) return false;
            *num(i) = (int32_t)n;
            return true;
        }
    return false;
}

void prefs_read(const char *text) {
    char line[128];
    while (*text) {
        size_t len = strcspn(text, "\n");
        if (len < sizeof(line)) {
            memcpy(line, text, len), line[len] = 0;
            char *eq = strchr(line, '=');
            if (eq) *eq = 0, prefs_set(line, eq + 1);
        }
        text += len;
        if (*text) text++;
    }
}

int prefs_text(char *o, size_t n) {
    prefs_t was = g_prefs;
    int at = 0;
    if (n) *o = 0;
    for (size_t i = 0; i < MANY && at < (int)n; i++)
        if (*num(i) != T[i].first) at += snprintf(o + at, n - at, "%s=%d\n", T[i].key, (int)*num(i));
    if (was.name[0] && at < (int)n) at += snprintf(o + at, n - at, "name=%s\n", was.name);
    bool usual = was.n == PREF_PAGES;
    for (int i = 0; i < was.n; i++) usual &= was.page[i] == i;
    if (!usual && at < (int)n) {
        at += snprintf(o + at, n - at, "pages=");
        if (at < (int)n) at += pages_text(o + at, n - at);
        if (at < (int)n) at += snprintf(o + at, n - at, "\n");
    }
    return at;
}

int prefs_json(char *o, size_t n) {
    int at = snprintf(o, n, "{");
    for (size_t i = 0; i < MANY && at < (int)n; i++) at += snprintf(o + at, n - at, "\"%s\":%d,", T[i].key, (int)*num(i));
    if (at < (int)n) at += snprintf(o + at, n - at, "\"name\":\"");
    for (const char *p = g_prefs.name; *p && at < (int)n; p++) at += snprintf(o + at, n - at, *p == '<' ? "\\u003c" : "%c", *p);
    if (at < (int)n) at += snprintf(o + at, n - at, "\",\"pages\":\"");
    if (at < (int)n) at += pages_text(o + at, n - at);
    if (at < (int)n) at += snprintf(o + at, n - at, "\"}");
    return at;
}

bool prefs_night(int h, int m) {
    int t = h * 60 + m, a = g_prefs.sleep_from, b = g_prefs.sleep_to;
    if (h < 0 || a == b) return false;
    return a < b ? t >= a && t < b : t >= a || t < b;   // most nights go past midnight
}
