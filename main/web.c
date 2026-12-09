// The clock's web server.
//
//   GET  /         settings page (Wi-Fi, time zone, radar location, admin password)
//   POST /save     save the settings; in setup mode, test the Wi-Fi first
//   GET  /result   progress of that test (setup mode)
//   POST /reset    factory reset
//   GET  /status   JSON: project, version, partition, uptime, memory, setup mode
//   POST /ota      firmware upload (ota.c), header "X-OTA-Token: <admin password>"
//
// The settings page needs the admin password (HTTP Basic auth, any user name), except in
// setup mode, which only someone at the clock can start, and before a password is set.
// Plain HTTP: the password crosses your LAN unencrypted, like most home gadgets.
#include "app.h"
#include "clock_ui.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"

static const char *TAG = "web";

#define MAX_FORM 2048
#define TRY_TIMEOUT_MS 20000
#define RESTART_AFTER_OK_MS 20000  // time for the phone to fetch the "connected" page

// Common zones; anything else can be typed as a POSIX TZ string.
static const char *const ZONES[][2] = {
    {"US Pacific (Los Angeles)", "PST8PDT,M3.2.0,M11.1.0"},
    {"US Mountain (Denver)", "MST7MDT,M3.2.0,M11.1.0"},
    {"US Arizona (Phoenix)", "MST7"},
    {"US Central (Chicago)", "CST6CDT,M3.2.0,M11.1.0"},
    {"US Eastern (New York)", "EST5EDT,M3.2.0,M11.1.0"},
    {"Alaska (Anchorage)", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"Hawaii (Honolulu)", "HST10"},
    {"UTC", "UTC0"},
    {"UK, Ireland, Portugal", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Central Europe (Paris, Berlin, Amsterdam)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Eastern Europe (Athens, Helsinki)", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"India", "IST-5:30"},
    {"China, Singapore, Perth", "CST-8"},
    {"Japan, Korea", "JST-9"},
    {"Australia East (Sydney, Melbourne)", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Australia (Brisbane)", "AEST-10"},
    {"New Zealand (Auckland)", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"Brazil (Sao Paulo)", "<-03>3"},
};
#define ZONE_COUNT ((int)(sizeof(ZONES) / sizeof(ZONES[0])))

typedef enum { TRY_IDLE, TRY_RUNNING, TRY_OK, TRY_FAILED } try_state_t;
static struct {
    volatile try_state_t state;
    clock_config_t cfg;
    char admin[65];
    char why[80];
} s_try;

// --- Helpers

static void put(httpd_req_t *req, const char *s)
{
    httpd_resp_sendstr_chunk(req, s);
}

static void putf(httpd_req_t *req, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    put(req, buf);
}

// Send `s` HTML-escaped (for text and attribute values).
static void put_esc(httpd_req_t *req, const char *s)
{
    char buf[160];
    size_t n = 0;
    for (; *s; s++) {
        const char *rep = NULL;
        switch (*s) {
        case '&': rep = "&amp;"; break;
        case '<': rep = "&lt;"; break;
        case '>': rep = "&gt;"; break;
        case '"': rep = "&quot;"; break;
        case '\'': rep = "&#39;"; break;
        }
        size_t need = rep ? strlen(rep) : 1;
        if (n + need >= sizeof(buf)) {
            buf[n] = '\0';
            put(req, buf);
            n = 0;
        }
        if (rep) {
            memcpy(buf + n, rep, need);
        } else {
            buf[n] = *s;
        }
        n += need;
    }
    buf[n] = '\0';
    if (n) {
        put(req, buf);
    }
}

static void url_decode(const char *in, char *out, size_t len)
{
    size_t n = 0;
    while (*in && n + 1 < len) {
        if (*in == '+') {
            out[n++] = ' ';
            in++;
        } else if (*in == '%' && isxdigit((unsigned char)in[1]) && isxdigit((unsigned char)in[2])) {
            char hex[3] = {in[1], in[2], 0};
            out[n++] = (char)strtol(hex, NULL, 16);
            in += 3;
        } else {
            out[n++] = *in++;
        }
    }
    out[n] = '\0';
}

static void form_get(const char *body, const char *key, char *out, size_t len)
{
    char raw[200];  // a 63-character password, fully %-encoded, fits
    out[0] = '\0';
    if (httpd_query_key_value(body, key, raw, sizeof(raw)) == ESP_OK) {
        url_decode(raw, out, len);
    }
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS((uint32_t)(uintptr_t)arg));
    esp_restart();
}

static void restart_later(uint32_t ms)
{
    xTaskCreate(restart_task, "restart", 2048, (void *)(uintptr_t)ms, 5, NULL);
}

static bool authorized(httpd_req_t *req)
{
    if (net_in_setup() || !settings_has_admin()) {
        return true;
    }
    char hdr[160];
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) == ESP_OK &&
        strncmp(hdr, "Basic ", 6) == 0) {
        unsigned char dec[120];
        size_t n = 0;
        if (mbedtls_base64_decode(dec, sizeof(dec) - 1, &n, (const unsigned char *)hdr + 6, strlen(hdr + 6)) == 0) {
            dec[n] = '\0';
            char *colon = strchr((char *)dec, ':');
            bool ok = colon && settings_check_admin(colon + 1);
            memset(dec, 0, sizeof(dec));
            if (ok) {
                return true;
            }
        }
    }
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"clock\"");
    httpd_resp_sendstr(req, "Admin password required.\n");
    return false;
}

