#include "app.h"
#include "board.h"
#include "clock_ui.h"
#include "radar.h"

#include <stdlib.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";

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
    ESP_ERROR_CHECK(board_init());

    // Restore the time from the RTC before anything is drawn.
    ESP_ERROR_CHECK(board_rtc_init());
    timekeeping_init();

    // Keep the backlight off until the first frame is rendered (no boot garbage).
    ESP_ERROR_CHECK(board_backlight_init());
    board_backlight_set(0);
    display_start();

    radar_configure(atof(CONFIG_CLOCK_RADAR_LAT), atof(CONFIG_CLOCK_RADAR_LON), CONFIG_CLOCK_RADAR_RANGE_KM);

    lvgl_port_lock(0);
    clock_ui_set_brightness_cb(set_brightness);
    clock_ui_start(settings_get_face(), settings_set_face);
    lvgl_port_unlock();

    vTaskDelay(pdMS_TO_TICKS(100));
    board_backlight_set(CONFIG_CLOCK_BACKLIGHT_PERCENT);

    net_start();
    timekeeping_start_sntp();
    ota_server_start();
    radar_fetch_start();
    ota_confirm_when_healthy();
}
