#include "console.h"
#include "fetch.h"
#include "mic.h"
#include "net.h"
#include "ota.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include "board.h"
#include "cat.h"
#include "claude_net.h"
#include "gfx.h"
#include "sched.h"
#include "screens.h"
#include "tilt.h"
#include "web.h"
#include "webform.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "text.h"

#define CONSOLE_LINE_MAX (512 * 1024)
#define PIXELS (GW * GH)

static void dump_frame(void) {
    uint8_t *rle = heap_caps_malloc(PIXELS * 4, MALLOC_CAP_SPIRAM);
    if (!rle || !app_lock(2000)) {
        free(rle);
        return;
    }
    const uint32_t *px = app_picture();
    size_t n = 0;
    for (int i = 0; px && i < PIXELS;) {  // runs of equal pixels: [count][red][green][blue]
        int run = 1;
        while (run < 255 && i + run < PIXELS && px[i + run] == px[i]) run++;
        rle[n++] = (uint8_t)run, rle[n++] = px[i] >> 16, rle[n++] = px[i] >> 8, rle[n++] = px[i];
        i += run;
    }
    app_unlock();
    printf("\nSHOT %d %d %u\n", GW, GH, (unsigned)n);
    fflush(stdout);
    unsigned char line[1100];
    for (size_t o = 0; o < n; o += 768) {
        size_t olen = 0, len = n - o < 768 ? n - o : 768;
        mbedtls_base64_encode(line, sizeof(line), &olen, rle + o, len);
        line[olen++] = '\n';
        for (size_t at = 0; at < olen;) {  // wait for the Mac instead of dropping text
            int w = usb_serial_jtag_write_bytes(line + at, olen - at, pdMS_TO_TICKS(1000));
            if (w <= 0) break;
            at += w;
        }
    }
    printf("END\n");
    fflush(stdout);
    free(rle);
}

// ota <size> <sha256>: the raw image follows on the same cable. Same checks as
// an update over Wi-Fi; restarts into it on success.
static int usb_read(void *ctx, uint8_t *buf, int n) {
    int got = 0;
    while (got < n) {
        int r = usb_serial_jtag_read_bytes(buf + got, n - got, pdMS_TO_TICKS(5000));
        if (r <= 0) break;
        got += r;
    }
    return got;
}

