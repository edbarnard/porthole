// LCD + touch -> LVGL, via esp_lvgl_port.
//
// Tear-free setup for the RGB panel: LVGL renders straight into the panel's two
// PSRAM frame buffers ("direct mode"), only redrawing invalidated areas, and the
// buffers are swapped in sync with the panel's refresh. Bounce buffers in internal
// RAM feed the RGB peripheral so PSRAM contention (Wi-Fi, flash writes) doesn't
// cause the picture to drift.
#include "app.h"
#include "board.h"

#include "esp_log.h"
#include "esp_lvgl_port.h"

static const char *TAG = "display";

#define BOUNCE_BUFFER_LINES 20

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    board_touch_point_t pt;
    if (board_touch_read(&pt) == ESP_OK && pt.pressed) {
        data->point.x = pt.x;
        data->point.y = pt.y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

lv_display_t *display_start(void)
{
    esp_lcd_panel_handle_t panel;
    ESP_ERROR_CHECK(board_lcd_init(BOARD_LCD_H_RES * BOUNCE_BUFFER_LINES, &panel));
    ESP_ERROR_CHECK(board_touch_init());

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 4;
    port_cfg.task_stack = 8192;
    port_cfg.task_affinity = 1;  // core 1; Wi-Fi runs on core 0
    port_cfg.timer_period_ms = 5;
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

    const lvgl_port_display_cfg_t disp_cfg = {
        .panel_handle = panel,
        .buffer_size = BOARD_LCD_H_RES * BOARD_LCD_V_RES,
        .double_buffer = true,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_spiram = true,
            .direct_mode = true,
        },
    };
    const lvgl_port_display_rgb_cfg_t rgb_cfg = {
        .flags = {
            .bb_mode = true,
            .avoid_tearing = true,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp_rgb(&disp_cfg, &rgb_cfg);
    assert(disp);

    lvgl_port_lock(0);
    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(touch, disp);
    lv_indev_set_read_cb(touch, touch_read_cb);
    lvgl_port_unlock();

    ESP_LOGI(TAG, "LVGL %d.%d.%d running", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    return disp;
}
