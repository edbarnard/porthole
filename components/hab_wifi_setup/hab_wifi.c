// Habitaculum: Wi-Fi station, setup mode and mDNS. See hab_wifi.h.
#include "hab_wifi.h"
#include "hab_settings.h"
#include "dns_server.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "mdns.h"

static const char *TAG = "hab_wifi";

ESP_EVENT_DEFINE_BASE(HAB_WIFI_EVENT);

#define CONNECTED_BIT BIT0
#define FAILED_BIT BIT1  // a connection attempt ended (see s_last_reason)
#define SETUP_TIMEOUT_MIN 15

static EventGroupHandle_t s_events;
static esp_netif_t *s_sta, *s_ap;
static volatile bool s_setup;
static volatile uint8_t s_last_reason;
static char s_product[24] = "Device";
static char s_default_name[33];
static char s_ap_ssid[33];
static char s_ip[16];
static char s_hostname[33];
static bool s_wifi_started;           // esp_wifi_start() has run (the driver's mode says nothing about that)
static volatile bool s_joined_home;   // setup: the chosen network worked
static int s_ap_clients;              // phones on the setup network
static hab_wifi_scan_t s_scan;

const char *hab_wifi_product(void) { return s_product; }
const char *hab_wifi_hostname(void) { return s_hostname; }
const char *hab_wifi_setup_ssid(void) { return s_ap_ssid; }
bool hab_wifi_in_setup(void) { return s_setup; }
const char *hab_wifi_ip(void) { return s_ip; }
const hab_wifi_scan_t *hab_wifi_scan_results(void) { return &s_scan; }

void hab_wifi_name_for(const char *name, char *out, size_t len)
{
    if (name && name[0]) {
        strlcpy(out, name, len);
    } else if (s_default_name[0]) {
        strlcpy(out, s_default_name, len);
    } else {
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);  // the same digits as the setup network's name
        char prefix[24];
        size_t i = 0;
        for (; s_product[i] && i < sizeof(prefix) - 1; i++) {
            prefix[i] = (char)tolower((unsigned char)s_product[i]);
        }
        prefix[i] = '\0';
        snprintf(out, len, "%s-%02x%02x", prefix, mac[4], mac[5]);
    }
}

bool hab_wifi_name_valid(const char *name)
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

void hab_wifi_forget(void)
{
    hab_settings_forget_wifi();
    // Also any copy left in the Wi-Fi driver's own storage (firmware that saved the network
    // there): hab_wifi_start() would otherwise adopt it again on the next start.
    esp_wifi_restore();
}

static void post(int32_t id, const void *data, size_t size)
{
    // From the event task itself (the handler below) waiting would block the loop.
    esp_event_post(HAB_WIFI_EVENT, id, data, size, 0);
}

static void post_setup(int32_t id)
{
    hab_wifi_setup_info_t info = {0};
    strlcpy(info.ssid, s_ap_ssid, sizeof(info.ssid));
    snprintf(info.qr, sizeof(info.qr), "WIFI:T:nopass;S:%s;;", s_ap_ssid);
    post(id, &info, sizeof(info));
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
            post_setup(s_ap_clients > 0 ? HAB_WIFI_EVENT_SETUP_PHONE_JOINED : HAB_WIFI_EVENT_SETUP_PHONE_LEFT);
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
        if (!s_setup) {  // in setup mode, only hab_wifi_try_station() connects
            ESP_LOGW(TAG, "Disconnected (reason %d); retrying", ev->reason);
            esp_wifi_connect();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "Connected, IP %s (http://%s.local/)", s_ip, s_hostname);
        xEventGroupSetBits(s_events, CONNECTED_BIT);
        hab_wifi_conn_info_t info = {0};
        strlcpy(info.ip, s_ip, sizeof(info.ip));
        strlcpy(info.hostname, s_hostname, sizeof(info.hostname));
        post(HAB_WIFI_EVENT_GOT_IP, &info, sizeof(info));
    }
}

