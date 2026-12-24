// The bar's own drawing code, made for its wide 640 x 172 screen: smooth shapes,
// real fonts at any size, soft gradients. Draws into a 32-bit picture in PSRAM;
// board.c turns, dithers and sends it. Plain C, so the Mac can draw it too.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GW 640
#define GH 172
// The browser draws the same screens sharper: with GS 2 the picture has 1280 x 344 pixels.
// Everything below still counts in the bar's 640 x 172, except where it says pixels.
#ifndef GS
#define GS 1
#endif
#define PW (GW * GS)
#define PH (GH * GS)

typedef enum { F_MED, F_BOLD } font_t;
typedef enum { A_LEFT, A_MID, A_RIGHT } align_t;

extern uint32_t *g_px;        // PW x PH pixels, 0x00RRGGBB
bool g_init(const uint8_t *medium_ttf, const uint8_t *bold_ttf);
void g_origin(float x, float y);                 // added to everything drawn after it (sliding screens)
void g_clip(int x0, int y0, int x1, int y1);     // in pixels; g_clip(0, 0, PW, PH) for all
void g_fade(float a);                            // multiplies the opacity of everything drawn after it

uint32_t g_mix(uint32_t a, uint32_t b, float t);
void g_vgrad(int y0, int y1, uint32_t top, uint32_t bottom);  // full width
void g_rect(float x, float y, float w, float h, uint32_t c, float a);
void g_rrect(float x, float y, float w, float h, float r, uint32_t c, float a);
void g_circle(float x, float y, float r, uint32_t c, float a);
void g_glow(float x, float y, float r, uint32_t c, float a);          // soft light, fades to nothing at r
void g_ellipse(float x, float y, float rx, float ry, float rot, uint32_t c, float a);
void g_limb(float x0, float y0, float r0, float x1, float y1, float r1, uint32_t c, float a);  // tapered capsule
void g_crescent(float x, float y, float r, uint32_t c, float a);
void g_cloud(float x, float y, float s, uint32_t c, float a);          // one even shape, however see-through
void g_tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c, float a);
void g_arc(float x, float y, float r, float width, float from, float to, uint32_t c, float a);  // turns, 0 = top, clockwise, round ends

void g_land(float (*top)(float x, int k), int k, uint32_t c);          // everything below a line, over the whole width

void g_image(const uint32_t *px, int n, float x, float y, float a);     // n x n pixels from picture.c, whole pixels only

bool g_has(font_t f, uint32_t letter);  // the font can draw it
float g_text_w(font_t f, float size, const char *s);
// y is the baseline. Returns the width drawn. max_w > 0 cuts with "..." to fit.
float g_text(font_t f, float size, float x, float y, align_t al, uint32_t c, float a, const char *s, float max_w);
float g_textf(font_t f, float size, float x, float y, align_t al, uint32_t c, float a, const char *fmt, ...) __attribute__((format(printf, 8, 9)));
