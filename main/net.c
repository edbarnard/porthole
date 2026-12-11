// Wi-Fi: station mode with automatic reconnect when a network is saved, otherwise
// setup mode. Plus mDNS (<hostname>.local).
//
// Setup mode: the clock opens its own open network "Porthole-Setup-XXXX" (AP + station,
// so it can still scan and test credentials), answers every DNS name with its own
// address so phones pop up the setup page (captive portal), and shows how to join on
// screen. It starts on a fresh clock, or on request (holding the screen); a requested
// setup gives up after SETUP_TIMEOUT_MIN by restarting. It never starts by itself
// because the saved network is unreachable: a router outage mustn't leave an open
// network up.
#include "app.h"
#include "clock_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "mdns.h"

static const char *TAG = "net";

#define CONNECTED_BIT BIT0
#define FAILED_BIT BIT1  // a connection attempt ended (see s_last_reason)
#define SETUP_TIMEOUT_MIN 15
#define SETUP_IP "192.168.4.1"

static EventGroupHandle_t s_events;
static esp_netif_t *s_sta, *s_ap;
static volatile bool s_setup;
static volatile uint8_t s_last_reason;
static char s_ap_ssid[33];
static char s_ip[16];
static char s_hostname[33];
static bool s_wifi_started;
static volatile bool s_joined_home;  // setup: the chosen network worked (its own panel shows now)
static int s_ap_clients;              // phones on the setup network  // esp_wifi_start() has run (the driver's mode says nothing about that)
static net_scan_t s_scan;

#define ADDRESS_TOAST_MS 10000

void net_name_for(const char *name, char *out, size_t len)
{
    if (name && name[0]) {
        strlcpy(out, name, len);
    } else if (CONFIG_CLOCK_HOSTNAME[0]) {
        strlcpy(out, CONFIG_CLOCK_HOSTNAME, len);
    } else {
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);  // the same digits as "Porthole-Setup-XXXX"
        snprintf(out, len, "porthole-%02x%02x", mac[4], mac[5]);
    }
}

bool net_name_valid(const char *name)
{
    size_t n = strlen(name);
    if (n < 1 || n > 32 || name[0] == '-' || name[n - 1] == '-') {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
            return false;
        }
    }
    return true;
}

const char *net_hostname(void)
{
    return s_hostname;
}

void net_forget_wifi(void)
{
    settings_forget_wifi();
    // Also the copy firmware before 0.6 left in the Wi-Fi driver's storage: net_start()
    // would otherwise adopt it again on the next start.
    esp_wifi_restore();
}

// Put the address on screen (<name>.local doesn't resolve on every network): for a few
// seconds after the first connection or a new address, and in the hold-for-setup hint.
static void show_address(void)
{
    static char shown[16];
    char url[96];
    snprintf(url, sizeof(url), "Access settings at:\nhttp://%s.local\nhttp://%s", s_hostname, s_ip);
    if (!lvgl_port_lock(1000)) {
        return;  // don't hold up the event loop if the UI is busy
    }
    clock_ui_set_address(url);
    if (!s_setup && strcmp(shown, s_ip) != 0) {  // setup shows its own "Connected" panel
        strlcpy(shown, s_ip, sizeof(shown));
        clock_ui_show_toast(url, ADDRESS_TOAST_MS);
    }
    lvgl_port_unlock();
}

// The setup screen: how to join, or, once a phone has joined, what to do if its setup page
// doesn't open by itself (iPhones that joined from the QR code often wait until the
// network is tapped in Settings).
static void show_setup_panel(bool phone_joined)
{
    char qr[64], text[160];
    if (phone_joined) {
        snprintf(text, sizeof(text),
                 "Phone connected\n\nIf the setup page\ndoesn't open, tap\n%s\nin Wi-Fi settings,\nor open " SETUP_IP,
                 s_ap_ssid);
    } else {
        snprintf(qr, sizeof(qr), "WIFI:T:nopass;S:%s;;", s_ap_ssid);
        snprintf(text, sizeof(text), "Scan to join Wi-Fi\n%s\nthen open " SETUP_IP, s_ap_ssid);
    }
    if (!lvgl_port_lock(1000)) {
        return;
    }
    clock_ui_show_panel("Porthole setup", phone_joined ? NULL : qr, text);
    lvgl_port_unlock();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && (id == WIFI_EVENT_AP_STACONNECTED || id == WIFI_EVENT_AP_STADISCONNECTED)) {
        int before = s_ap_clients;
        s_ap_clients += id == WIFI_EVENT_AP_STACONNECTED ? 1 : -1;
        if (s_ap_clients < 0) {
            s_ap_clients = 0;
        }
        if (s_setup && !s_joined_home && (before == 0) != (s_ap_clients == 0)) {
            show_setup_panel(s_ap_clients > 0);
        }
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (!s_setup) {
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = data;
        s_last_reason = ev->reason;
        xEventGroupClearBits(s_events, CONNECTED_BIT);
        xEventGroupSetBits(s_events, FAILED_BIT);
        if (!s_setup) {  // in setup mode, only net_try_station() connects
            ESP_LOGW(TAG, "Disconnected (reason %d); retrying", ev->reason);
            esp_wifi_connect();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "Connected, IP %s (http://%s.local/)", s_ip, s_hostname);
        xEventGroupSetBits(s_events, CONNECTED_BIT);
        show_address();
    }
}

