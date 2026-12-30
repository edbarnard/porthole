#include "app.h"
#include "hab_board.h"
#include "hab_board_display.h"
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
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";

// Face transitions dim the backlight (level 255 = the configured brightness).
static void set_brightness(uint8_t level)
{
    hab_board_backlight_set((uint8_t)(CONFIG_CLOCK_BACKLIGHT_PERCENT * level / 255));
}

// Holding the screen or BOOT (hab_board_watch_setup): the countdown, and then setup. Not while
// a panel is up (setup itself, or an update in progress). Both run in the library's hold task.
static void hold_countdown(uint32_t seconds_left)
{
    if (hab_board_display_lock(1000)) {
        clock_ui_show_hold_hint(seconds_left);
        hab_board_display_unlock();
    }
}

static void hold_done(void)
{
    bool panel = true;
    if (hab_board_display_lock(1000)) {
        panel = clock_ui_panel_shown();
        hab_board_display_unlock();
    }
    if (!panel) {
        hab_wifi_setup_request();
    }
}

void app_main(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    ESP_LOGI(TAG, "%s %s (IDF %s)", app->project_name, app->version, app->idf_ver);

    hab_settings_init("clock");  // the namespace Porthole has always used
    clock_config_t cfg;
    settings_load(&cfg);
    // The backlight starts off, so nothing shows until the first frame is drawn.
    ESP_ERROR_CHECK(hab_board_init());

    // Restore the time from the RTC before anything is drawn.
    char tz[HAB_TZ_LEN];
    hab_settings_get_tz(tz);
    hab_time_init(tz, hab_board_rtc_read, hab_board_rtc_write);

    hab_board_display_start();

    // Empty latitude/longitude give 0,0, which the radar treats as "no location".
    radar_configure(atof(cfg.lat), atof(cfg.lon), settings_get_radar_km());
    weather_configure(cfg.units[0] == 'F', radar_has_location());

    hab_board_display_lock(0);
    clock_ui_set_brightness_cb(set_brightness);
    int order[16];
    clock_ui_set_order(order, settings_face_order(order, 16));
    clock_ui_set_solar_dial_center(settings_get_solar_center());
    int start = settings_get_start_face();
    clock_ui_start(start >= 0 ? start : settings_get_face(), settings_set_face);
    hab_board_display_unlock();

    vTaskDelay(pdMS_TO_TICKS(100));
    hab_board_backlight_set(CONFIG_CLOCK_BACKLIGHT_PERCENT);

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

    hab_board_watch_setup(SETUP_HOLD_MS, hold_done, hold_countdown);
}
