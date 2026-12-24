// Deskbar: a small display that looks after itself. Nothing else has to be on
// except your Wi-Fi.
//
//   Swipe: change screen; it stays there. rules.c lists when the bar changes page itself.
//   On Home, touch the cat, or touch anywhere to call it. At night it sleeps: touch it to wake it.
//   BOOT  press: next screen; hold 3 s: setup page
//   PWR   press: screen off/on; hold 2 s: switch off (on battery)
//   BOOT + PWR together: turn the picture the other way up (remembered)
//   Lay it face down: screen off, focus timer runs (if that's on in setup)

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "board.h"
#include "cast.h"
#include "claude.h"
#include "claude_net.h"
#include "console.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "focus.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gfx.h"
#include "mic.h"
#include "net.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "orient.h"
#include "prefs.h"
#include "qrcodegen.h"
#include "sched.h"
#include "screens.h"
#include "settings.h"
#include "tilt.h"
#include "web.h"
#include "webapi.h"

static const char *TAG = "deskbar";

#define LEVEL(percent) (((percent) * 255 + 50) / 100)   // of the light behind the screen
#define FACE_DOWN_G -0.80f  // z below this...
#define FACE_DOWN_MS 1500   // ...for this long = face down
#define FACE_UP_G -0.40f    // z above this...
#define FACE_UP_MS 800      // ...for this long = picked up

extern const uint8_t MEDIUM[] asm("_binary_Montserrat_Medium_ttf_start");
extern const uint8_t BOLD[] asm("_binary_Montserrat_Bold_ttf_start");

static SemaphoreHandle_t s_ui;     // around everything in screens.c and g_px
static model_t s_model;
static volatile bool s_screen_off, s_face_down, s_wake;
static volatile int64_t s_beat, s_touched;
static volatile int s_screen;
static volatile bool s_preview;
static volatile float s_ms_draw, s_ms_send, s_ms_frame;
static int s_quarter = 1;
static const uint32_t *s_shown;    // the last finished picture
static SemaphoreHandle_t s_ready, s_free;

static RTC_NOINIT_ATTR uint32_t s_alive_magic, s_alive;  // seconds the last run lasted; survives a restart, not a power cut

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
bool app_lock(int ms) { return xSemaphoreTake(s_ui, pdMS_TO_TICKS(ms)) == pdTRUE; }
void app_unlock(void) { xSemaphoreGive(s_ui); }