void net_start(clock_config_t *cfg)
{
    s_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    net_name_for(cfg->name, s_hostname, sizeof(s_hostname));
    s_sta = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_sta, s_hostname);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    // Always on USB power: no modem sleep, in every mode. Snappy HTTP responses, and in
    // setup mode phones that join from the QR code stay (with sleep on, iPhones dropped
    // the setup network within a second of their connectivity check).
    esp_err_t ps = esp_wifi_set_ps(WIFI_PS_NONE);
    if (ps != ESP_OK) {
        ESP_LOGW(TAG, "Couldn't turn off Wi-Fi power saving: %s", esp_err_to_name(ps));
    }
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    // Firmware before 0.6 had the network compiled in; the Wi-Fi driver kept its own copy
    // in NVS. Adopt it once, so updating doesn't knock the clock off the network.
    wifi_config_t wc = {0};
    if (!cfg->ssid[0] && esp_wifi_get_config(WIFI_IF_STA, &wc) == ESP_OK && wc.sta.ssid[0]) {
        strlcpy(cfg->ssid, (const char *)wc.sta.ssid, sizeof(cfg->ssid));
        strlcpy(cfg->pass, (const char *)wc.sta.password, sizeof(cfg->pass));
        settings_save(cfg);
        ESP_LOGI(TAG, "Adopted the network saved by earlier firmware");
    }
    // From here on our settings are the only copy.
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    ESP_ERROR_CHECK(mdns_init());
    mdns_hostname_set(s_hostname);
    char instance[48];
    snprintf(instance, sizeof(instance), "Porthole %s", s_hostname);
    mdns_instance_name_set(instance);
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);

    if (!cfg->ssid[0]) {
        ESP_LOGW(TAG, "No Wi-Fi saved: starting setup");
        net_enter_setup(false);
        return;
    }
    wifi_config_t sta = {0};
    strlcpy((char *)sta.sta.ssid, cfg->ssid, sizeof(sta.sta.ssid));
    strlcpy((char *)sta.sta.password, cfg->pass, sizeof(sta.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
    ESP_ERROR_CHECK(esp_wifi_start());
    s_wifi_started = true;
}

bool net_wait_connected(int timeout_ms)
{
    if (!s_events) {
        return false;
    }
    EventBits_t bits = xEventGroupWaitBits(s_events, CONNECTED_BIT, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms));
    return (bits & CONNECTED_BIT) != 0;
}

bool net_in_setup(void) { return s_setup; }
const char *net_ip(void) { return s_ip; }
const net_scan_t *net_scan_results(void) { return &s_scan; }

static void scan(void)
{
    wifi_scan_config_t sc = {.show_hidden = false};
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) {
        ESP_LOGW(TAG, "Scan failed");
        return;
    }
    uint16_t n = 24;
    wifi_ap_record_t *recs = calloc(n, sizeof(*recs));
    if (!recs) {
        esp_wifi_clear_ap_list();
        return;
    }
    esp_wifi_scan_get_ap_records(&n, recs);  // strongest first
    s_scan.count = 0;
    for (int i = 0; i < n && s_scan.count < NET_SCAN_MAX; i++) {
        const char *ssid = (const char *)recs[i].ssid;
        bool dup = !ssid[0];
        for (int j = 0; j < s_scan.count && !dup; j++) {
            dup = strcmp(s_scan.ssid[j], ssid) == 0;
        }
        if (!dup) {
            strlcpy(s_scan.ssid[s_scan.count], ssid, sizeof(s_scan.ssid[0]));
            s_scan.open[s_scan.count] = recs[i].authmode == WIFI_AUTH_OPEN;
            s_scan.count++;
        }
    }
    free(recs);
    ESP_LOGI(TAG, "Scan found %d networks", s_scan.count);
}