static void redirect(httpd_req_t *req, const char *to)
{
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", to);
    httpd_resp_sendstr(req, "");
}

// --- Pages

static void page_start(httpd_req_t *req, const char *refresh)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    put(req, "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
             "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">");
    if (refresh) {
        putf(req, "<meta http-equiv=\"refresh\" content=\"%s\">", refresh);
    }
    put(req, "<title>Clock settings</title><style>"
             "body{font-family:-apple-system,system-ui,sans-serif;max-width:30em;margin:1.5em auto;padding:0 1em;"
             "background:#111;color:#ddd;line-height:1.4}h1{font-size:1.4em}a{color:#8cf}"
             "fieldset{border:1px solid #333;border-radius:8px;margin:1em 0;padding:.4em 1em 1em}legend{color:#8cf}"
             "label{display:block;margin:.7em 0 .2em}"
             "input,select{width:100%;box-sizing:border-box;padding:.55em;font-size:1em;background:#222;color:#eee;"
             "border:1px solid #444;border-radius:6px;margin:.15em 0}"
             "button{margin:.6em 0;padding:.7em 1.4em;font-size:1em;border:0;border-radius:6px;background:#2a7;color:#fff}"
             ".danger{background:#933}.note{color:#999;font-size:.85em;margin:.3em 0}"
             ".msg{background:#2a2410;border-left:4px solid #db3;padding:.6em .8em;margin:1em 0}"
             ".ok{background:#10261a;border-left-color:#3b7}</style></head><body><h1>Clock settings</h1>");
}

static void page_end(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    putf(req, "<p class=\"note\">%s %s</p></body></html>", app->project_name, app->version);
    put(req, NULL);
}