// -- from the other tasks ----------------------------------------------------------
#define MUSIC_FROM offsetof(model_t, speaker)
#define MUSIC_TO offsetof(model_t, weather_ok)
void app_feeds(const model_t *m) {
    xSemaphoreTake(s_ui, portMAX_DELAY);
    s_model.tz_offset = m->tz_offset;
    memcpy((char *)&s_model + MUSIC_TO, (const char *)m + MUSIC_TO, sizeof(model_t) - MUSIC_TO);
    scr_model(&s_model);
    xSemaphoreGive(s_ui);
}
void app_music_state(const model_t *m) {
    xSemaphoreTake(s_ui, portMAX_DELAY);
    memcpy((char *)&s_model + MUSIC_FROM, (const char *)m + MUSIC_FROM, MUSIC_TO - MUSIC_FROM);
    scr_model(&s_model);
    xSemaphoreGive(s_ui);
}
static volatile todo_t s_todo;
void app_do(todo_t what) { s_todo = what; }  // the main loop does it, outside the drawing
static volatile int64_t s_fake_until;
static volatile float s_fake_x, s_fake_y;
void app_fake_touch(float x, float y, int ms) { s_fake_x = x, s_fake_y = y, s_fake_until = now_ms() + ms; }  // USB check
void app_art(uint32_t id, const uint32_t *px, uint32_t tint) {
    xSemaphoreTake(s_ui, portMAX_DELAY);
    scr_art(id, px, tint);
    xSemaphoreGive(s_ui);
}
void app_song_test(const char *url) {  // USB check: show this cover until the speaker says something new
    static model_t t;
    t.speaker = t.speaker_next = t.speaker_prev = t.speaker_seek = true;
    strcpy(t.music_state, "PLAYING"), strcpy(t.music_title, "Cover test"), strcpy(t.music_artist, "Not really playing"), strcpy(t.music_app, "USB");
    t.music_dur = 200, t.music_pos = 0, t.music_at = now_ms(), t.music_vol = .2f, t.music_art = sched_art(url);
    app_music_state(&t);
}
void app_crest(int slot, const char *id, const uint32_t *large, const uint32_t *small) {
    xSemaphoreTake(s_ui, portMAX_DELAY);
    scr_crest(slot, id, large, small);
    xSemaphoreGive(s_ui);
}
void app_banner(const char *kind, const char *title, const char *body) {
    xSemaphoreTake(s_ui, portMAX_DELAY);
    scr_banner(kind, title, body);
    xSemaphoreGive(s_ui);
    s_wake = true;
}
static int today(void) { return (int)((time(NULL) + s_model.tz_offset) / 86400); }
void app_event(int64_t start) {
    xSemaphoreTake(s_ui, portMAX_DELAY);
    scr_event(start);
    xSemaphoreGive(s_ui);
}
void app_claude(const claude_msg_t *m) {
    xSemaphoreTake(s_ui, portMAX_DELAY);
    bool asks = claude_event(m, now_ms(), today());
    if (asks && g_prefs.pop_claude && scr_now() != S_CLAUDE && !scr_asleep()) scr_banner("claude", "Claude needs you", m->project), s_wake = true;
    xSemaphoreGive(s_ui);
}
int app_screen(void) { return s_screen_off || s_face_down || scr_asleep() ? -1 : s_screen; }
void app_preview(bool on) { s_preview = on; }
void app_timing(float *draw, float *send, float *frame) { *draw = s_ms_draw, *send = s_ms_send, *frame = s_ms_frame; }

// -- for the screens (called while drawing) ------------------------------------------
void app_music(music_cmd_t c, float v) { cast_do(c, v); }
bool app_qr(const char *text, uint8_t *bits, int max, int *size) {
    static uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(6)], qr[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    if (!qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_MEDIUM, 1, 6, qrcodegen_Mask_AUTO, true)) return false;
    int n = qrcodegen_getSize(qr);
    if (n * n > max) return false;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) bits[y * n + x] = qrcodegen_getModule(qr, x, y);
    *size = n;
    return true;
}

// Sending a picture to the panel takes a while, so the other core does it while the
// next one is drawn.
static void send_task(void *arg) {
    for (;;) {
        xSemaphoreTake(s_ready, portMAX_DELAY);
        int64_t a = esp_timer_get_time();
        board_present(s_shown);
        s_ms_send += ((esp_timer_get_time() - a) / 1000.0f - s_ms_send) * .1f;
        xSemaphoreGive(s_free);
        vTaskDelay(1);
    }
}
const uint32_t *app_picture(void) { return s_shown; }

void app_awake(void) { s_wake = true; }
void app_status(bar_status_t *b) {       // for the control centre
    *b = (bar_status_t){.up = (int)(now_ms() / 1000), .battery = board_battery_last(), .utc = time(NULL), .off = s_screen_off, .face_down = s_face_down};
    esp_netif_ip_info_t ip;
    wifi_ap_record_t ap;
    esp_netif_t *n = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (n && esp_netif_get_ip_info(n, &ip) == ESP_OK) snprintf(b->ip, sizeof(b->ip), IPSTR, IP2STR(&ip.ip));
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) b->rssi = ap.rssi;
    snprintf(b->ssid, sizeof(b->ssid), "%s", g_set.ssid);
    snprintf(b->version, sizeof(b->version), "%s", esp_app_get_description()->version);
    b->heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), b->heap_low = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    b->heap_big = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), b->psram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    b->light = (board_backlight_level() * 100 + 127) / 255, b->fps = s_ms_frame > 0 ? 1000 / s_ms_frame : 0, b->draw_ms = s_ms_draw;
}

