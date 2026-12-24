#include "libc.h"
// Built with -mbulk-memory, so copying and filling are single instructions.
extern unsigned char __heap_base;

void *memcpy(void *d, const void *s, size_t n) {
    __asm__("local.get %0\nlocal.get %1\nlocal.get %2\nmemory.copy 0, 0" : : "r"(d), "r"(s), "r"(n) : "memory");
    return d;
}
void *memmove(void *d, const void *s, size_t n) { return memcpy(d, s, n); }   // memory.copy minds the overlap
void *memset(void *d, int c, size_t n) {
    __asm__("local.get %0\nlocal.get %1\nlocal.get %2\nmemory.fill 0" : : "r"(d), "r"(c), "r"(n) : "memory");
    return d;
}
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    for (; n--; x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
void *memchr(const void *a, int c, size_t n) {
    for (const uint8_t *x = a; n--; x++) if (*x == (uint8_t)c) return (void *)x;
    return NULL;
}
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return (size_t)(p - s); }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (uint8_t)*a - (uint8_t)*b; }
int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) if (*a != *b || !*a) return (uint8_t)*a - (uint8_t)*b;
    return 0;
}
char *strcpy(char *d, const char *s) { memcpy(d, s, strlen(s) + 1); return d; }
char *strncpy(char *d, const char *s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return NULL; } }
char *strrchr(const char *s, int c) { const char *r = NULL; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
char *strstr(const char *s, const char *w) { size_t n = strlen(w); for (; *s || !n; s++) { if (!strncmp(s, w, n)) return (char *)s; if (!*s) break; } return NULL; }
size_t strspn(const char *s, const char *of) { size_t n = 0; while (s[n] && strchr(of, s[n])) n++; return n; }
size_t strcspn(const char *s, const char *of) { size_t n = 0; while (s[n] && !strchr(of, s[n])) n++; return n; }
char *strpbrk(const char *s, const char *of) { s += strcspn(s, of); return *s ? (char *)s : NULL; }

long long strtoll(const char *s, char **end, int base) {
    const char *p = s;
    while (*p == ' ' || (*p >= 9 && *p <= 13)) p++;
    int neg = *p == '-';
    if (*p == '-' || *p == '+') p++;
    if (base == 16 && p[0] == '0' && (p[1] | 32) == 'x') p += 2;
    if (!base) base = 10;
    long long v = 0;
    const char *first = p;
    for (;; p++) {
        int d = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'z' ? (*p | 32) - 'a' + 10 : 99;
        if (d >= base) break;
        v = v * base + d;
    }
    if (end) *end = (char *)(p == first ? s : p);
    return neg ? -v : v;
}
long strtol(const char *s, char **end, int base) { return (long)strtoll(s, end, base); }
unsigned long strtoul(const char *s, char **end, int base) { return (unsigned long)strtoll(s, end, base); }
int atoi(const char *s) { return (int)strtoll(s, NULL, 10); }

// Blocks come in powers of two and go back on a list of their size.
static union block { union block *next; uint64_t align; } *s_free[28];
static uint8_t *s_top;
void *malloc(size_t n) {
    int k = 4;
    while (((size_t)1 << k) < n + 8) k++;
    if (k >= 28) return NULL;
    uint8_t *b = (uint8_t *)s_free[k];
    if (b) s_free[k] = s_free[k]->next;
    else {
        if (!s_top) s_top = (uint8_t *)(((uintptr_t)&__heap_base + 15) & ~(uintptr_t)15);
        b = s_top, s_top += (size_t)1 << k;
        size_t have = __builtin_wasm_memory_size(0) * 65536;
        if ((size_t)s_top > have && __builtin_wasm_memory_grow(0, ((size_t)s_top - have + 65535) / 65536) == (size_t)-1) { s_top = b; return NULL; }
    }
    *(uint32_t *)b = (uint32_t)k;
    return b + 8;
}
void *calloc(size_t n, size_t s) { void *p = malloc(n * s); return p ? memset(p, 0, n * s) : p; }
void free(void *p) {
    if (!p) return;
    union block *b = (union block *)((uint8_t *)p - 8);
    int k = (int)*(uint32_t *)b;
    b->next = s_free[k], s_free[k] = b;
}

// %s %d %u %lld %x %c %f with width, precision, 0, + and -: what the screens use.
int vsnprintf(char *o, size_t n, const char *f, va_list ap) {
    size_t at = 0;
#define PUT(c) do { if (at + 1 < n) o[at] = (c); at++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        int zero = 0, plus = 0, left = 0, wide = 0, prec = -1, longs = 0;
        for (f++;; f++) {
            if (*f == '0') zero = 1; else if (*f == '+') plus = 1; else if (*f == '-') left = 1; else if (*f != ' ') break;
        }
        if (*f == '*') wide = va_arg(ap, int), f++; else while (*f >= '0' && *f <= '9') wide = wide * 10 + *f++ - '0';
        if (*f == '.') { f++, prec = 0; if (*f == '*') prec = va_arg(ap, int), f++; else while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0'; }
        while (*f == 'l' || *f == 'h' || *f == 'z') longs += *f++ == 'l';
        char t[48], *s = t;
        int len = 0;
        char sign = 0;
        if (*f == 's') {
            s = va_arg(ap, char *);
            while (s[len] && (prec < 0 || len < prec)) len++;
            zero = 0;
        } else if (*f == 'c') t[len++] = (char)va_arg(ap, int);
        else if (*f == '%') t[len++] = '%';
        else if (*f == 'f' || *f == 'd' || *f == 'i' || *f == 'u' || *f == 'x' || *f == 'X') {
            uint64_t v, frac = 0;
            int digits = 0, base = (*f | 32) == 'x' ? 16 : 10;
            if (*f == 'f') {
                double d = va_arg(ap, double);
                if (d < 0) sign = '-', d = -d;
                digits = prec < 0 ? 6 : prec;
                double p = 1;
                for (int i = 0; i < digits; i++) p *= 10;
                d = d * p + .5;
                v = (uint64_t)d, frac = v % (uint64_t)p, v /= (uint64_t)p;
            } else if (*f == 'd' || *f == 'i') {
                int64_t d = longs > 1 ? va_arg(ap, long long) : va_arg(ap, int);
                if (d < 0) sign = '-', d = -d;
                v = (uint64_t)d;
            } else v = longs > 1 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned);
            if (plus && !sign) sign = '+';
            s = t + sizeof(t);
            for (int i = 0; i < digits; i++, frac /= 10) *--s = (char)('0' + frac % 10);
            if (digits) *--s = '.';
            do *--s = "0123456789abcdef"[v % base]; while (v /= base);
            len = (int)(t + sizeof(t) - s);
        }
        int pad = wide - len - (sign != 0);
        if (!left && !zero) while (pad-- > 0) PUT(' ');
        if (sign) PUT(sign);
        if (!left && zero) while (pad-- > 0) PUT('0');
        for (int i = 0; i < len; i++) PUT(s[i]);
        if (left) while (pad-- > 0) PUT(' ');
    }
    if (n) o[at < n ? at : n - 1] = 0;
    return (int)at;
}
int snprintf(char *o, size_t n, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    int r = vsnprintf(o, n, f, ap);
    va_end(ap);
    return r;
}
int sscanf(const char *s, const char *f, ...) {   // whole numbers with fixed characters between them
    va_list ap;
    int got = 0;
    va_start(ap, f);
    for (; *f; f++) {
        if (*f != '%') { if (*s++ != *f) break; continue; }
        int wide = 0, l = 0;
        for (f++; *f >= '0' && *f <= '9'; f++) wide = wide * 10 + *f - '0';
        while (*f == 'l') l++, f++;
        char t[24], *end;
        int k = 0;
        while (k < 23 && s[k] && (!wide || k < wide)) t[k] = s[k], k++;
        t[k] = 0;
        long long v = strtoll(t, &end, 10);
        if (end == t) break;
        if (l > 1) *va_arg(ap, long long *) = v; else *va_arg(ap, int *) = (int)v;
        s += end - t, got++;
    }
    va_end(ap);
    return got;
}
