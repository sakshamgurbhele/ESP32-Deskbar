// Screen, touch, backlight, power latch, motion sensor, buttons and battery.
// The display and touch setup follows Waveshare's example for this board.

#include "board.h"

#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_heap_caps.h"
#include "esp_io_expander_tca9554.h"
#include "esp_lcd_axs15231b.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "board";

#define LCD_HOST SPI3_HOST
#define CHUNK_LINES 32
#define CHUNK_BYTES (LCD_W * CHUNK_LINES * 2)

static SemaphoreHandle_t s_sent;      // a strip has gone out
static uint16_t *s_strip[2];          // one is sent while the other is filled
static int s_side = 1;
static esp_lcd_panel_handle_t s_panel;
static i2c_master_bus_handle_t s_bus0, s_bus1;
static i2c_master_dev_handle_t s_touch, s_imu, s_rtc;
static bool s_rtc_ok;
static esp_io_expander_handle_t s_expander;
static adc_oneshot_unit_handle_t s_adc;
static uint8_t s_backlight = 255;
static bool s_imu_ok;

static const axs15231b_lcd_init_cmd_t s_init_cmds[] = {
    {0x11, (uint8_t[]){0x00}, 0, 100},  // sleep out
    {0x29, (uint8_t[]){0x00}, 0, 100},  // display on
};

// -- backlight ---------------------------------------------------------------
static void backlight_init(void) {
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LEDC_TIMER_3,
        .freq_hz = 50 * 1000,
        .clk_cfg = LEDC_SLOW_CLK_RC_FAST,
    };
    ledc_channel_config_t c = {
        .gpio_num = PIN_LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_1,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_3,
        .duty = 255,  // off until the first frame is drawn
        .hpoint = 0,
    };
    ESP_ERROR_CHECK_WITHOUT_ABORT(ledc_timer_config(&t));
    ESP_ERROR_CHECK_WITHOUT_ABORT(ledc_channel_config(&c));
}

void board_backlight(uint8_t level) {
    s_backlight = level;
    ESP_ERROR_CHECK_WITHOUT_ABORT(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 255 - level));
    ESP_ERROR_CHECK_WITHOUT_ABORT(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1));
}

uint8_t board_backlight_level(void) { return s_backlight; }

// -- I2C buses ---------------------------------------------------------------
static void i2c_init(void) {
    i2c_master_bus_config_t b0 = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = PIN_I2C_SCL,
        .sda_io_num = PIN_I2C_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&b0, &s_bus0));
    i2c_master_bus_config_t b1 = b0;
    b1.i2c_port = I2C_NUM_1;
    b1.scl_io_num = PIN_TOUCH_SCL;
    b1.sda_io_num = PIN_TOUCH_SDA;
    ESP_ERROR_CHECK(i2c_new_master_bus(&b1, &s_bus1));

    i2c_device_config_t touch = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = TOUCH_ADDR, .scl_speed_hz = 300000};
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_bus1, &touch, &s_touch));
    i2c_device_config_t imu = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = IMU_ADDR, .scl_speed_hz = 400000};
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_bus0, &imu, &s_imu));
    i2c_device_config_t rtc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = RTC_ADDR, .scl_speed_hz = 400000};
    ESP_ERROR_CHECK(i2c_master_bus_add_device(s_bus0, &rtc, &s_rtc));
}

void *board_i2c_bus(void) { return s_bus0; }

void board_side(int quarter) { s_side = quarter == 3 ? 3 : 1; }

// -- clock (PCF85063): UTC in BCD, 24-hour mode -------------------------------
static int64_t days_from_civil(int y, unsigned m, unsigned d) {  // H. Hinnant's algorithm
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static void civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)(yoe + era * 400) + (*m <= 2);
}

// The chip's spare RAM byte marks a time Deskbar set itself: other
// firmware (the factory one sets 1 Jan 2025) leaves something else there.
#define RTC_MARK 0xD5

