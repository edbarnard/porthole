// Shows what the Habitaculum components report on the clock's screen: the setup screen, the
// settings address, the update badge and progress. The library posts events; the handlers
// here run in the event task and draw with clock_ui.
#include "app.h"
#include "clock_ui.h"
#include "hab_updates.h"
#include "hab_web.h"
#include "hab_wifi.h"

#include <stdio.h>
#include <string.h>
#include "esp_event.h"
#include "hab_board_display.h"

#define ADDRESS_TOAST_MS 10000

static bool lock(void)
{
    return hab_board_display_lock(1000);  // don't hold up the event loop for long if the UI is busy
}

// The setup screen: how to join, or, once a phone has joined, what to do if its setup page
// doesn't open by itself (iPhones that joined from the QR code often wait until the network
// is tapped in Settings).
static void show_setup(const hab_wifi_setup_info_t *info, bool phone_joined)
{
    char text[160];
    if (phone_joined) {
        snprintf(text, sizeof(text),
                 "Phone connected\n\nIf the setup page\ndoesn't open, tap\n%s\nin Wi-Fi settings,\nor open " HAB_WIFI_SETUP_IP,
                 info->ssid);
    } else {
        snprintf(text, sizeof(text), "Scan to join Wi-Fi\n%s\nthen open " HAB_WIFI_SETUP_IP, info->ssid);
    }
    if (lock()) {
        clock_ui_show_panel(PORTHOLE_PRODUCT " setup", phone_joined ? NULL : info->qr, text);
        hab_board_display_unlock();
    }
}

// Put the address on screen (<name>.local doesn't resolve on every network): for a few
// seconds after the first connection or a new address, and in the hold-for-setup hint.
static void show_address(const hab_wifi_conn_info_t *info)
{
    static char shown[16];
    char url[96];
    snprintf(url, sizeof(url), "Access settings at:\nhttp://%s.local\nhttp://%s", info->hostname, info->ip);
    if (!lock()) {
        return;
    }
    clock_ui_set_address(url);
    if (!hab_wifi_in_setup() && strcmp(shown, info->ip) != 0) {  // setup shows its own "Connected" panel
        strlcpy(shown, info->ip, sizeof(shown));
        clock_ui_show_toast(url, ADDRESS_TOAST_MS);
    }
    hab_board_display_unlock();
}

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    switch (id) {
    case HAB_WIFI_EVENT_SETUP_STARTED:
    case HAB_WIFI_EVENT_SETUP_PHONE_LEFT:
        show_setup(data, false);
        break;
    case HAB_WIFI_EVENT_SETUP_PHONE_JOINED:
        show_setup(data, true);
        break;
    case HAB_WIFI_EVENT_GOT_IP:
        show_address(data);
        break;
    }
}

static void on_web(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == HAB_WEB_EVENT_SETUP_SAVED) {
        const hab_web_setup_saved_t *s = data;
        char text[96];
        snprintf(text, sizeof(text), "http://%s.local\n%s\n\nRestarting shortly", s->hostname, s->ip);
        if (lock()) {
            clock_ui_show_panel("Connected", NULL, text);
            hab_board_display_unlock();
        }
    }
}

// The badge's tap runs in the LVGL task: just ask the update task.
static void badge_tapped(void)
{
    hab_updates_request(true);
}

static void on_update(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (!lock()) {
        return;
    }
    if (id == HAB_UPDATE_EVENT_AVAILABLE) {
        bool available = *(const bool *)data;
        clock_ui_set_update_badge(available ? "Update available: tap" : NULL, badge_tapped);
    } else if (id == HAB_UPDATE_EVENT_PROGRESS) {
        const hab_update_progress_t *p = data;
        char text[96];
        if (p->percent < 0) {
            snprintf(text, sizeof(text), "Downloading\n%s", p->version);
        } else {
            snprintf(text, sizeof(text), "Downloading\n%s\n\n%d%%", p->version, p->percent);
        }
        clock_ui_show_panel("Updating", NULL, text);
    } else if (id == HAB_UPDATE_EVENT_INSTALLED) {
        clock_ui_show_panel("Updating", NULL, "Installed.\nRestarting...");
    } else if (id == HAB_UPDATE_EVENT_FAILED) {
        clock_ui_hide_panel();
        clock_ui_show_toast("Update failed", 5000);
    }
    hab_board_display_unlock();
}

void screens_start(void)
{
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(err);
    }
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_WEB_EVENT, ESP_EVENT_ANY_ID, on_web, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(HAB_UPDATE_EVENT, ESP_EVENT_ANY_ID, on_update, NULL));
}
