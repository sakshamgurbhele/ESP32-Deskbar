// The bar's two microphones (ES7210) feeding the music visualiser.
//
// They are only switched on while something asks for them (the Music screen
// showing a song) and the screen is on. Each 32 ms of sound becomes 14 bar
// heights (spectrum.c) and is then thrown away: nothing is stored or sent.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "spectrum.h"

void mic_start(void);             // starts the (idle) task; the hardware is set up on first use
void mic_want(bool on);           // the visualiser would like sound (UI, any task)
void mic_allow(bool on);          // false while the screen is off or face down (main loop)
bool mic_levels(float out[SPEC_BANDS]);  // the latest bars; false if the mics aren't running
bool mic_active(void);
float mic_last_db(void);          // loudest band in the last frame (calibration, USB console)
void mic_test(int ms);            // USB console: run the mics for this long whatever the screen shows
int mic_raw(int16_t *stereo, int frames, int timeout_ms);  // USB console: copy raw samples (L,R,L,R..)