static uint8_t from_bcd(uint8_t b) { return (b >> 4) * 10 + (b & 0x0F); }
static uint8_t to_bcd(unsigned v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static void rtc_init(void) {
    uint8_t reg = 0x00, ctl = 0;
    if (i2c_master_transmit_receive(s_rtc, &reg, 1, &ctl, 1, 100) != ESP_OK) {
        ESP_LOGW(TAG, "clock chip not found");
        return;
    }
    s_rtc_ok = true;
    int64_t e;
    if (board_rtc_get(&e)) ESP_LOGI(TAG, "clock chip has the time (%lld)", (long long)e);
    else ESP_LOGI(TAG, "clock chip is waiting for the time from the internet");
}

bool board_rtc_get(int64_t *epoch) {
    if (!s_rtc_ok) return false;
    uint8_t reg = 0x03, r[8];  // RAM byte, then seconds .. years
    if (i2c_master_transmit_receive(s_rtc, &reg, 1, r, 8, 100) != ESP_OK) return false;
    if (r[0] != RTC_MARK) return false;  // not a time we set
    const uint8_t *t = r + 1;
    if (t[0] & 0x80) return false;  // the oscillator stopped at some point: the time is gone
    int year = 2000 + from_bcd(t[6]);
    unsigned mon = from_bcd(t[5] & 0x1F), day = from_bcd(t[3] & 0x3F);
    if (year < 2024 || mon < 1 || mon > 12 || day < 1 || day > 31) return false;
    *epoch = days_from_civil(year, mon, day) * 86400 + from_bcd(t[2] & 0x3F) * 3600 +
             from_bcd(t[1] & 0x7F) * 60 + from_bcd(t[0] & 0x7F);
    return true;
}

bool board_rtc_set(int64_t epoch) {
    if (!s_rtc_ok || epoch < 1700000000) return false;
    int64_t days = epoch / 86400, secs = epoch % 86400;
    int y;
    unsigned m, d;
    civil_from_days(days, &y, &m, &d);
    uint8_t w[9] = {0x03, RTC_MARK, to_bcd(secs % 60), to_bcd(secs / 60 % 60), to_bcd(secs / 3600), to_bcd(d),
                    (uint8_t)((days + 4) % 7), to_bcd(m), to_bcd(y % 100)};  // 1 Jan 1970 was a Thursday
    return i2c_master_transmit(s_rtc, w, sizeof(w), 100) == ESP_OK;  // writing seconds clears the stop flag
}

// -- power latch -------------------------------------------------------------
static void power_latch_init(void) {
    if (esp_io_expander_new_i2c_tca9554(s_bus0, ESP_IO_EXPANDER_I2C_TCA9554_ADDRESS_000, &s_expander) != ESP_OK) {
        ESP_LOGW(TAG, "IO expander not found; battery power latch unavailable");
        return;
    }
    esp_io_expander_set_dir(s_expander, 1 << TCA9554_POWER_PIN, IO_EXPANDER_OUTPUT);
    esp_io_expander_set_level(s_expander, 1 << TCA9554_POWER_PIN, 1);
}

void board_power_off(void) {
    if (s_expander) esp_io_expander_set_level(s_expander, 1 << TCA9554_POWER_PIN, 0);
}

// -- motion sensor (QMI8658) -------------------------------------------------
static esp_err_t imu_write(uint8_t reg, uint8_t val) {
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_imu, buf, 2, 100);
}

static void imu_init(void) {
    uint8_t reg = 0x00, who = 0;
    if (i2c_master_transmit_receive(s_imu, &reg, 1, &who, 1, 100) != ESP_OK || who != 0x05) {
        ESP_LOGW(TAG, "motion sensor not found (WHO_AM_I=0x%02x)", who);
        return;
    }
    // Soft reset first: the factory firmware may have left it in another mode.
    imu_write(0x60, 0xB0);  // RESET
    vTaskDelay(pdMS_TO_TICKS(20));
    imu_write(0x02, 0x40);  // CTRL1: address auto-increment, little endian, oscillator on
    imu_write(0x03, 0x16);  // CTRL2: accelerometer +-4 g, 125 Hz
    imu_write(0x06, 0x00);  // CTRL5: no low-pass filter
    imu_write(0x08, 0x01);  // CTRL7: accelerometer on, gyro off
    vTaskDelay(pdMS_TO_TICKS(30));
    s_imu_ok = true;
    ESP_LOGI(TAG, "motion sensor ready");
}

bool board_accel(float *x, float *y, float *z) {
    if (!s_imu_ok) return false;
    uint8_t reg = 0x35, d[6];
    if (i2c_master_transmit_receive(s_imu, &reg, 1, d, 6, 100) != ESP_OK) return false;
    *x = (int16_t)(d[1] << 8 | d[0]) / 8192.0f;  // +-4 g range
    *y = (int16_t)(d[3] << 8 | d[2]) / 8192.0f;
    *z = (int16_t)(d[5] << 8 | d[4]) / 8192.0f;
    return true;
}

// -- battery and buttons -----------------------------------------------------
static void adc_init(void) {
    adc_oneshot_unit_init_cfg_t u = {.unit_id = ADC_UNIT_1};
    if (adc_oneshot_new_unit(&u, &s_adc) != ESP_OK) return;
    adc_oneshot_chan_cfg_t c = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    adc_oneshot_config_channel(s_adc, ADC_CHANNEL_3, &c);
}

float board_battery_volts(void) {
    if (!s_adc) return 0;
    int sum = 0, n = 0, raw;
    for (int i = 0; i < 16; i++)
        if (adc_oneshot_read(s_adc, ADC_CHANNEL_3, &raw) == ESP_OK) sum += raw, n++;
    return n ? sum / (float)n * 3.3f / 4095.0f * 3.0f : 0;
}

static volatile float s_battery;

void board_battery_update(void) {  // main loop only, so the ADC has one user
    float v = board_battery_volts();
    s_battery = s_battery > 0 ? s_battery * 0.7f + v * 0.3f : v;
}

float board_battery_last(void) { return s_battery; }

static void buttons_init(void) {
    gpio_config_t c = {
        .pin_bit_mask = (1ULL << PIN_BOOT) | (1ULL << PIN_PWR),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,  // both keys pull to ground when pressed (Waveshare button_bsp)
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&c);
}

