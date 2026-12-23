// The USB cable as a small debug console (tools/bar.py talks to it).
#pragma once
#include <stdbool.h>
#include <stdint.h>

void console_start(void);

// in main.c
bool app_lock(int ms);               // around anything in screens.h, cat.h or g_px
void app_unlock(void);
void app_turn_side_around(void);     // the BOOT + PWR gesture
void app_preview(bool on);           // show the screens although Wi-Fi isn't set up
void app_timing(float *draw_ms, float *send_ms, float *frame_ms);
const uint32_t *app_picture(void);   // the last finished picture (hold app_lock)
