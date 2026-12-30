#include "app.h"
#include "board.h"
#include "clock_ui.h"
#include "hab_settings.h"
#include "hab_time.h"
#include "hab_updates.h"
#include "hab_web.h"
#include "hab_wifi.h"
#include "radar.h"
#include "weather.h"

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

    hab_settings_init("clock");  // the namespace Porthole has always used
    clock_config_t cfg;
    settings_load(&cfg);
    ESP_ERROR_CHECK(board_init());

    // Restore the time from the RTC before anything is drawn.
    ESP_ERROR_CHECK(board_rtc_init());
    char tz[HAB_TZ_LEN];
    hab_settings_get_tz(tz);
    hab_time_init(tz, board_rtc_read, board_rtc_write);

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
    clock_ui_set_solar_dial_center(settings_get_solar_center());
    int start = settings_get_start_face();
    clock_ui_start(start >= 0 ? start : settings_get_face(), settings_set_face);
    clock_ui_set_hold_cb(SETUP_HOLD_MS, hab_wifi_setup_request);
    lvgl_port_unlock();

    vTaskDelay(pdMS_TO_TICKS(100));
    board_backlight_set(CONFIG_CLOCK_BACKLIGHT_PERCENT);

    screens_start();  // before the library starts posting events
    const hab_wifi_config_t wifi = {.product = PORTHOLE_PRODUCT, .default_hostname = CONFIG_CLOCK_HOSTNAME};
    hab_wifi_start(&wifi);
    hab_time_start_sntp();
    const hab_web_config_t web = {.device = "clock", .setup_hint = "hold the clock's screen for 8 seconds"};
    hab_web_start(&web);
    web_porthole_start();
    radar_fetch_start();
    weather_fetch_start(&cfg);
    // "clock" was the project's name before it became "porthole": updates work across the rename.
    static const char *const also_accept[] = {"porthole", "clock", NULL};
    const hab_updates_config_t updates = {
        .firmware_file = "porthole.bin",
        .user_agent = "porthole-update",
        .also_accept = also_accept,
    };
    hab_updates_start(&updates);
    hab_updates_confirm_when_healthy();
}
