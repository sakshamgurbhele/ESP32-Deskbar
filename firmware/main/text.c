#include "text.h"

#include <string.h>

// Keeps what the Montserrat fonts can draw (Latin letters with their accents,
// the usual punctuation) and drops the rest (emoji, other scripts).
void text_clean(const char *in, char *out, size_t n) {
    if (!n) return;
    size_t pos = 0;
    const unsigned char *p = (const unsigned char *)(in ? in : "");
    while (*p) {
        unsigned char c = *p;
        if (c < 0x80) {
            if (pos + 1 >= n) break;
            out[pos++] = c < 0x20 ? ' ' : (char)c;
            p++;
            continue;
        }
        int len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        unsigned cp = len == 1 ? 0 : c & (0xFF >> (len + 1));
        for (int i = 1; i < len; i++) {
            if ((p[i] & 0xC0) != 0x80) {
                len = i, cp = 0;
                break;
            }
            cp = cp << 6 | (p[i] & 0x3F);
        }
        const char *as = NULL;
        switch (cp) {
            case 0xA0: case 0x2009: case 0x202F: as = " "; break;
            case 0x2010: case 0x2011: case 0x2212: as = "-"; break;
            case 0x2190: case 0x2192: as = "-"; break;
            default: break;
        }
        bool keep = (cp >= 0xA1 && cp <= 0x17F && cp != 0xAD) || (cp >= 0x218 && cp <= 0x21B) || cp == 0x2013 || cp == 0x2014 ||
                    cp == 0x2018 || cp == 0x2019 || cp == 0x201C || cp == 0x201D || cp == 0x2022 || cp == 0x2026 || cp == 0x20AC;
        size_t add = as ? 1 : keep ? (size_t)len : 0;
        if (pos + add >= n) break;
        memcpy(out + pos, as ? as : (const char *)p, add);
        pos += add, p += len;
    }
    out[pos] = 0;
}
