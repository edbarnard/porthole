// CST820 touch controller (CST816-family register map). Single touch point.
#include "board.h"

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "touch";

#define CST820_ADDR 0x15
#define REG_FINGER_NUM 0x02    // followed by XH, XL, YH, YL
#define REG_DIS_AUTOSLEEP 0xFE

static i2c_master_dev_handle_t s_dev;

esp_err_t board_touch_init(void)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CST820_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(board_i2c_bus(), &cfg, &s_dev), TAG, "add dev");

    board_exio_set(BOARD_EXIO_TP_RST, false);
    vTaskDelay(pdMS_TO_TICKS(10));
    board_exio_set(BOARD_EXIO_TP_RST, true);
    vTaskDelay(pdMS_TO_TICKS(50));

    // Keep the controller awake so polling never hits a sleeping (NACKing) chip.
    uint8_t cmd[2] = {REG_DIS_AUTOSLEEP, 0x01};
    i2c_master_transmit(s_dev, cmd, sizeof(cmd), 50);
    return ESP_OK;
}

esp_err_t board_touch_read(board_touch_point_t *pt)
{
    uint8_t reg = REG_FINGER_NUM;
    uint8_t buf[5];
    pt->pressed = false;
    esp_err_t err = i2c_master_transmit_receive(s_dev, &reg, 1, buf, sizeof(buf), 50);
    if (err != ESP_OK) {
        return err;
    }
    if ((buf[0] & 0x0F) == 0) {
        return ESP_OK;
    }
    pt->x = ((buf[1] & 0x0F) << 8) | buf[2];
    pt->y = ((buf[3] & 0x0F) << 8) | buf[4];
    pt->pressed = pt->x < BOARD_LCD_H_RES && pt->y < BOARD_LCD_V_RES;
    return ESP_OK;
}
