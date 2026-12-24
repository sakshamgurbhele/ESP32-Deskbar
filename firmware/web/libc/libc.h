// The few library functions the bar's drawing code uses, for the browser (libc.c).
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#ifndef NULL
#define NULL ((void *)0)
#endif
#define assert(x) ((void)0)
#define __STRING_H
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
void *memchr(const void *, int, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
char *strcat(char *, const char *);
char *strchr(const char *, int);
char *strrchr(const char *, int);
char *strstr(const char *, const char *);
char *strpbrk(const char *, const char *);
size_t strspn(const char *, const char *);
size_t strcspn(const char *, const char *);
int atoi(const char *);
long strtol(const char *, char **, int);
unsigned long strtoul(const char *, char **, int);
long long strtoll(const char *, char **, int);
void *malloc(size_t);
void *calloc(size_t, size_t);
void free(void *);
int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf(char *, size_t, const char *, va_list);
int sscanf(const char *, const char *, ...) __attribute__((format(scanf, 2, 3)));
static inline int abs(int v) { return v < 0 ? -v : v; }
static inline long labs(long v) { return v < 0 ? -v : v; }
#define M_PI 3.14159265358979323846
#define NAN __builtin_nanf("")
#define INFINITY __builtin_inff()
#define isfinite(x) __builtin_isfinite(x)
#define isnan(x) __builtin_isnan(x)
#define FROM_JS(name) __attribute__((import_module("js"), import_name(#name)))
FROM_JS(sin) float sinf(float);
FROM_JS(cos) float cosf(float);
FROM_JS(acos) float acosf(float);
FROM_JS(atan2) float atan2f(float, float);
FROM_JS(exp) float expf(float);
FROM_JS(pow) float powf(float, float);
FROM_JS(fmod) float fmodf(float, float);
FROM_JS(cos) double cos(double);
FROM_JS(acos) double acos(double);
FROM_JS(pow) double pow(double, double);
FROM_JS(fmod) double fmod(double, double);
static inline float fabsf(float v) { return __builtin_fabsf(v); }
static inline double fabs(double v) { return __builtin_fabs(v); }
static inline float sqrtf(float v) { return __builtin_sqrtf(v); }
static inline double sqrt(double v) { return __builtin_sqrt(v); }
static inline float floorf(float v) { return __builtin_floorf(v); }
static inline double floor(double v) { return __builtin_floor(v); }
static inline float ceilf(float v) { return __builtin_ceilf(v); }
static inline double ceil(double v) { return __builtin_ceil(v); }
static inline float fminf(float a, float b) { return a < b ? a : b; }
static inline float fmaxf(float a, float b) { return a > b ? a : b; }
static inline float roundf(float v) { return v < 0 ? -floorf(.5f - v) : floorf(v + .5f); }
static inline long lroundf(float v) { return (long)roundf(v); }
static inline long lround(double v) { return (long)(v < 0 ? -floor(.5 - v) : floor(v + .5)); }
