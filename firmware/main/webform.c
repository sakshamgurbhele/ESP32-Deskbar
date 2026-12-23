// Small text helpers for the setup page. Plain C, no ESP-IDF, so tests/ can run them on a Mac.

#include "webform.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int webform_escape(char *out, size_t n, const char *in) {
    size_t o = 0;
    for (; *in && o + 7 < n; in++) {
        const char *r = NULL;
        switch (*in) {
            case '&': r = "&amp;"; break;
            case '<': r = "&lt;"; break;
            case '>': r = "&gt;"; break;
            case '"': r = "&quot;"; break;
            case '\'': r = "&#39;"; break;
        }
        if (r) {
            size_t l = strlen(r);
            memcpy(out + o, r, l);
            o += l;
        } else {
            out[o++] = *in;
        }
    }
    out[o] = 0;
    return (int)o;
}

void webform_value(const char *body, const char *key, char *out, size_t n) {
    out[0] = 0;
    size_t kl = strlen(key);
    for (const char *p = body; p && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL) {
        if (strncmp(p, key, kl) || p[kl] != '=') continue;
        p += kl + 1;
        size_t i = 0;
        while (*p && *p != '&' && i + 1 < n) {
            char c = *p++;
            if (c == '+') {
                c = ' ';
            } else if (c == '%' && isxdigit((unsigned char)p[0]) && isxdigit((unsigned char)p[1])) {
                char hx[3] = {p[0], p[1], 0};
                c = (char)strtol(hx, NULL, 16);
                p += 2;
            }
            out[i++] = c;
        }
        out[i] = 0;
        return;
    }
}

bool webform_is_ical(const char *l) {
    return !strncmp(l, "https://", 8) && (strstr(l, "/ical/") || strstr(l, ".ics"));
}
