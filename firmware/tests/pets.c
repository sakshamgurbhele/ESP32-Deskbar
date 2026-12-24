// Draws every pet in every coat and pose, to check them by eye: build-host/pets <folder>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cat.h"
#include "gfx.h"
#include "prefs.h"
static char *slurp(const char *p) { FILE *f = fopen(p, "rb"); if (!f) exit(1); fseek(f, 0, 2); long n = ftell(f); rewind(f); char *b = malloc(n); if (fread(b, 1, n, f) != (size_t)n) exit(1); fclose(f); return b; }
int main(int c, char **v) {
    if (c < 2) return 2;
    g_init((uint8_t *)slurp("main/fonts/Montserrat-Medium.ttf"), (uint8_t *)slurp("main/fonts/Montserrat-Bold.ttf"));
    prefs_reset();
    for (int pet = 0; pet < 4; pet++)
        for (int half = 0; half < (cat_coats(pet) + 1) / 2; half++) {
            g_vgrad(0, GH, 0x4a86c5, 0x9fcdee);
            for (int row = 0; row < 2 && half * 2 + row < cat_coats(pet); row++) {
                static const cat_act_t A[] = {CAT_SIT, CAT_WALK, CAT_RUN, CAT_LOVE, CAT_SLEEP, CAT_POUNCE, CAT_WASH, CAT_SLIDE};
                g_prefs.pet = pet, g_prefs.coat = half * 2 + row;
                g_rect(0, row * 86 + 78, GW, 8, 0x3f7a62, 1);
                for (int i = 0; i < 8; i++) cat_draw_at(38 + i * 80, row * 86 + 80, .82f, A[i], 1.35f + i * .13f, i == 3, 1);
            }
            char p[300];
            snprintf(p, sizeof(p), "%s/pet%d%d.ppm", v[1], pet, half);
            FILE *f = fopen(p, "wb");
            fprintf(f, "P6 %d %d 255\n", PW, PH);
            for (int i = 0; i < PW * PH; i++) fputc(g_px[i] >> 16 & 255, f), fputc(g_px[i] >> 8 & 255, f), fputc(g_px[i] & 255, f);
            fclose(f);
        }
    return 0;
}
