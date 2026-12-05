// PCF85063 real-time clock. Holds UTC so DST/time-zone changes never touch it.
#include "board.h"

#include "esp_check.h"

static const char *TAG = "rtc";

#define PCF85063_ADDR 0x51
#define REG_CTRL1 0x00
#define REG_SECONDS 0x04  // seconds..years: 7 consecutive BCD registers
#define CTRL1_12_24 0x02
#define SECONDS_OS 0x80   // oscillator-stopped flag: time is not trustworthy

static i2c_master_dev_handle_t s_dev;

static uint8_t bcd2bin(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
static uint8_t bin2bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

esp_err_t board_rtc_init(void)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = PCF85063_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(board_i2c_bus(), &cfg, &s_dev), TAG, "add dev");

    // Make sure the hours register is in 24 h mode.
    uint8_t reg = REG_CTRL1, ctrl1;
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_dev, &reg, 1, &ctrl1, 1, 50), TAG, "read ctrl1");
    if (ctrl1 & CTRL1_12_24) {
        uint8_t w[2] = {REG_CTRL1, (uint8_t)(ctrl1 & ~CTRL1_12_24)};
        ESP_RETURN_ON_ERROR(i2c_master_transmit(s_dev, w, sizeof(w), 50), TAG, "write ctrl1");
    }
    return ESP_OK;
}

esp_err_t board_rtc_read(struct tm *utc, bool *valid)
{
    uint8_t reg = REG_SECONDS, b[7];
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_dev, &reg, 1, b, sizeof(b), 50), TAG, "read");
    *utc = (struct tm){
        .tm_sec = bcd2bin(b[0] & 0x7F),
        .tm_min = bcd2bin(b[1] & 0x7F),
        .tm_hour = bcd2bin(b[2] & 0x3F),
        .tm_mday = bcd2bin(b[3] & 0x3F),
        .tm_wday = b[4] & 0x07,
        .tm_mon = bcd2bin(b[5] & 0x1F) - 1,
        .tm_year = bcd2bin(b[6]) + 100,  // registers hold 2000..2099
    };
    *valid = !(b[0] & SECONDS_OS) && utc->tm_year >= 124;  // >= 2024
    return ESP_OK;
}

esp_err_t board_rtc_write(const struct tm *utc)
{
    uint8_t w[8] = {
        REG_SECONDS,
        bin2bcd(utc->tm_sec),  // also clears the OS flag
        bin2bcd(utc->tm_min),
        bin2bcd(utc->tm_hour),
        bin2bcd(utc->tm_mday),
        (uint8_t)utc->tm_wday,
        bin2bcd(utc->tm_mon + 1),
        bin2bcd(utc->tm_year % 100),
    };
    return i2c_master_transmit(s_dev, w, sizeof(w), 50);
}