static void settings_page(httpd_req_t *req, const clock_config_t *c, const char *msg)
{
    page_start(req, NULL);
    if (msg) {
        put(req, "<div class=\"msg\">");
        put_esc(req, msg);
        put(req, "</div>");
    }
    if (net_in_setup()) {
        put(req, "<p>Choose the Wi-Fi network the clock should use. It checks the password before saving.</p>");
    }
    put(req, "<form method=\"post\" action=\"/save\"><fieldset><legend>Wi-Fi</legend><label>Network</label>");

    const net_scan_t *scan = net_scan_results();
    if (scan->count) {
        put(req, "<select onchange=\"if(this.value)document.getElementById('ssid').value=this.value\">"
                 "<option value=\"\">Pick a network nearby…</option>");
        for (int i = 0; i < scan->count; i++) {
            put(req, "<option value=\"");
            put_esc(req, scan->ssid[i]);
            put(req, "\">");
            put_esc(req, scan->ssid[i]);
            put(req, scan->open[i] ? " (open)</option>" : "</option>");
        }
        put(req, "</select>");
    }
    put(req, "<input id=\"ssid\" name=\"ssid\" maxlength=\"32\" required placeholder=\"Network name\" value=\"");
    put_esc(req, c->ssid);
    put(req, "\"><label>Password</label><input name=\"pass\" type=\"password\" maxlength=\"63\" autocomplete=\"off\"");
    put(req, c->pass[0] ? " placeholder=\"(unchanged)\">" : ">");
    put(req, "<p class=\"note\">Leave empty to keep the saved password, or for an open network.</p></fieldset>");

    put(req, "<fieldset><legend>Time zone</legend><select name=\"tzsel\">");
    bool preset = false;
    for (int i = 0; i < ZONE_COUNT; i++) {
        bool sel = strcmp(c->tz, ZONES[i][1]) == 0;
        preset |= sel;
        put(req, "<option value=\"");
        put_esc(req, ZONES[i][1]);
        put(req, sel ? "\" selected>" : "\">");
        put_esc(req, ZONES[i][0]);
        put(req, "</option>");
    }
    putf(req, "<option value=\"custom\"%s>Other: the POSIX TZ string below</option></select>",
         preset ? "" : " selected");
    put(req, "<input name=\"tz\" maxlength=\"63\" placeholder=\"e.g. CET-1CEST,M3.5.0,M10.5.0/3\" value=\"");
    put_esc(req, preset ? "" : c->tz);
    put(req, "\"><p class=\"note\">Strings for every zone: "
             "<a href=\"https://github.com/nayarsystems/posix_tz_db/blob/master/zones.csv\">posix_tz_db</a>.</p>"
             "</fieldset>");

    put(req, "<fieldset><legend>Flight radar location</legend><label>Latitude</label>"
             "<input name=\"lat\" inputmode=\"decimal\" maxlength=\"15\" value=\"");
    put_esc(req, c->lat);
    put(req, "\"><label>Longitude (east is positive)</label><input name=\"lon\" inputmode=\"decimal\" maxlength=\"15\" "
             "value=\"");
    put_esc(req, c->lon);
    put(req, "\"><p class=\"note\">Decimal degrees, e.g. 51.4775 and -0.4614. Sent to adsb.fi with every request. "
             "Leave both empty to turn the radar off.</p></fieldset>");

    bool has_admin = settings_has_admin();
    putf(req, "<fieldset><legend>Admin password</legend>"
              "<input name=\"admin\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\" "
              "placeholder=\"%s\"><label>Again</label>"
              "<input name=\"admin2\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\">",
         has_admin ? "(unchanged)" : "New password");
    putf(req, "<p class=\"note\">%s Protects this page and firmware uploads. If you forget it, hold the clock's "
              "screen for 8 seconds to open setup.</p></fieldset>",
         has_admin ? "" : "Not set yet: anyone on your network can open this page.");

    put(req, net_in_setup() ? "<button>Connect and save</button></form>" : "<button>Save and restart</button></form>");
    if (!net_in_setup()) {
        put(req, "<form method=\"post\" action=\"/reset\" onsubmit=\"return confirm("
                 "'Erase all settings, including Wi-Fi? The clock restarts in setup mode.')\">"
                 "<button class=\"danger\">Factory reset</button></form>");
    }
    page_end(req);
}

static void message_page(httpd_req_t *req, const char *refresh, bool ok, const char *html)
{
    page_start(req, refresh);
    putf(req, "<div class=\"msg%s\">%s</div>", ok ? " ok" : "", html);
    page_end(req);
}

// --- Handlers

static esp_err_t root_get(httpd_req_t *req)
{
    if (!authorized(req)) {
        return ESP_OK;
    }
    if (s_try.state == TRY_RUNNING || s_try.state == TRY_OK) {
        redirect(req, "/result");
        return ESP_OK;
    }
    clock_config_t c;
    settings_load(&c);
    settings_page(req, &c, NULL);
    return ESP_OK;
}

