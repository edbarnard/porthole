// Hardware support for the Waveshare ESP32-S3-Touch-LCD-2.1.
//
// Pin map and the ST7701S init sequence come from Waveshare's demo
// (ESP32-S3-Touch-LCD-2.1-Demo.zip, ESP-IDF example). Nothing here depends on LVGL.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"
#include "esp_lcd_types.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_LCD_H_RES 480
#define BOARD_LCD_V_RES 480

// TCA9554 IO expander (I2C 0x20) bits: EXIO1..EXIO8 = bit 0..7.
#define BOARD_EXIO_LCD_RST 0
#define BOARD_EXIO_TP_RST  1
#define BOARD_EXIO_LCD_CS  2
#define BOARD_EXIO_BUZZER  7

// Shared I2C bus (SDA 15, SCL 7) and the IO expander. Call first.
esp_err_t board_init(void);
i2c_master_bus_handle_t board_i2c_bus(void);
esp_err_t board_exio_set(int bit, bool level);

// Panel: ST7701S configured over 3-wire SPI, then driven as a 16-bit RGB panel
// with two PSRAM frame buffers (for tear-free double buffering).
esp_err_t board_lcd_init(size_t bounce_buffer_px, esp_lcd_panel_handle_t *out_panel);

// Backlight PWM on GPIO 6. percent 0..100, perceptually scaled.
esp_err_t board_backlight_init(void);
void board_backlight_set(uint8_t percent);

// CST820 capacitive touch (I2C 0x15), single point.
typedef struct {
    bool pressed;
    uint16_t x, y;
} board_touch_point_t;
esp_err_t board_touch_init(void);
esp_err_t board_touch_read(board_touch_point_t *pt);

// PCF85063 RTC (I2C 0x51). Stores UTC. `valid` is false if the oscillator
// stopped (e.g. first power-up without a backup cell) since the last write.
esp_err_t board_rtc_init(void);
esp_err_t board_rtc_read(struct tm *utc, bool *valid);
esp_err_t board_rtc_write(const struct tm *utc);

void board_buzzer(bool on);

#ifdef __cplusplus
}
#endif
