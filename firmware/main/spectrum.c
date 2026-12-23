#include "spectrum.h"

#include <math.h>
#include <string.h>

#define LOW_HZ 80.0f
#define HIGH_HZ 7000.0f
#define RANGE_DB 42.0f     // at most this many dB between an empty bar and a full one
#define MIN_SPAN_DB 18.0f  // at least this many, so a soft sound doesn't fill every bar
#define TILT_DB_OCT 6.0f   // treble lift, chosen by replaying recordings from the bar
#define NOISE_DB (-66.0f)  // a quiet room on the bar's mics at 30 dB gain reads -70..-78: empty bars
#define PI_F 3.14159265f

float spectrum_band_hz(int i) { return LOW_HZ * powf(HIGH_HZ / LOW_HZ, (float)i / SPEC_BANDS); }

void spectrum_init(spectrum_t *s, int sample_rate) {
    memset(s, 0, sizeof(*s));
    s->rate = sample_rate;
    s->tilt = TILT_DB_OCT;
    s->peak_db = NOISE_DB;
    s->last_db = -120;
    for (int i = 0; i < SPEC_N; i++) s->window[i] = 0.5f - 0.5f * cosf(2 * PI_F * i / (SPEC_N - 1));
}

static void fft(float *re, float *im, int n) {  // in place, radix 2
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i];
            re[i] = re[j], re[j] = t;
            t = im[i];
            im[i] = im[j], im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float a = -2 * PI_F / len, wr = cosf(a), wi = sinf(a);
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int k = 0; k < len / 2; k++) {
                int p = i + k, q = p + len / 2;
                float tr = re[q] * cr - im[q] * ci, ti = re[q] * ci + im[q] * cr;
                re[q] = re[p] - tr, im[q] = im[p] - ti;
                re[p] += tr, im[p] += ti;
                float nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

void spectrum_run(spectrum_t *s, const int16_t *x, float out[SPEC_BANDS]) {
    float mean = 0;
    for (int i = 0; i < SPEC_N; i++) mean += x[i];
    mean /= SPEC_N;  // drop any DC offset from the microphones
    for (int i = 0; i < SPEC_N; i++) {
        s->re[i] = (x[i] - mean) / 32768.0f * s->window[i];
        s->im[i] = 0;
    }
    fft(s->re, s->im, SPEC_N);

    // band level in dB full scale: a full-scale sine reads about 0 dB in its band
    float db[SPEC_BANDS], loudest = -120;
    float hz_per_bin = (float)s->rate / SPEC_N;
    for (int b = 0; b < SPEC_BANDS; b++) {
        int lo = (int)(spectrum_band_hz(b) / hz_per_bin + 0.5f);
        int hi = (int)(spectrum_band_hz(b + 1) / hz_per_bin + 0.5f);
        if (lo < 1) lo = 1;
        if (hi <= lo) hi = lo + 1;
        if (hi > SPEC_N / 2) hi = SPEC_N / 2;
        float p = 0;
        for (int k = lo; k < hi; k++) {
            float m = (s->re[k] * s->re[k] + s->im[k] * s->im[k]);
            if (m > p) p = m;  // the strongest bin, so wide high bands don't swamp narrow low ones
        }
        float amp = sqrtf(p) / (SPEC_N / 4.0f);  // Hann window halves the amplitude
        float mid = sqrtf(spectrum_band_hz(b) * spectrum_band_hz(b + 1));
        db[b] = 20 * log10f(amp + 1e-7f) + s->tilt * log2f(mid / 500.0f);
        if (db[b] > loudest) loudest = db[b];
    }
    s->last_db = loudest;

    // automatic gain: follow the loudest band up at once, let it fall about 4 dB a second.
    // Bars run from `floor` (empty) to the peak (full); the floor never drops into room noise.
    s->peak_db = loudest > s->peak_db ? loudest : s->peak_db - 0.13f;
    if (s->peak_db < NOISE_DB) s->peak_db = NOISE_DB;
    float floor_db = s->peak_db - RANGE_DB;
    if (floor_db < NOISE_DB) floor_db = NOISE_DB;
    float span = s->peak_db - floor_db;
    if (span < MIN_SPAN_DB) span = MIN_SPAN_DB;

    for (int b = 0; b < SPEC_BANDS; b++) {
        float v = (db[b] - floor_db) / span;
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        s->bar[b] = v > s->bar[b] ? v * 0.7f + s->bar[b] * 0.3f : s->bar[b] * 0.82f + v * 0.18f;
        out[b] = s->bar[b];
    }
}
