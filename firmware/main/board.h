// Hardware of the Waveshare ESP32-S3-Touch-LCD-3.49, from Waveshare's own
// examples (github.com/waveshareteam/ESP32-S3-Touch-LCD-3.49).
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Screen: AXS15231B over QSPI, 172 x 640; the bar lies on its side, so pictures are 640 x 172.
#define LCD_W 172
#define LCD_H 640
#define PIN_LCD_CS 9
#define PIN_LCD_CLK 10
#define PIN_LCD_D0 11
#define PIN_LCD_D1 12
#define PIN_LCD_D2 13
#define PIN_LCD_D3 14
#define PIN_LCD_RST 21
#define PIN_LCD_BL 8  // PWM, inverted: duty 0 = full brightness

// Touch (same AXS15231B chip) on its own I2C bus.
#define PIN_TOUCH_SDA 17
#define PIN_TOUCH_SCL 18
#define TOUCH_ADDR 0x3B

// Main I2C bus: IO expander (power latch), motion sensor, clock.
#define PIN_I2C_SDA 47
#define PIN_I2C_SCL 48
#define IMU_ADDR 0x6B     // QMI8658
#define RTC_ADDR 0x51     // PCF85063, keeps UTC while the bar is off (as long as the battery lasts)
#define TCA9554_POWER_PIN 6  // high keeps the bar on when it runs from the battery

#define PIN_BOOT 0   // active low
#define PIN_PWR 16   // active low
// Battery: ADC1 channel 3 through a 1:3 divider.

void board_init(void);                     // power latch, buses, screen, touch, buttons, motion sensor
void board_present(const uint32_t *px);    // show a 640 x 172 picture (0x00RRGGBB); one task only
bool board_touch(float *x, float *y);      // where a finger is, in picture pixels; false when there's none
void board_side(int quarter);              // 1 or 3: which long edge it's lying on
void board_backlight(uint8_t level);   // 0 = off, 255 = full
uint8_t board_backlight_level(void);

// Accelerometer in g. Returns false if the sensor didn't answer.
bool board_accel(float *x, float *y, float *z);
float board_battery_volts(void);         // reads the ADC now (16 samples)
void board_battery_update(void);         // call every ~20 s from one task
float board_battery_last(void);          // smoothed volts from the last update, 0 before the first
void board_power_off(void);
void *board_i2c_bus(void);            // the main I2C bus (i2c_master_bus_handle_t), shared with the mic chip
bool board_rtc_get(int64_t *epoch);    // false if there's no clock chip or it lost the time
bool board_rtc_set(int64_t epoch);            // only does anything on battery

bool board_boot_pressed(void);
bool board_pwr_pressed(void);
