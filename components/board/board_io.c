// I2C bus, TCA9554 IO expander, backlight, buzzer.
#include "board.h"

#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "board";

#define I2C_SDA 15
#define I2C_SCL 7
#define TCA9554_ADDR 0x20
#define TCA9554_REG_OUTPUT 0x01
#define TCA9554_REG_CONFIG 0x03

#define BACKLIGHT_GPIO 6
#define BACKLIGHT_RES LEDC_TIMER_13_BIT
#define BACKLIGHT_MAX ((1 << 13) - 1)

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_exio;
static SemaphoreHandle_t s_exio_lock;
static uint8_t s_exio_out;

static esp_err_t exio_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_exio, buf, sizeof(buf), 100);
}

esp_err_t board_init(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_bus), TAG, "i2c bus");

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TCA9554_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_bus, &dev_cfg, &s_exio), TAG, "tca9554");
    s_exio_lock = xSemaphoreCreateMutex();

    // Resets and chip-select idle high; buzzer (active high) off.
    // Set outputs before switching pins to output mode so nothing glitches.
    s_exio_out = 0xFF & ~(1u << BOARD_EXIO_BUZZER);
    ESP_RETURN_ON_ERROR(exio_write(TCA9554_REG_OUTPUT, s_exio_out), TAG, "exio out");
    ESP_RETURN_ON_ERROR(exio_write(TCA9554_REG_CONFIG, 0x00), TAG, "exio cfg");
    return ESP_OK;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_bus;
}

esp_err_t board_exio_set(int bit, bool level)
{
    xSemaphoreTake(s_exio_lock, portMAX_DELAY);
    uint8_t next = level ? (s_exio_out | (1u << bit)) : (s_exio_out & ~(1u << bit));
    esp_err_t err = exio_write(TCA9554_REG_OUTPUT, next);
    if (err == ESP_OK) {
        s_exio_out = next;
    }
    xSemaphoreGive(s_exio_lock);
    return err;
}

void board_buzzer(bool on)
{
    board_exio_set(BOARD_EXIO_BUZZER, on);
}

esp_err_t board_backlight_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = BACKLIGHT_RES,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "ledc timer");
    ledc_channel_config_t ch = {
        .gpio_num = BACKLIGHT_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
    };
    return ledc_channel_config(&ch);
}

void board_backlight_set(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    // Square law: roughly perceptually even steps, and fine control when dim.
    uint32_t duty = (uint32_t)BACKLIGHT_MAX * percent * percent / 10000;
    if (percent > 0 && duty == 0) {
        duty = 1;
    }
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}