// -- drawing -------------------------------------------------------------------------
static void ui_task(void *arg) {
    int64_t last = now_ms();
    int day = 0;
    uint32_t *other = heap_caps_calloc(GW * GH, 4, MALLOC_CAP_SPIRAM);
    assert(other);
    for (;;) {
        bool dark = s_screen_off || s_face_down;
        float x = 0, y = 0;
        bool down = board_touch(&x, &y);
        if (!down && now_ms() < s_fake_until) down = true, x = s_fake_x, y = s_fake_y;
        if (down) {
            s_touched = now_ms();
            if (s_screen_off) {  // the first touch only wakes it
                s_wake = true;
                while (board_touch(&x, &y)) vTaskDelay(pdMS_TO_TICKS(30)), s_beat = now_ms();
                down = false;
            }
        }
        int64_t t = now_ms();
        env_t e = {.utc = time(NULL), .ms = t, .battery = board_battery_last(), .ap_name = net_setup_ssid(), .ap_pass = net_setup_password(),
                   .ssid = g_set.ssid, .problem = net_wifi_problem()};
        if (e.utc < 1700000000) e.utc = 0;
        net_status_t n = net_status();
        e.wifi = n == NET_SETUP ? W_SETUP : n == NET_JOINING ? W_JOINING : n == NET_NO_WIFI ? W_LOST : W_OK;
        if (s_preview) e.wifi = W_OK;
        e.mic = mic_levels(e.band);
        xSemaphoreTake(s_ui, portMAX_DELAY);
        day = (int)((e.utc + s_model.tz_offset) / 86400);
        int done = focus_tick(t, day);
        if (done && g_prefs.pop_timer) {
            scr_banner("focus", done == 1 ? "Nice work!" : "Break's over", done == 1 ? "Take a few minutes off" : "Ready when you are");
            s_wake = true;
        }
        e.claude = claude_look(t, day, e.utc);
        static int shakes, knocks;
        e.slope = tilt_slope(), e.held = tilt_held();
        e.shook = shakes != tilt_shakes(), shakes = tilt_shakes(), e.knock = knocks != tilt_knocks(), knocks = tilt_knocks();
        if (e.held) s_touched = t;
        scr_touch(down, x, y);
        if (scr_rules(&e)) s_wake = true;
        int64_t a = esp_timer_get_time();
        if (!dark) scr_frame(&e, (t - last) / 1000.0f);
        int64_t b = esp_timer_get_time();
        s_screen = scr_now();
        bool busy = scr_busy();
        if (!dark) {
            xSemaphoreTake(s_free, portMAX_DELAY);  // the picture before this one has gone out
            s_shown = g_px;
            g_px = other, other = (uint32_t *)s_shown;
            xSemaphoreGive(s_ready);
            s_ms_draw += ((b - a) / 1000.0f - s_ms_draw) * .1f;
            s_ms_frame += ((t - last) - s_ms_frame) * .1f;
        }
        xSemaphoreGive(s_ui);
        last = t;
        mic_want(g_prefs.mic && s_screen == S_MUSIC && !dark && !scr_asleep() && e.wifi != W_SETUP);
        s_beat = now_ms();
        int spent = (int)(now_ms() - t);
        vTaskDelay(pdMS_TO_TICKS(dark ? 60 : busy || spent >= 38 ? 2 : 40 - spent));  // 25 pictures a second, as many as it can while sliding
    }
}

// -- lying down, picked up, turned round ------------------------------------------------
static void check_motion(float x, float y, float z, int64_t t) {
    static int64_t down_since, up_since, turn_since;
    int q = orient_classify(x, y, z, g_set.side);
    if ((q == 1 || q == 3) && q != s_quarter && !s_face_down) {
        if (!turn_since) turn_since = t;
        if (t - turn_since > 1000) board_side(s_quarter = q), turn_since = 0;
    } else turn_since = 0;
    if (z < FACE_DOWN_G) {
        if (!down_since) down_since = t;
        if (!s_face_down && t - down_since > FACE_DOWN_MS) {
            s_face_down = true;
            if (g_set.flip && app_lock(1000)) focus_flip(true, t), app_unlock();
        }
    } else down_since = 0;
    if (z > FACE_UP_G) {
        if (!up_since) up_since = t;
        if (s_face_down && t - up_since > FACE_UP_MS) {
            s_face_down = s_screen_off = false;
            if (g_set.flip && app_lock(1000)) focus_flip(false, t), scr_pick(S_FOCUS), app_unlock();
        }
    } else up_since = 0;
}

