// Habitaculum: Wi-Fi station with automatic reconnect when a network is saved, otherwise
// setup mode. Plus mDNS (<name>.local).
//
// Setup mode: the device opens its own open network "<product>-Setup-XXXX" (AP + station,
// so it can still scan and test credentials), answers every DNS name with its own address
// so phones pop up the setup page (captive portal), and posts HAB_WIFI_EVENT_SETUP_STARTED
// so the app can show how to join. It starts on a new device, or on request
// (hab_wifi_setup_request()); a requested setup gives up after 15 minutes by restarting. It
// never starts by itself because the saved network is unreachable: a router outage mustn't
// leave an open network up.
//
// The network and name come from hab_settings. Wi-Fi power saving is off: these devices are
// assumed to run on mains power.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "esp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HAB_WIFI_SETUP_IP "192.168.4.1"
#define HAB_WIFI_SETUP_URL "http://" HAB_WIFI_SETUP_IP "/"

typedef struct {
    const char *product;           // e.g. "Porthole": "Porthole-Setup-XXXX", mDNS "Porthole <name>"
    const char *default_hostname;  // name when none is saved; NULL or "" = "<product in lower case>-xxxx"
} hab_wifi_config_t;

// --- Events (default event loop). Handlers run in the event task: keep them short.
ESP_EVENT_DECLARE_BASE(HAB_WIFI_EVENT);
typedef enum {
    HAB_WIFI_EVENT_SETUP_STARTED,       // hab_wifi_setup_info_t: show how to join
    HAB_WIFI_EVENT_SETUP_PHONE_JOINED,  // hab_wifi_setup_info_t: a phone is on the setup network
    HAB_WIFI_EVENT_SETUP_PHONE_LEFT,    // hab_wifi_setup_info_t: the last one left: show how to join again
    HAB_WIFI_EVENT_GOT_IP,              // hab_wifi_conn_info_t: on the network (also after an address change)
} hab_wifi_event_t;

typedef struct {
    char ssid[33];  // the setup network's name
    char qr[64];    // QR code text that joins it ("WIFI:T:nopass;S:...;;")
} hab_wifi_setup_info_t;

typedef struct {
    char ip[16];
    char hostname[33];
} hab_wifi_conn_info_t;

// --- Scan results (taken when setup starts)
#define HAB_WIFI_SCAN_MAX 16
typedef struct {
    int count;
    char ssid[HAB_WIFI_SCAN_MAX][33];
    bool open[HAB_WIFI_SCAN_MAX];
} hab_wifi_scan_t;

// Joins the saved network, or starts setup if none is saved. Call once, after hab_settings_init().
void hab_wifi_start(const hab_wifi_config_t *cfg);
bool hab_wifi_wait_connected(int timeout_ms);
bool hab_wifi_in_setup(void);
void hab_wifi_setup_enter(bool timeout);  // blocking; `timeout`: restart if setup isn't finished
void hab_wifi_setup_request(void);        // the same, done in the background (e.g. from the UI task)
const hab_wifi_scan_t *hab_wifi_scan_results(void);
const char *hab_wifi_ip(void);        // station address once connected, else ""
const char *hab_wifi_hostname(void);  // this device's name on the network (<name>.local)
const char *hab_wifi_setup_ssid(void);  // "<product>-Setup-XXXX"
const char *hab_wifi_product(void);

// The network name a saved name gives: itself, or the default when empty.
void hab_wifi_name_for(const char *name, char *out, size_t len);
bool hab_wifi_name_valid(const char *name);  // 1-32 of a-z, 0-9 and '-', not starting/ending with '-'
void hab_wifi_forget(void);  // forget the saved network everywhere (also the Wi-Fi driver's own copy)
// Setup mode: try joining a network. On failure `why` says what went wrong.
esp_err_t hab_wifi_try_station(const char *ssid, const char *pass, int timeout_ms, char *why, size_t why_len);

#ifdef __cplusplus
}
#endif