static void try_task(void *arg)
{
    esp_err_t err = net_try_station(s_try.cfg.ssid, s_try.cfg.pass, TRY_TIMEOUT_MS, s_try.why, sizeof(s_try.why));
    if (err == ESP_OK) {
        settings_save(&s_try.cfg);
        if (s_try.admin[0]) {
            settings_set_admin(s_try.admin);
        }
        s_try.state = TRY_OK;
        ESP_LOGI(TAG, "Joined \"%s\"; settings saved", s_try.cfg.ssid);
        char text[96];
        snprintf(text, sizeof(text), "http://%s.local\n%s\n\nRestarting shortly", CONFIG_CLOCK_HOSTNAME, net_ip());
        lvgl_port_lock(0);
        clock_ui_show_panel("Connected", NULL, text);
        lvgl_port_unlock();
        restart_later(RESTART_AFTER_OK_MS);
    } else {
        ESP_LOGW(TAG, "Couldn't join \"%s\": %s", s_try.cfg.ssid, s_try.why);
        s_try.state = TRY_FAILED;
    }
    memset(s_try.admin, 0, sizeof(s_try.admin));
    vTaskDelete(NULL);
}

static bool parse_coord(const char *s, double limit)
{
    char *end;
    double v = strtod(s, &end);
    while (*end == ' ') {
        end++;
    }
    return end != s && *end == '\0' && v >= -limit && v <= limit;
}

static esp_err_t save_post(httpd_req_t *req)
{
    if (!authorized(req)) {
        return ESP_OK;
    }
    if (s_try.state == TRY_RUNNING || s_try.state == TRY_OK) {
        redirect(req, "/result");
        return ESP_OK;
    }
    if (req->content_len == 0 || req->content_len > MAX_FORM) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad form");
        return ESP_FAIL;
    }
    char *body = calloc(1, req->content_len + 1);
    if (!body) {
        return ESP_FAIL;
    }
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (n <= 0) {
            free(body);
            return ESP_FAIL;
        }
        got += (size_t)n;
    }

    clock_config_t cur, c;
    settings_load(&cur);
    c = cur;
    char ssid[33], pass[65], tzsel[64], tz[64], admin[65], admin2[65];
    form_get(body, "ssid", ssid, sizeof(ssid));
    form_get(body, "pass", pass, sizeof(pass));
    form_get(body, "tzsel", tzsel, sizeof(tzsel));
    form_get(body, "tz", tz, sizeof(tz));
    form_get(body, "lat", c.lat, sizeof(c.lat));
    form_get(body, "lon", c.lon, sizeof(c.lon));
    form_get(body, "admin", admin, sizeof(admin));
    form_get(body, "admin2", admin2, sizeof(admin2));
    memset(body, 0, req->content_len);
    free(body);

    strlcpy(c.ssid, ssid, sizeof(c.ssid));
    if (pass[0]) {
        strlcpy(c.pass, pass, sizeof(c.pass));
    } else if (strcmp(ssid, cur.ssid) != 0) {
        c.pass[0] = '\0';  // a different network with no password: an open one
    }
    strlcpy(c.tz, strcmp(tzsel, "custom") == 0 ? tz : tzsel, sizeof(c.tz));

    const char *err = NULL;
    if (!c.ssid[0]) {
        err = "Enter the Wi-Fi network's name.";
    } else if (c.pass[0] && strlen(c.pass) < 8) {
        err = "Wi-Fi passwords are at least 8 characters.";
    } else if (!c.tz[0]) {
        err = "Choose a time zone, or enter a POSIX TZ string.";
    } else if ((c.lat[0] || c.lon[0]) && !(parse_coord(c.lat, 90) && parse_coord(c.lon, 180))) {
        err = "Enter both latitude (-90 to 90) and longitude (-180 to 180) as decimal degrees, or leave both empty.";
    } else if (strcmp(admin, admin2) != 0) {
        err = "The two admin passwords don't match.";
    } else if (admin[0] && strlen(admin) < 4) {
        err = "Use at least 4 characters for the admin password.";
    }
    memset(pass, 0, sizeof(pass));
    memset(admin2, 0, sizeof(admin2));
    if (err) {
        memset(admin, 0, sizeof(admin));
        settings_page(req, &c, err);
        return ESP_OK;
    }

    if (net_in_setup()) {
        // Check the network before saving anything; the phone may lose the setup network
        // for a moment while the clock tries (it moves to the router's channel).
        s_try.cfg = c;
        strlcpy(s_try.admin, admin, sizeof(s_try.admin));
        memset(admin, 0, sizeof(admin));
        s_try.why[0] = '\0';
        s_try.state = TRY_RUNNING;
        xTaskCreate(try_task, "wifi_try", 4096, NULL, 4, NULL);
        redirect(req, "/result");
        return ESP_OK;
    }

    settings_save(&c);
    if (admin[0]) {
        settings_set_admin(admin);
    }
    memset(admin, 0, sizeof(admin));
    ESP_LOGI(TAG, "Settings saved; restarting");
    message_page(req, NULL, true,
                 "Saved. The clock is restarting and will be back in a few seconds. "
                 "<a href=\"/\">Back to settings</a>");
    restart_later(1500);
    return ESP_OK;
}

