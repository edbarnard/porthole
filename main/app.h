// Firmware-side modules (everything ESP-specific that isn't board hardware).
#pragma once

#include <stdbool.h>
#include "lvgl.h"

// display.c: LCD + touch + LVGL task (esp_lvgl_port). Returns the display.
lv_display_t *display_start(void);

// timekeeping.c: time zone, RTC -> system clock at boot, NTP -> RTC afterwards.
void timekeeping_init(void);
void timekeeping_start_sntp(void);

// net.c: Wi-Fi station + mDNS. Non-blocking; reconnects on its own.
void net_start(void);
bool net_wait_connected(int timeout_ms);

// ota.c: HTTP server (status + firmware upload) and rollback confirmation.
void ota_server_start(void);
void ota_confirm_when_healthy(void);

// settings.c: persistent settings in NVS.
void settings_init(void);
int settings_get_face(void);
void settings_set_face(int index);

// radar_fetch.c: polls adsb.fi for aircraft while the radar face is shown.
void radar_fetch_start(void);
