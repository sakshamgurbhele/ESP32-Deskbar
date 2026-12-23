#include "mic.h"

#include <string.h>
#include "board.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "es7210_adc.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "mic";

// Waveshare's board config for the 3.49 ("S3_LCD_3_49")
#define PIN_MCLK 7
#define PIN_BCLK 15
#define PIN_WS 46
#define PIN_DIN 6
#define RATE 16000
#define GAIN_DB 30.0f

static esp_codec_dev_handle_t s_dev;
static bool s_broken;  // the hardware didn't answer: don't keep trying
static volatile bool s_want, s_allow = true, s_open;
static volatile int64_t s_test_until_us;
static volatile float s_levels[SPEC_BANDS];
static volatile int64_t s_levels_us;
static volatile float s_last_db = -120;
static TaskHandle_t s_task;
static spectrum_t s_spec;  // 6 KB: not on the task's stack
static int16_t *volatile s_raw;  // USB console capture
static volatile int s_raw_want, s_raw_got;

static bool hw_init(void) {
    i2s_chan_handle_t rx = NULL;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = 4;
    cc.dma_frame_num = 256;
    if (i2s_new_channel(&cc, NULL, &rx) != ESP_OK) return false;
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = PIN_MCLK, .bclk = PIN_BCLK, .ws = PIN_WS, .dout = I2S_GPIO_UNUSED, .din = PIN_DIN},
    };
    if (i2s_channel_init_std_mode(rx, &sc) != ESP_OK) return false;

    audio_codec_i2s_cfg_t i2s_cfg = {.port = I2S_NUM_0, .rx_handle = rx};
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    audio_codec_i2c_cfg_t i2c_cfg = {.port = I2C_NUM_0, .addr = ES7210_CODEC_DEFAULT_ADDR, .bus_handle = board_i2c_bus()};
    const audio_codec_ctrl_if_t *ctrl = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (!data_if || !ctrl) return false;
    es7210_codec_cfg_t ec = {.ctrl_if = ctrl, .mic_selected = ES7120_SEL_MIC1 | ES7120_SEL_MIC2};
    const audio_codec_if_t *codec = es7210_codec_new(&ec);
    if (!codec) return false;
    esp_codec_dev_cfg_t dc = {.dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = codec, .data_if = data_if};
    s_dev = esp_codec_dev_new(&dc);
    return s_dev != NULL;
}

static void clear_levels(void) {
    for (int i = 0; i < SPEC_BANDS; i++) s_levels[i] = 0;
    s_levels_us = 0;
}

static void mic_task(void *arg) {
    int16_t *buf = heap_caps_malloc(SPEC_N * 2 * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    int16_t *mono = heap_caps_malloc(SPEC_N * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    assert(buf && mono);
    for (;;) {
        bool run = ((s_want && s_allow) || esp_timer_get_time() < s_test_until_us) && !s_broken;
        if (run && !s_open) {
            if (!s_dev && !hw_init()) {
                ESP_LOGW(TAG, "microphones didn't answer; the visualiser makes up its bars");
                s_broken = true;
                continue;
            }
            esp_codec_dev_sample_info_t fs = {.sample_rate = RATE, .channel = 2, .bits_per_sample = 16};
            if (esp_codec_dev_open(s_dev, &fs) != ESP_CODEC_DEV_OK) {
                ESP_LOGW(TAG, "couldn't open the microphones");
                s_broken = true;
                continue;
            }
            esp_codec_dev_set_in_gain(s_dev, GAIN_DB);
            spectrum_init(&s_spec, RATE);
            s_open = true;
            ESP_LOGI(TAG, "microphones on (visualiser)");
        } else if (!run && s_open) {
            esp_codec_dev_close(s_dev);
            s_open = false;
            clear_levels();
            ESP_LOGI(TAG, "microphones off");
        }
        if (!s_open) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
            continue;
        }
        if (!run) continue;
        if (esp_codec_dev_read(s_dev, buf, SPEC_N * 2 * sizeof(int16_t)) != ESP_CODEC_DEV_OK) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (s_raw && s_raw_got < s_raw_want) {
            int n = s_raw_want - s_raw_got < SPEC_N ? s_raw_want - s_raw_got : SPEC_N;
            memcpy(s_raw + 2 * s_raw_got, buf, n * 2 * sizeof(int16_t));
            s_raw_got += n;
        }
        for (int i = 0; i < SPEC_N; i++) mono[i] = (int16_t)(((int)buf[2 * i] + buf[2 * i + 1]) / 2);
        float lv[SPEC_BANDS];
        spectrum_run(&s_spec, mono, lv);
        for (int i = 0; i < SPEC_BANDS; i++) s_levels[i] = lv[i];
        s_last_db = s_spec.last_db;
        s_levels_us = esp_timer_get_time();
    }
}

void mic_start(void) {
    if (!s_task) xTaskCreatePinnedToCore(mic_task, "mic", 4096, NULL, 3, &s_task, 0);
}

static void poke(void) {
    if (s_task) xTaskNotifyGive(s_task);
}

void mic_want(bool on) {
    if (on != s_want) {
        s_want = on;
        poke();
    }
}

void mic_allow(bool on) {
    if (on != s_allow) {
        s_allow = on;
        poke();
    }
}

bool mic_levels(float out[SPEC_BANDS]) {
    if (!s_open || !s_levels_us || esp_timer_get_time() - s_levels_us > 300000) return false;
    for (int i = 0; i < SPEC_BANDS; i++) out[i] = s_levels[i];
    return true;
}

bool mic_active(void) { return s_open; }

int mic_raw(int16_t *stereo, int frames, int timeout_ms) {
    s_raw_got = 0;
    s_raw_want = frames;
    s_raw = stereo;
    mic_test(timeout_ms + 500);
    for (int t = 0; t < timeout_ms && s_raw_got < frames; t += 20) vTaskDelay(pdMS_TO_TICKS(20));
    s_raw = NULL;
    return s_raw_got;
}

void mic_test(int ms) {
    s_test_until_us = esp_timer_get_time() + (int64_t)ms * 1000;
    poke();
}
float mic_last_db(void) { return s_last_db; }
