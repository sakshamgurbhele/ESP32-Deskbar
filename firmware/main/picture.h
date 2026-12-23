// Album covers and club crests: turns a downloaded PNG or JPEG into a small square
// picture the screens can draw. Plain C, tested on the Mac with broken files too.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct { int w, h; uint8_t *rgba; } pic_t;

// want: the size it will be shown at, so a big JPEG isn't unpacked at full size.
bool pic_open(const uint8_t *data, int len, int want, pic_t *p);
void pic_close(pic_t *p);
// n x n pixels, 0xAARRGGBB with the colour already multiplied by the opacity.
// The middle square is used when the picture isn't square.
void pic_square(const pic_t *p, int n, uint32_t *out);
// The picture's main colour, bright enough to light a dark screen.
uint32_t pic_tint(const uint32_t *px, int n);