static void usb_ota(const char *args) {
    int size = 0;
    char sha[65] = "";
    if (sscanf(args, "%d %64s", &size, sha) != 2 || strlen(sha) != 64) {
        printf("OTA FAIL usage\n");
        return;
    }
    printf("READY\n");
    fflush(stdout);
    volatile int pct = 0;
    const char *why = ota_write(size, sha, usb_read, NULL, &pct);
    if (why) {
        printf("OTA FAIL %s\n", why);
        return;
    }
    printf("OTA OK\n");
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

static void handle(char *line, size_t n) {
    if (!strcmp(line, "shot")) {
        dump_frame();
    } else if (!strcmp(line, "next") || !strcmp(line, "prev")) {
        if (app_lock(1000)) scr_step(line[0] == 'n' ? 1 : -1), app_unlock();
        printf("OK\n");
    } else if (!strncmp(line, "tilt", 4)) {
        float slope = 0, secs = 0, rest, moves;
        if (sscanf(line + 4, "%f %f", &slope, &secs) == 2) tilt_pretend(slope, false, false, (int64_t)(secs * 1000));
        tilt_state(&rest, &moves);
        printf("TILT %.3f level %.3f moves %.4f shakes %d knocks %d%s\n", tilt_slope(), rest, moves, tilt_shakes(), tilt_knocks(), tilt_held() ? " held" : "");
    } else if (!strcmp(line, "shake")) {
        tilt_pretend(0, true, false, 1);
        printf("SHAKE\n");
    } else if (!strcmp(line, "knock")) {
        tilt_pretend(0, false, true, 1);
        printf("KNOCK\n");
    } else if (!strcmp(line, "accel")) {
        float x, y, z;
        if (board_accel(&x, &y, &z)) printf("ACCEL %.3f %.3f %.3f\n", x, y, z);
        else printf("ACCEL none\n");
    } else if (!strcmp(line, "heap")) {  // memory: free now, lowest ever, biggest block (internal, PSRAM)
        printf("HEAP int %u min %u big %u psram %u min %u big %u\n",
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    } else if (!strncmp(line, "micraw ", 7)) {  // micraw <frames>: raw stereo samples, base64
        int frames = atoi(line + 7);
        if (frames < 512) frames = 512;
        if (frames > 64000) frames = 64000;
        int16_t *buf = heap_caps_malloc(frames * 4, MALLOC_CAP_SPIRAM);
        size_t cap = (frames * 4 + 2) / 3 * 4 + 1, len = 0;
        unsigned char *b64 = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
        int got = buf && b64 ? mic_raw(buf, frames, frames / 16 + 2000) : 0;
        if (got > 0 && mbedtls_base64_encode(b64, cap, &len, (unsigned char *)buf, got * 4) == 0) {
            printf("MICRAW %d 16000\n", got);
            for (size_t i = 0; i < len; i += 76) printf("%.*s\n", (int)(len - i < 76 ? len - i : 76), b64 + i);
            printf("END\n");
        } else {
            printf("MICRAW none\n");
        }
        free(buf);
        free(b64);
    } else if (!strncmp(line, "mic ", 4)) {  // mic <seconds>: run the microphones and print what they hear
        int secs = atoi(line + 4);
        if (secs < 1) secs = 1;
        if (secs > 60) secs = 60;
        mic_test(secs * 1000 + 500);
        vTaskDelay(pdMS_TO_TICKS(400));
        for (int i = 0; i < secs * 5; i++) {
            float lv[SPEC_BANDS];
            if (mic_levels(lv)) {
                char bars[SPEC_BANDS + 1];
                for (int b = 0; b < SPEC_BANDS; b++) bars[b] = " .:-=+*#%@"[(int)(lv[b] * 9.99f)];
                bars[SPEC_BANDS] = 0;
                printf("MIC %6.1f dB |%s|\n", mic_last_db(), bars);
            } else {
                printf("MIC off\n");
            }
            vTaskDelay(pdMS_TO_TICKS(200));
        }
        printf("MIC done\n");
    } else if (!strncmp(line, "feed ", 5)) {  // feed <kind> <one-line text>: as if it had just been downloaded
        char *kind = line + 5, *text = strchr(kind, ' ');
        if (text) {
            *text++ = 0;
            for (char *c = text; *c; c++)
                if (*c == 1) *c = '\n';  // calendars are sent with \x01 for their line breaks
            sched_feed(kind, text);
        }
    } else if (!strncmp(line, "go ", 3)) {
        if (app_lock(1000)) scr_pick((screen_t)(atoi(line + 3) % S_COUNT)), app_unlock();
        printf("OK\n");
    } else if (!strncmp(line, "cat ", 4)) {
        if (app_lock(1000)) cat_do((cat_act_t)atoi(line + 4), 20), app_unlock();
        printf("OK\n");
    } else if (!strncmp(line, "preview ", 8)) {  // preview 1: show the normal screens although Wi-Fi isn't set up
        app_preview(line[8] == '1');
        printf("OK\n");
    } else if (!strcmp(line, "setup")) {  // same as holding BOOT for 3 seconds
        printf("OK\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(200));
        net_open_setup();
    } else if (!strncmp(line, "buttons ", 8)) {  // buttons <seconds>: print BOOT and PWR as they're pressed
        int was = -1;
        for (int t = atoi(line + 8) * 50; t > 0; t--) {
            int now = board_boot_pressed() | board_pwr_pressed() << 1;
            if (now != was) printf("BUTTONS boot %d pwr %d\n", now & 1, now >> 1), was = now;
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        printf("BUTTONS done\n");
    } else if (!strncmp(line, "calendar ", 9)) {  // the private address: never printed back
        bool ok = !strcmp(line + 9, "-") ? sched_calendar("") : webform_is_ical(line + 9) && sched_calendar(line + 9);
        printf(ok ? "CALENDAR saved\n" : "CALENDAR refused\n");
        memset(line, 0, strlen(line));
    } else if (!strncmp(line, "touch ", 6)) {  // touch <x> <y> <ms>: as if a finger was there
        void app_fake_touch(float x, float y, int ms);
        int x = 0, y = 0, ms = 0;
        sscanf(line + 6, "%d %d %d", &x, &y, &ms);
        app_fake_touch(x, y, ms);
        printf("OK\n");
    } else if (!strncmp(line, "claude-key ", 11)) {  // the key shared with the laptop: never printed back
        bool ok = claude_net_key(!strcmp(line + 11, "-") ? "" : line + 11);
        printf(ok ? "CLAUDE saved\n" : "CLAUDE refused\n");
        memset(line, 0, strlen(line));
    } else if (!strcmp(line, "claude")) {
        printf("CLAUDE %d messages\n", claude_net_heard());
    } else if (!strcmp(line, "web")) {   // the control centre answers every question once
        web_check();
    } else if (!strcmp(line, "pages")) {
        static char o[400];
        if (app_lock(1000)) scr_history(o, sizeof(o)), app_unlock();
        printf("PAGES %s\n", o);
    } else if (!strcmp(line, "starts")) {
        void app_starts(void);
        app_starts();
    } else if (!strncmp(line, "song ", 5)) {
        void app_song_test(const char *url);
        app_song_test(line + 5);
        printf("OK\n");
    } else if (!strcmp(line, "stacks")) {  // bytes of stack each task never used
        static const char *const T[] = {"main", "ui", "send", "sched", "cast", "mic", "console", "claude", "net", "httpd", "dns", "wifi", "tiT", "sys_evt", "esp_timer"};
        printf("STACKS");
        for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
            TaskHandle_t h = xTaskGetHandle(T[i]);
            if (h) printf(" %s:%u", T[i], (unsigned)uxTaskGetStackHighWaterMark(h));
        }
        printf("\n");
    } else if (!strcmp(line, "speed")) {  // how long a picture takes
        float d, t, f;
        app_timing(&d, &t, &f);
        printf("SPEED draw %.1f ms, send %.1f ms, %.1f pictures a second\n", d, t, f > 0 ? 1000 / f : 0);
    } else if (!strncmp(line, "clock ", 6)) {  // clock <utc seconds>: set the clock and the clock chip
        struct timeval tv = {.tv_sec = atoll(line + 6)};
        bool ok = tv.tv_sec > 1700000000 && settimeofday(&tv, NULL) == 0;
        int64_t back = 0;
        ok = ok && board_rtc_set(tv.tv_sec) && board_rtc_get(&back);
        if (ok) printf("CLOCK %lld\n", (long long)back);
        else printf("CLOCK FAIL\n");
    } else if (!strncmp(line, "ota ", 4)) {
        usb_ota(line + 4);
    } else if (!strncmp(line, "alert ", 6)) {  // alert <kind>|<title>|<body>: show a pop-up
        char *kind = line + 6, *title = strchr(kind, '|'), *body = NULL, t[48], b[96];
        if (title) *title++ = 0, body = strchr(title, '|');
        if (body) *body++ = 0;
        text_clean(title, t, sizeof(t));
        text_clean(body, b, sizeof(b));
        app_banner(kind, t, b);
        printf("OK\n");
    } else if (!strcmp(line, "net")) {  // is it on Wi-Fi? (never prints the network name or password)
        char r[400];
        sched_report(r, sizeof(r));
        printf("NET status %d (0 setup, 1 joining, 2 no Wi-Fi, 3 online) %s\n", (int)net_status(), r);
    } else if (!strncmp(line, "fetch ", 6)) {  // fetch <https url>: download directly, print size, time and memory
        const int cap = 1024 * 1024;
        char *buf = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
        int len = 0;
        TickType_t t0 = xTaskGetTickCount();
        int code = buf ? fetch_https(line + 6, buf, cap, &len) : -1;
        printf("FETCH %d %d bytes %u ms, internal free %u min %u\n", code, len,
               (unsigned)pdTICKS_TO_MS(xTaskGetTickCount() - t0),
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
        free(buf);
    } else if (!strcmp(line, "side")) {  // same as pressing BOOT and PWR together
        app_turn_side_around();
        printf("OK\n");
    } else if (n) {
        printf("commands: shot, preview 0|1, next, prev, go <n>, cat <n>, song <url>, touch <x> <y> <ms>, setup, buttons <s>, speed, stacks, net, heap, accel, clock <utc>, feed <kind> <text>, fetch <url>, side, claude, pages, tilt [slope seconds], shake, knock, starts, alert kind|title|body, mic <s>, ota <size> <sha256>\n");
    }
}

static void console_task(void *arg) {
    char *line = heap_caps_malloc(CONSOLE_LINE_MAX, MALLOC_CAP_SPIRAM);
    uint8_t buf[512];
    size_t n = 0;
    for (;;) {
        int r = usb_serial_jtag_read_bytes(buf, sizeof(buf), pdMS_TO_TICKS(200));
        for (int i = 0; i < r; i++) {
            char c = (char)buf[i];
            if (c == '\r') continue;
            if (c != '\n') {
                if (n + 1 < CONSOLE_LINE_MAX) line[n++] = c;
                continue;
            }
            line[n] = 0;
            handle(line, n);
            n = 0;
        }
    }
}

void console_start(void) {
    usb_serial_jtag_driver_config_t cfg = {.rx_buffer_size = 8192, .tx_buffer_size = 4096};
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) return;
    usb_serial_jtag_vfs_use_driver();
    xTaskCreatePinnedToCore(console_task, "console", 10240, NULL, 2, NULL, 0);
}