void hab_wifi_start(const hab_wifi_config_t *cfg)
{
    if (cfg && cfg->product && cfg->product[0]) {
        strlcpy(s_product, cfg->product, sizeof(s_product));
    }
    if (cfg && cfg->default_hostname) {
        strlcpy(s_default_name, cfg->default_hostname, sizeof(s_default_name));
    }
    s_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_ERR_INVALID_STATE) {  // already created (e.g. by the app) is fine
        ESP_ERROR_CHECK(err);
    }

    char ssid[HAB_SSID_LEN], pass[HAB_PASS_LEN], name[HAB_NAME_LEN];
    hab_settings_get_wifi(ssid, pass);
    hab_settings_get_name(name);
    hab_wifi_name_for(name, s_hostname, sizeof(s_hostname));
    s_sta = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_sta, s_hostname);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    // Mains power: no modem sleep, in every mode. Snappy HTTP responses, and in setup mode
    // phones that join from the QR code stay (with sleep on, iPhones dropped the setup
    // network within a second of their connectivity check).
    esp_err_t ps = esp_wifi_set_ps(WIFI_PS_NONE);
    if (ps != ESP_OK) {
        ESP_LOGW(TAG, "Couldn't turn off Wi-Fi power saving: %s", esp_err_to_name(ps));
    }
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    // Firmware that kept the network in the Wi-Fi driver's own storage: adopt it once, so
    // updating doesn't knock the device off the network.
    wifi_config_t wc = {0};
    if (!ssid[0] && esp_wifi_get_config(WIFI_IF_STA, &wc) == ESP_OK && wc.sta.ssid[0]) {
        strlcpy(ssid, (const char *)wc.sta.ssid, sizeof(ssid));
        strlcpy(pass, (const char *)wc.sta.password, sizeof(pass));
        hab_settings_set_wifi(ssid, pass);
        ESP_LOGI(TAG, "Adopted the network saved by earlier firmware");
    }
    // From here on hab_settings holds the only copy.
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    ESP_ERROR_CHECK(mdns_init());
    mdns_hostname_set(s_hostname);
    char instance[64];
    snprintf(instance, sizeof(instance), "%s %s", s_product, s_hostname);
    mdns_instance_name_set(instance);
    mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);

    if (!ssid[0]) {
        ESP_LOGW(TAG, "No Wi-Fi saved: starting setup");
        hab_wifi_setup_enter(false);
        return;
    }
    wifi_config_t sta = {0};
    strlcpy((char *)sta.sta.ssid, ssid, sizeof(sta.sta.ssid));
    strlcpy((char *)sta.sta.password, pass, sizeof(sta.sta.password));
    memset(pass, 0, sizeof(pass));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
    ESP_ERROR_CHECK(esp_wifi_start());
    s_wifi_started = true;
}

bool hab_wifi_wait_connected(int timeout_ms)
{
    if (!s_events) {
        return false;
    }
    EventBits_t bits = xEventGroupWaitBits(s_events, CONNECTED_BIT, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms));
    return (bits & CONNECTED_BIT) != 0;
}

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
    for (int i = 0; i < n && s_scan.count < HAB_WIFI_SCAN_MAX; i++) {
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

void hab_wifi_setup_enter(bool timeout)
{
    if (s_setup) {
        return;
    }
    s_setup = true;  // stops automatic reconnects

    // Scan first, as a station: once our own network is up, scanning would make it hop channels.
    // On a new device nothing has started the radio yet. (Its mode can't tell: an initialised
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
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "%.20s-Setup-%02X%02X", s_product, mac[4], mac[5]);  // SSIDs: 32 max
    if (!s_ap) {
        s_ap = esp_netif_create_default_wifi_ap();
        // DHCP option 114 tells newer phones where the setup page is.
        static const char uri[] = HAB_WIFI_SETUP_URL;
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
    hab_dns_server_start(HAB_WIFI_SETUP_IP);
    ESP_LOGI(TAG, "Setup network \"%s\" up; page at %s", s_ap_ssid, HAB_WIFI_SETUP_URL);

    post_setup(HAB_WIFI_EVENT_SETUP_STARTED);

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
    hab_wifi_setup_enter(true);
    vTaskDelete(NULL);
}

void hab_wifi_setup_request(void)
{
    xTaskCreate(setup_task, "setup", 4096, NULL, 4, NULL);
}

esp_err_t hab_wifi_try_station(const char *ssid, const char *pass, int timeout_ms, char *why, size_t why_len)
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
