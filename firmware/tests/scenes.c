// Draws Home's sceneries at four times of day, and the music pictures: build-host/scenes <folder>
#define _DARWIN_C_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cat.h"
#include "gfx.h"
#include "prefs.h"
#include "rules.h"
#include "screens.h"
static char *slurp(const char *p) { FILE *f = fopen(p, "rb"); if (!f) exit(1); fseek(f, 0, 2); long n = ftell(f); rewind(f); char *b = malloc(n); if (fread(b, 1, n, f) != (size_t)n) exit(1); fclose(f); return b; }
void app_music(music_cmd_t c, float v) { (void)c, (void)v; }
void app_do(todo_t t) { (void)t; }
bool app_qr(const char *t, uint8_t *b, int max, int *size) { (void)t, (void)b, (void)max, (void)size; return false; }
int main(int c, char **v) {
    if (c < 2) return 2;
    g_init((uint8_t *)slurp("main/fonts/Montserrat-Medium.ttf"), (uint8_t *)slurp("main/fonts/Montserrat-Bold.ttf"));
    prefs_reset(), g_prefs.sleep = 0;
    static model_t m = {.weather_ok = true, .temp = 11, .high = 13, .low = 6, .sunrise = "08:10", .sunset = "17:40", .weather_label = "Partly cloudy", .weather_icon = "partly", .is_day = true};
    static env_t E = {.battery = 4, .wifi = W_OK, .ap_name = "", .ap_pass = "", .ssid = "", .problem = "", .claude = {.five = {-1, 0}, .week = {-1, 0}}};
    scr_init(9), scr_model(&m);
    char p[300];
    void put(void);
    for (int s = 0; s < 7; s++)
        for (int h = 0; h < (s < 4 ? 4 : 1); h++) {
            static const int H[] = {13 * 60, 17 * 60 + 38, 22 * 60 + 9, 8 * 60};
            if (s < 4) g_prefs.scene = s, E.utc = 1798020000 / 86400 * 86400 + H[h] * 60, strcpy(m.weather_icon, h == 3 ? "rain" : h ? "clear" : "partly");
            else {
                g_prefs.visual = s - 4, m.speaker = m.speaker_next = m.speaker_prev = true, strcpy(m.music_state, "PLAYING"), strcpy(m.music_title, "Slow Sun"), strcpy(m.music_artist, "The Example Band"), strcpy(m.music_app, "Music"), m.music_dur = 200;
                E.mic = true; for (int i = 0; i < 14; i++) E.band[i] = .95f * expf(-i * .11f) * (.7f + .3f * sinf(i * 2.1f));
                if (s == 6) m.speaker = false;
            }
            scr_model(&m), scr_pick(s < 4 ? S_HOME : S_MUSIC);
            for (int i = 0; i < 40; i++) E.ms += 50, scr_rules(&E), scr_frame(&E, .05f);
            snprintf(p, sizeof(p), "%s/s%d%d.ppm", v[1], s, h);
            FILE *f = fopen(p, "wb");
            fprintf(f, "P6 %d %d 255\n", PW, PH);
            for (int i = 0; i < PW * PH; i++) fputc(g_px[i] >> 16 & 255, f), fputc(g_px[i] >> 8 & 255, f), fputc(g_px[i] & 255, f);
            fclose(f);
        }
    return 0;
}
