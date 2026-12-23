// Replay a raw recording from the bar (bar.py micraw: 16 kHz stereo s16) through
// spectrum.c and print the bars, to tune the visualiser on the Mac.
//   cc -O1 -Imain tests/spectrum_replay.c main/spectrum.c -lm -o build-host/replay
//   build-host/replay capture.raw [tilt dB/octave]
#include <stdio.h>
#include <stdlib.h>
#include "spectrum.h"

int main(int argc, char **argv) {
    if (argc < 2) return fprintf(stderr, "usage: replay file.raw [tilt]\n"), 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return perror(argv[1]), 1;
    static spectrum_t sp;
    spectrum_init(&sp, 16000);
    if (argc > 2) sp.tilt = (float)atof(argv[2]);
    int16_t st[SPEC_N * 2], mono[SPEC_N];
    float bars[SPEC_BANDS], sum[SPEC_BANDS] = {0};
    int frames = 0;
    while (fread(st, sizeof(st), 1, f) == 1) {
        for (int i = 0; i < SPEC_N; i++) mono[i] = (int16_t)((st[2 * i] + st[2 * i + 1]) / 2);
        spectrum_run(&sp, mono, bars);
        char line[SPEC_BANDS + 1];
        for (int b = 0; b < SPEC_BANDS; b++) line[b] = " .:-=+*#%@"[(int)(bars[b] * 9.99f)], sum[b] += bars[b];
        line[SPEC_BANDS] = 0;
        if (frames % 3 == 0) printf("%6.1f dB |%s|\n", sp.last_db, line);
        frames++;
    }
    printf("average  |");
    for (int b = 0; b < SPEC_BANDS; b++) printf("%c", " .:-=+*#%@"[(int)(sum[b] / frames * 9.99f)]);
    printf("|  (%d frames)\n", frames);
    return 0;
}