bool board_boot_pressed(void) { return gpio_get_level(PIN_BOOT) == 0; }
bool board_pwr_pressed(void) { return gpio_get_level(PIN_PWR) == 0; }

// -- screen ------------------------------------------------------------------
static bool on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_sent, &woken);
    return woken == pdTRUE;
}

// The panel is 172 x 640 standing up; the picture is 640 x 172. Each strip of 32
// panel rows is 32 picture columns: turn it, dither 24-bit colour down to the
// panel's 16 (smooth skies instead of bands), and send it while the next is made.
void board_present(const uint32_t *px) {
    static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    static uint32_t noise[16];
    if (!noise[1])
        for (int i = 0; i < 16; i++) {
            uint32_t k = BAYER[i >> 2][i & 3];
            noise[i] = (k >> 1) << 16 | (k >> 2) << 8 | k >> 1;
        }
    bool flip = s_side == 3;
    for (int n = 0, y0 = 0; y0 < LCD_H; n ^= 1, y0 += CHUNK_LINES) {
        uint16_t *out = s_strip[n];
        for (int c = 0; c < LCD_W; c++) {  // c: the panel's column = the picture's row
            const uint32_t *src = px + (flip ? LCD_W - 1 - c : c) * LCD_H + (flip ? y0 : LCD_H - 1 - y0);
            int step = flip ? 1 : -1;
            uint16_t *d = out + c;
            const uint32_t *b = noise + (c & 3) * 4;
            for (int r = 0; r < CHUNK_LINES; r++, src += step, d += LCD_W) {
                uint32_t v = *src;
                // all three colours at once: make room for the noise, then add it
                v = v - ((v >> 5) & 0x070007) - ((v >> 6) & 0x000300) + b[r & 3];
                uint32_t o = ((v >> 8) & 0xF800) | ((v >> 5) & 0x07E0) | ((v >> 3) & 0x001F);
                *d = (uint16_t)(o << 8 | o >> 8);
            }
        }
        if (y0) xSemaphoreTake(s_sent, pdMS_TO_TICKS(200));  // the strip before this one
        esp_lcd_panel_draw_bitmap(s_panel, 0, y0, LCD_W, y0 + CHUNK_LINES, out);
    }
    xSemaphoreTake(s_sent, pdMS_TO_TICKS(200));
}

static void display_init(void) {
    s_sent = xSemaphoreCreateCounting(2, 0);
    for (int i = 0; i < 2; i++) {
        s_strip[i] = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        assert(s_strip[i]);
    }
    gpio_config_t rst = {.pin_bit_mask = 1ULL << PIN_LCD_RST, .mode = GPIO_MODE_OUTPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&rst);

    spi_bus_config_t bus = {
        .sclk_io_num = PIN_LCD_CLK,
        .data0_io_num = PIN_LCD_D0,
        .data1_io_num = PIN_LCD_D1,
        .data2_io_num = PIN_LCD_D2,
        .data3_io_num = PIN_LCD_D3,
        .max_transfer_sz = CHUNK_BYTES,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = PIN_LCD_CS,
        .dc_gpio_num = -1,
        .spi_mode = 3,
        .pclk_hz = 40 * 1000 * 1000,
        .trans_queue_depth = 10,
        .on_color_trans_done = on_color_done,
        .lcd_cmd_bits = 32,
        .lcd_param_bits = 8,
        .flags.quad_mode = true,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(LCD_HOST, &io_cfg, &io));

    axs15231b_vendor_config_t vendor = {
        .init_cmds = s_init_cmds,
        .init_cmds_size = sizeof(s_init_cmds) / sizeof(s_init_cmds[0]),
        .flags.use_qspi_interface = 1,
    };
    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = -1,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_axs15231b(io, &panel_cfg, &s_panel));

    gpio_set_level(PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(30));
    gpio_set_level(PIN_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(250));
    gpio_set_level(PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(30));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
}

// -- touch -------------------------------------------------------------------
bool board_touch(float *x, float *y) {
    static const uint8_t cmd[11] = {0xb5, 0xab, 0xa5, 0x5a, 0x0, 0x0, 0x0, 0x0e, 0x0, 0x0, 0x0};
    uint8_t buf[32] = {0};
    if (i2c_master_transmit_receive(s_touch, cmd, sizeof(cmd), buf, sizeof(buf), 50) != ESP_OK) return false;
    if (buf[1] == 0 || buf[1] > 4) return false;
    int a = ((buf[2] & 0x0f) << 8) | buf[3], b = ((buf[4] & 0x0f) << 8) | buf[5];  // along the long side, across it
    if (a > LCD_H - 1) a = LCD_H - 1;
    if (b > LCD_W - 1) b = LCD_W - 1;
    // the panel's own row is LCD_H - a; quarter 1 shows picture column x on row 639 - x
    *x = s_side == 3 ? LCD_H - 1 - a : a;
    *y = s_side == 3 ? LCD_W - 1 - b : b;
    return true;
}

void board_init(void) {
    backlight_init();
    i2c_init();
    power_latch_init();  // first, so the bar stays on when started from the battery
    buttons_init();
    adc_init();
    imu_init();
    rtc_init();
    display_init();
}
