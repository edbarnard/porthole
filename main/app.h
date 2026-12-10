// Firmware-side modules (everything ESP-specific that isn't board hardware).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "esp_err.h"
#include "esp_http_server.h"
#include "lvgl.h"

// settings.c: persistent settings in NVS. Nothing personal is compiled in.
typedef struct {
    char ssid[33];
    char pass[65];
    char tz[64];   // POSIX TZ string
    char lat[16];  // radar centre, decimal degrees as typed; empty = radar off
    char lon[16];
    char units[2];  // "C" or "F"
    char name[33];  // network name (<name>.local); empty = porthole-XXXX
} clock_config_t;

void settings_init(void);
void settings_load(clock_config_t *cfg);  // defaults for anything not saved
esp_err_t settings_save(const clock_config_t *cfg);
bool settings_has_admin(void);
bool settings_check_admin(const char *password);
esp_err_t settings_set_admin(const char *password);
void settings_clear_admin(void);
// Faces are face_manager indexes here; NVS keeps their names.
#define FACE_LIST_LEN 160
int settings_face_order(int *faces, int max);  // swipe order; 0 = all faces
void settings_set_face_order(const int *faces, int n);
int settings_get_start_face(void);  // face to start on, or -1: the last one shown
void settings_set_start_face(int index);
int settings_get_face(void);        // the last one shown
void settings_set_face(int index);
int settings_get_radar_km(void);
void settings_set_radar_km(int km);
void settings_get_update_branch(char *out, size_t len);  // "" = not chosen (the default branch)
void settings_set_update_branch(const char *branch);
bool settings_get_update_auto(void);  // install updates overnight (default on)
void settings_set_update_auto(bool on);
void settings_forget_wifi(void);    // just the saved network: the next start opens setup
void settings_factory_reset(void);  // erases all of NVS; restart afterwards

// display.c: LCD + touch + LVGL task (esp_lvgl_port). Returns the display.
lv_display_t *display_start(void);

// timekeeping.c: time zone, RTC -> system clock at boot, NTP -> RTC afterwards.
void timekeeping_init(const char *tz);
void timekeeping_start_sntp(void);

// net.c: Wi-Fi station + mDNS, or setup mode (own access point + captive portal).
#define NET_SCAN_MAX 16
typedef struct {
    int count;
    char ssid[NET_SCAN_MAX][33];
    bool open[NET_SCAN_MAX];
} net_scan_t;

// Joins cfg's network, or starts setup if none is saved (may fill cfg in from older firmware).
void net_start(clock_config_t *cfg);
bool net_wait_connected(int timeout_ms);
bool net_in_setup(void);
void net_enter_setup(bool timeout);  // blocking; `timeout`: restart if setup isn't finished
void net_request_setup(void);        // the same from the LVGL task, done in the background
const net_scan_t *net_scan_results(void);
const char *net_ip(void);  // station address once connected, else ""
const char *net_hostname(void);  // this clock's name on the network (<name>.local)
// The network name settings `name` give: itself, or the default "porthole-XXXX" (XXXX as in
// the setup network's name) when empty.
void net_name_for(const char *name, char *out, size_t len);
bool net_name_valid(const char *name);  // 1-32 of a-z, 0-9 and '-', not starting/ending with '-'
void net_forget_wifi(void);  // forget the saved network everywhere (also older firmware's copy)
// Setup mode: try joining a network. On failure `why` says what went wrong.
esp_err_t net_try_station(const char *ssid, const char *pass, int timeout_ms, char *why, size_t why_len);

// dns_server.c: answers every name with `ip` (setup mode's captive portal).
void dns_server_start(const char *ip);

// web.c: settings page, status JSON and firmware upload.
void web_start(void);

// ota.c: firmware upload handler (for web.c) and rollback confirmation.
esp_err_t ota_post_handler(httpd_req_t *req);
bool ota_project_ok(const char *project_name);  // firmware built from this project (old names too)
void ota_confirm_when_healthy(void);

// radar_fetch.c: polls adsb.fi for aircraft while the radar face is shown.
void radar_fetch_start(void);
// GET a URL into a malloc'd PSRAM buffer (NUL-terminated; free it). Returns the HTTP
// status, or -1 if there was no connection.
int http_get_psram(const char *url, const char *user_agent, char **out);

// weather_fetch.c: fetches the Open-Meteo forecast while the weather face is shown.
void weather_fetch_start(const clock_config_t *cfg);

// update.c: pulls firmware from the GitHub releases of CONFIG_CLOCK_UPDATE_REPO. Checks
// every few hours, installs overnight if allowed, or when asked (tap on the clock, or
// the settings page).
typedef enum {
    UPDATE_OFF,         // this build has no update source
    UPDATE_UNKNOWN,     // not checked yet
    UPDATE_CHECKING,
    UPDATE_CURRENT,     // running what the branch has
    UPDATE_AVAILABLE,
    UPDATE_INSTALLING,
    UPDATE_FAILED,      // last check or install failed; see error
} update_state_t;

typedef struct {
    update_state_t state;
    char branch[24];
    bool automatic;
    char latest[32];  // version the branch has, once checked
    time_t checked;   // last successful check; 0 = never
    int progress;     // percent, while installing
    char error[64];
} update_info_t;

void update_start(void);
void update_get(update_info_t *out);
bool update_branch_valid(const char *branch);
const char *update_branch_name(int i);  // i-th branch a clock can follow, or NULL past the end
void update_configure(const char *branch, bool automatic);  // saves; checks again if the branch changed
void update_request(bool install);  // check now; with install, also install what's there