static void message(const char *title, const char *body) {
    if (app_lock(1000)) scr_message(title, body), app_unlock();
}

void app_turn_side_around(void) {
    g_set.side = g_set.side == 1 ? 3 : 1;
    board_side(s_quarter = s_quarter == 1 ? 3 : 1);
    settings_save();
}

static void check_buttons(int64_t t) {
    static bool boot_was, boot_long, pwr_was, pwr_long, pwr_armed, combo;
    static int64_t boot_t0, pwr_t0;
    bool boot = board_boot_pressed(), pwr = board_pwr_pressed();
    if (boot && pwr) {
        if (!combo) app_turn_side_around();
        combo = true;
        return;
    }
    if (combo) {
        if (boot || pwr) return;
        combo = boot_was = pwr_was = boot_long = pwr_long = false;
        return;
    }
    if (boot && !boot_was) boot_t0 = t;
    if (boot && !boot_long && t - boot_t0 > 3000) {
        boot_long = true;
        s_screen_off = false;
        message("Opening setup", "One moment");
        vTaskDelay(pdMS_TO_TICKS(900));
        net_open_setup();  // restarts
    }
    if (!boot && boot_was && !boot_long && t - boot_t0 > 30) {
        if (s_screen_off) s_screen_off = false;
        else if (net_status() == NET_SETUP && g_set.ssid[0]) esp_restart();  // back to normal, nothing changed
        else if (app_lock(500)) scr_step(1), app_unlock();
    }
    if (!boot) boot_long = false;
    boot_was = boot;

    if (!pwr) pwr_armed = true;  // ignore the press that switched the bar on
    if (pwr_armed) {
        if (pwr && !pwr_was) pwr_t0 = t;
        if (pwr && !pwr_long && t - pwr_t0 > 2000) {
            pwr_long = true;
            message("Goodbye", "");
            vTaskDelay(pdMS_TO_TICKS(700));
            board_backlight(0);
            board_power_off();
            vTaskDelay(pdMS_TO_TICKS(1500));
            message("On USB power", "Unplug the cable to switch the bar off");  // still here
            board_backlight(LEVEL(g_prefs.bright_day));
            vTaskDelay(pdMS_TO_TICKS(2500));
            message(NULL, NULL);
        }
        if (!pwr && pwr_was && !pwr_long && t - pwr_t0 > 30) s_screen_off = !s_screen_off;
        if (!pwr) pwr_long = false;
    }
    pwr_was = pwr;
}

static void backlight(int64_t t) {
    int64_t now = time(NULL);
    int m = (int)((now + s_model.tz_offset) % 86400 / 60);
    bool late = now > 1700000000 && prefs_night(m / 60, m % 60), night = late && t - s_touched > 20000;  // touch it at night and it lights up for a while
    int day = g_prefs.bright_day, dim = g_prefs.bright_night;
    int want = s_screen_off || s_face_down || (scr_asleep() && g_prefs.sleep == 2) ? 0 : LEVEL(scr_asleep() ? g_prefs.bright_sleep : night ? dim : late ? (day + dim) / 2 : day);
    if (scr_pairing() && !s_screen_off && !s_face_down) want = LEVEL(day);
    int is = board_backlight_level(), step = 1 + abs(want - is) / 10;
    if (is != want) board_backlight(!want || !is ? want : is < want ? is + step : is - step);  // glides, except off and on
    mic_allow(want > 0);
}

