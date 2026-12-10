#include "app.h"
#include "board.h"
#include "clock_ui.h"
#include "radar.h"
#include "weather.h"

#include <stdlib.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";

#define SETUP_HOLD_MS 8000  // hold the screen this long to open Wi-Fi setup

// Face transitions dim the backlight (level 255 = the configured brightness).
static void set_brightness(uint8_t level)
{
    board_backlight_set((uint8_t)(CONFIG_CLOCK_BACKLIGHT_PERCENT * level / 255));
}

void app_main(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    ESP_LOGI(TAG, "%s %s (IDF %s)", app->project_name, app->version, app->idf_ver);

    settings_init();
    clock_config_t cfg;
    settings_load(&cfg);
    ESP_ERROR_CHECK(board_init());

    // Restore the time from the RTC before anything is drawn.
    ESP_ERROR_CHECK(board_rtc_init());
    timekeeping_init(cfg.tz);

    // Keep the backlight off until the first frame is rendered (no boot garbage).
    ESP_ERROR_CHECK(board_backlight_init());
    board_backlight_set(0);
    display_start();

    // Empty latitude/longitude give 0,0, which the radar treats as "no location".
    radar_configure(atof(cfg.lat), atof(cfg.lon), settings_get_radar_km());
    weather_configure(cfg.units[0] == 'F', radar_has_location());

    lvgl_port_lock(0);
    clock_ui_set_brightness_cb(set_brightness);
    int order[16];
    clock_ui_set_order(order, settings_face_order(order, 16));
    int start = settings_get_start_face();
    clock_ui_start(start >= 0 ? start : settings_get_face(), settings_set_face);
    clock_ui_set_hold_cb(SETUP_HOLD_MS, net_request_setup);
    lvgl_port_unlock();

    vTaskDelay(pdMS_TO_TICKS(100));
    board_backlight_set(CONFIG_CLOCK_BACKLIGHT_PERCENT);

    net_start(&cfg);
    timekeeping_start_sntp();
    web_start();
    radar_fetch_start();
    weather_fetch_start(&cfg);
    update_start();
    ota_confirm_when_healthy();
}
