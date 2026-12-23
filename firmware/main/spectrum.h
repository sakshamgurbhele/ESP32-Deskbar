// Sound into visualiser bars: Hann window, 512-point FFT, 14 bands spaced
// evenly on a log scale from 80 Hz to 7 kHz, a treble lift (sound in a room
// falls off fast above 1 kHz), automatic gain, and bars that jump up quickly
// and fall slowly. Plain C, tested on the Mac (tests/run.sh).
#pragma once

#include <stdint.h>

#define SPEC_N 512
#define SPEC_BANDS 14

typedef struct {
    float re[SPEC_N], im[SPEC_N];
    float window[SPEC_N];
    float bar[SPEC_BANDS];  // what the bars show, 0..1
    float peak_db;          // loudest band lately (automatic gain)
    float last_db;          // loudest band in the last frame, for calibration
    float tilt;             // dB per octave added above 500 Hz (and taken off below)
    int rate;
} spectrum_t;

void spectrum_init(spectrum_t *s, int sample_rate);

// samples: SPEC_N mono samples. Fills out[SPEC_BANDS] with 0..1.
void spectrum_run(spectrum_t *s, const int16_t *samples, float out[SPEC_BANDS]);

// The low edge of band i in Hz (band SPEC_BANDS is the top edge), for tests.
float spectrum_band_hz(int i);