static esp_err_t result_get(httpd_req_t *req)
{
    char html[320];
    switch (s_try.state) {
    case TRY_RUNNING:
        message_page(req, "2", false, "Connecting to your Wi-Fi… This page updates by itself.");
        break;
    case TRY_OK:
        snprintf(html, sizeof(html),
                 "Connected and saved. The clock restarts in a moment. Once your phone is back on your own Wi-Fi, "
                 "settings are at <a href=\"http://%s.local/\">http://%s.local/</a> or http://%s/.",
                 CONFIG_CLOCK_HOSTNAME, CONFIG_CLOCK_HOSTNAME, net_ip());
        message_page(req, NULL, true, html);
        break;
    case TRY_FAILED: {
        char msg[160];  // ssid (32) + why (80) + text
        snprintf(msg, sizeof(msg), "Couldn't join \"%s\": %s", s_try.cfg.ssid, s_try.why);
        s_try.state = TRY_IDLE;
        settings_page(req, &s_try.cfg, msg);
        break;
    }
    default:
        redirect(req, "/");
        break;
    }
    return ESP_OK;
}

static esp_err_t reset_post(httpd_req_t *req)
{
    if (!authorized(req)) {
        return ESP_OK;
    }
    message_page(req, NULL, true, "Erased. The clock restarts in setup mode.");
    vTaskDelay(pdMS_TO_TICKS(300));
    settings_factory_reset();
    restart_later(500);
    return ESP_OK;
}

static esp_err_t status_get(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    // Memory in KB. "internal" is the fast on-chip RAM; when it runs low, allocations
    // (LVGL's scratch buffers included) spill into the much slower PSRAM.
    const uint32_t in = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    char body[400];
    snprintf(body, sizeof(body),
             "{\"project\":\"%s\",\"version\":\"%s\",\"idf\":\"%s\",\"partition\":\"%s\",\"uptime_s\":%lld,"
             "\"setup\":%s,\"internal_kb\":{\"free\":%u,\"min_free\":%u,\"largest\":%u},"
             "\"psram_kb\":{\"free\":%u,\"min_free\":%u}}\n",
             app->project_name, app->version, app->idf_ver, running->label, esp_timer_get_time() / 1000000,
             net_in_setup() ? "true" : "false", (unsigned)(heap_caps_get_free_size(in) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(in) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(in) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM) / 1024));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

// Unknown URLs: in setup mode, send phones' connectivity checks to the setup page.
static esp_err_t not_found(httpd_req_t *req, httpd_err_code_t code)
{
    if (net_in_setup()) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
        httpd_resp_sendstr(req, "");
        return ESP_OK;
    }
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    return ESP_FAIL;
}

void web_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.recv_wait_timeout = 10;
    cfg.max_uri_handlers = 8;
    cfg.max_open_sockets = 5;  // leave sockets for DNS, mDNS and the radar's HTTPS client
    cfg.lru_purge_enable = true;  // phones open many connections while probing the portal
    cfg.stack_size = 6144;
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));

    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = root_get},
        {.uri = "/save", .method = HTTP_POST, .handler = save_post},
        {.uri = "/result", .method = HTTP_GET, .handler = result_get},
        {.uri = "/reset", .method = HTTP_POST, .handler = reset_post},
        {.uri = "/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/ota", .method = HTTP_POST, .handler = ota_post_handler},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(server, &uris[i]);
    }
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, not_found);
}