static void setup_timeout(void *arg)
{
    ESP_LOGW(TAG, "Setup not finished in %d min; restarting", SETUP_TIMEOUT_MIN);
    esp_restart();
}

void net_enter_setup(bool timeout)
{
    if (s_setup) {
        return;
    }
    s_setup = true;  // stops automatic reconnects

    // Scan first, as a station: once our own network is up, scanning would make it hop channels.
    // On a new clock nothing has started the radio yet. (Its mode can't tell: an initialised
    // but stopped driver already reports station mode, and then nothing was ever broadcast.)
    if (!s_wifi_started) {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_start());
        s_wifi_started = true;
    } else {
        esp_wifi_disconnect();
    }
    scan();

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "Porthole-Setup-%02X%02X", mac[4], mac[5]);
    if (!s_ap) {
        s_ap = esp_netif_create_default_wifi_ap();
        // DHCP option 114 tells newer phones where the setup page is.
        static const char uri[] = "http://" SETUP_IP "/";
        esp_netif_dhcps_stop(s_ap);
        esp_netif_dhcps_option(s_ap, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, (void *)uri, strlen(uri));
        esp_netif_dhcps_start(s_ap);
    }
    wifi_config_t ap = {
        .ap = {.channel = 6, .authmode = WIFI_AUTH_OPEN, .max_connection = 4},
    };
    strlcpy((char *)ap.ap.ssid, s_ap_ssid, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = (uint8_t)strlen(s_ap_ssid);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    dns_server_start(SETUP_IP);
    ESP_LOGI(TAG, "Setup network \"%s\" up; page at http://%s/", s_ap_ssid, SETUP_IP);

    show_setup_panel(false);

    if (timeout) {
        const esp_timer_create_args_t args = {.callback = setup_timeout, .name = "setup_timeout"};
        esp_timer_handle_t t;
        if (esp_timer_create(&args, &t) == ESP_OK) {
            esp_timer_start_once(t, (uint64_t)SETUP_TIMEOUT_MIN * 60 * 1000000);
        }
    }
}

static void setup_task(void *arg)
{
    net_enter_setup(true);
    vTaskDelete(NULL);
}

void net_request_setup(void)
{
    // Called from the LVGL task (the hold gesture): do the Wi-Fi work elsewhere.
    xTaskCreate(setup_task, "setup", 4096, NULL, 4, NULL);
}

esp_err_t net_try_station(const char *ssid, const char *pass, int timeout_ms, char *why, size_t why_len)
{
    why[0] = '\0';
    wifi_config_t sta = {0};
    strlcpy((char *)sta.sta.ssid, ssid, sizeof(sta.sta.ssid));
    strlcpy((char *)sta.sta.password, pass, sizeof(sta.sta.password));
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &sta);

    int64_t until = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (esp_timer_get_time() < until) {
        xEventGroupClearBits(s_events, CONNECTED_BIT | FAILED_BIT);
        s_last_reason = 0;
        esp_wifi_connect();
        int left = (int)((until - esp_timer_get_time()) / 1000);
        EventBits_t bits = xEventGroupWaitBits(s_events, CONNECTED_BIT | FAILED_BIT, pdFALSE, pdFALSE,
                                               pdMS_TO_TICKS(left > 0 ? left : 1));
        if (bits & CONNECTED_BIT) {
            s_joined_home = true;  // the caller shows "Connected"; phones leaving mustn't replace it
            return ESP_OK;
        }
        uint8_t r = s_last_reason;
        if (r == WIFI_REASON_AUTH_FAIL || r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
            r == WIFI_REASON_HANDSHAKE_TIMEOUT || r == WIFI_REASON_MIC_FAILURE) {
            snprintf(why, why_len, "The password was not accepted.");
            esp_wifi_disconnect();
            return ESP_FAIL;
        }
        if (r == WIFI_REASON_NO_AP_FOUND) {
            snprintf(why, why_len, "No network with that name is in range.");
        } else {
            snprintf(why, why_len, "Could not connect (reason %d).", r);
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    esp_wifi_disconnect();
    if (!why[0]) {
        snprintf(why, why_len, "Timed out connecting.");
    }
    return ESP_FAIL;
}