// Why it started, for when it restarts by itself: "bar.py starts" shows the last few.
typedef struct { uint8_t why; uint32_t ran; } start_t;
static start_t s_starts[8];
static void note_restart(void) {
    esp_reset_reason_t why = esp_reset_reason();
    size_t n = sizeof(s_starts);
    nvs_handle_t h;
    if (nvs_open("starts", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_get_blob(h, "last", s_starts, &n);
    memmove(s_starts + 1, s_starts, sizeof(s_starts) - sizeof(s_starts[0]));
    s_starts[0] = (start_t){(uint8_t)why, s_alive_magic == 0xA11FE ? s_alive : 0};
    if (nvs_set_blob(h, "last", s_starts, sizeof(s_starts)) == ESP_OK) nvs_commit(h);
    nvs_close(h);
    s_alive_magic = 0xA11FE, s_alive = 0;
}
void app_starts(void) {
    static const char *const W[] = {"unknown", "power on", "reset pin", "restarted itself on purpose", "crash", "interrupt watchdog", "task watchdog", "other watchdog",
                                    "deep sleep", "power dipped", "sdio", "usb", "jtag", "efuse", "power glitch", "cpu lockup"};
    printf("STARTS up %lld s;", (long long)(now_ms() / 1000));
    for (int i = 0; i < 8; i++)
        if (s_starts[i].why) printf(" %s after %u s;", s_starts[i].why < 16 ? W[s_starts[i].why] : "?", (unsigned)s_starts[i].ran);
    printf("\n");
}

void app_main(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    settings_load();
    note_restart();
    board_init();
    int64_t utc = 0;
    if (board_rtc_get(&utc)) {
        struct timeval tv = {.tv_sec = utc};
        settimeofday(&tv, NULL);
    }
    float x, y, z;
    s_quarter = g_set.side;
    if (board_accel(&x, &y, &z)) {
        int q = orient_classify(x, y, z, g_set.side);
        if (q == 1 || q == 3) s_quarter = q;
    }
    board_side(s_quarter);
    s_ui = xSemaphoreCreateMutex();
    s_ready = xSemaphoreCreateBinary(), s_free = xSemaphoreCreateBinary();
    xSemaphoreGive(s_free);
    ESP_ERROR_CHECK(g_init(MEDIUM, BOLD) ? ESP_OK : ESP_ERR_NO_MEM);
    scr_init(esp_random());
    sched_start();
    net_start();
    xTaskCreatePinnedToCore(send_task, "send", 4096, NULL, 2, NULL, 0);  // below everything else on that core
    xTaskCreatePinnedToCore(ui_task, "ui", 14 * 1024, NULL, 4, NULL, 1);
    vTaskDelay(pdMS_TO_TICKS(400));  // let the first picture reach the panel before lighting it
    board_backlight(LEVEL(g_prefs.bright_day));
    console_start();
    mic_start();
    if (net_status() != NET_SETUP) cast_start(), claude_net_start(), web_start();

    vTaskPrioritySet(NULL, 4);  // buttons first
    int64_t last_motion = 0, last_battery = -20000;
    bool kept = false;
    for (;;) {
        int64_t t = now_ms();
        s_alive = (uint32_t)(t / 1000);
        check_buttons(t);
        if (board_accel(&x, &y, &z)) {
            tilt_feed(x, y, z, s_quarter == g_set.side ? 1 : -1, t);
            if (t - last_motion >= 100) last_motion = t, check_motion(x, y, z, t);
        }
        if (t - last_battery >= 20000) last_battery = t, board_battery_update();
        todo_t todo = s_todo;
        s_todo = DO_NOTHING;
        if (todo == DO_TURN) app_turn_side_around();
        else if (todo == DO_PAIR) web_pair();
        else if (todo == DO_BACK) esp_restart();
        else if (todo == DO_RESTART) settings_save(), esp_restart();
        else if (todo == DO_SETUP) {
            message("Opening setup", "One moment");
            vTaskDelay(pdMS_TO_TICKS(900));
            net_open_setup();
        }
        settings_tick(), web_tick();
        if (s_wake) s_wake = false, s_screen_off = false;
        backlight(t);
        if (net_status() == NET_SETUP && g_set.joined && t > 15 * 60000 && !net_setup_busy()) esp_restart();  // setup left open
        if (s_beat && t - s_beat > 10000) {
            ESP_LOGE(TAG, "the screen is stuck; restarting");
            vTaskDelay(pdMS_TO_TICKS(100));
            esp_restart();
        }
        if (!kept && t > 30000) kept = true, esp_ota_mark_app_valid_cancel_rollback();  // this build works
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
