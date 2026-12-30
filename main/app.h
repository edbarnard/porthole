// Porthole's firmware-side modules. Wi-Fi, settings storage, the web server, updates and
// timekeeping come from the Habitaculum components (components/hab_*).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "lvgl.h"

#define PORTHOLE_PRODUCT "Porthole"
#define SETUP_HOLD_MS 8000  // hold the screen this long to open Wi-Fi setup

// settings.c: Porthole's own settings (hab_settings keeps Wi-Fi, name, time zone, password).
typedef struct {
    char lat[16];  // radar center, decimal degrees as typed; empty = radar off
    char lon[16];
    char units[2];  // "C" or "F"
} clock_config_t;

void settings_load(clock_config_t *cfg);  // defaults for anything not saved
esp_err_t settings_save(const clock_config_t *cfg);
// Faces are face_manager indexes here; NVS keeps their names.
#define FACE_LIST_LEN 160
int settings_face_order(int *faces, int max);  // swipe order; 0 = all faces
void settings_set_face_order(const int *faces, int n);
int settings_get_start_face(void);  // face to start on, or -1: the last one shown
void settings_set_start_face(int index);
int settings_get_solar_center(void);  // a clock_ui_solar_center_t: solar dial sub-dial
void settings_set_solar_center(int center);
int settings_get_face(void);        // the last one shown
void settings_set_face(int index);
int settings_get_radar_km(void);
void settings_set_radar_km(int km);

// display.c: LCD + touch + LVGL task (esp_lvgl_port). Returns the display.
lv_display_t *display_start(void);

// screens.c: shows the library's events (setup, address, updates) with clock_ui.
void screens_start(void);

// web_porthole.c: Porthole's parts of the settings page (faces, location and units).
void web_porthole_start(void);

// radar_fetch.c: polls adsb.fi for aircraft while the radar face is shown.
void radar_fetch_start(void);

// weather_fetch.c: fetches the Open-Meteo forecast while the weather face is shown.
void weather_fetch_start(const clock_config_t *cfg);
