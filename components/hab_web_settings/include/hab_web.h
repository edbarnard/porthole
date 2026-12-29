// Habitaculum: the device's web server and settings page.
//
//   GET  /         settings page: the app's blocks, Updates, then one form with the device
//                  name, Wi-Fi, time zone, the app's sections and the admin password
//   POST /save     save that form; in setup mode, test the Wi-Fi first
//   GET  /result   progress of that test (setup mode)
//   POST /updates  update branch and automatic installs; check or install now
//   POST /forget   forget the Wi-Fi network (restarts into setup)
//   POST /reset    factory reset
//   GET  /status   JSON: project, version, partition, uptime, memory, setup mode
//   POST /ota      firmware upload, header "X-OTA-Token: <admin password>" if one is set
//
// The page needs the admin password (HTTP Basic auth, any user name), except in setup mode,
// which only someone at the device can start, and before a password is set. Plain HTTP:
// the password crosses the LAN unencrypted, like most home gadgets.
//
// In setup mode unknown URLs lead to the settings page, so phones open it (captive portal).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "esp_event.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *device;      // what to call the device in texts, lower case, e.g. "clock"
    const char *setup_hint;  // how to open setup at the device, e.g. "hold the clock's screen for 8 seconds"
} hab_web_config_t;

// Fields inside the main settings form. `posted` is the submitted form when the page is shown
// again with an error (show what was typed), else NULL (show the saved values).
typedef struct {
    void (*render)(httpd_req_t *req, const char *posted);
    const char *(*validate)(const char *posted);  // NULL if fine, else an error message for the page
    void (*save)(const char *posted);             // after validation (and, in setup mode, joining Wi-Fi)
} hab_web_section_t;

// A block with its own form, shown before the Updates block and not in setup mode.
typedef void (*hab_web_block_fn)(httpd_req_t *req);

// --- Events (default event loop)
ESP_EVENT_DECLARE_BASE(HAB_WEB_EVENT);
typedef enum {
    HAB_WEB_EVENT_SETUP_SAVED,  // hab_web_setup_saved_t: setup joined the network and saved; restarting soon
} hab_web_event_t;

typedef struct {
    char hostname[33];  // the name the device will have after the restart
    char ip[16];        // its address on that network
} hab_web_setup_saved_t;

// Call after hab_wifi_start(). Sections and blocks may be added before or after.
void hab_web_start(const hab_web_config_t *cfg);
void hab_web_add_section(const hab_web_section_t *section);  // up to 4; `section` must stay valid
void hab_web_add_block(hab_web_block_fn block);              // up to 4
esp_err_t hab_web_register(const httpd_uri_t *uri);         // the app's own handlers

// --- Helpers for the app's handlers, sections and blocks
void hab_web_put(httpd_req_t *req, const char *s);
void hab_web_putf(httpd_req_t *req, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void hab_web_put_esc(httpd_req_t *req, const char *s);  // HTML-escaped, for text and attribute values
void hab_web_url_decode(const char *in, char *out, size_t len);
void hab_web_form_get(const char *body, const char *key, char *out, size_t len);  // "" if absent
char *hab_web_read_body(httpd_req_t *req);  // form body (free() it); NULL: already answered
bool hab_web_authorized(httpd_req_t *req);  // false: already answered with 401
void hab_web_redirect(httpd_req_t *req, const char *to);  // 303
// The settings page with a message above it (an error if !ok).
void hab_web_settings_page(httpd_req_t *req, const char *msg, bool ok);
// A page with just a message. `refresh`: a meta refresh value (e.g. "2;url=/"), or NULL.
void hab_web_message_page(httpd_req_t *req, const char *refresh, bool ok, const char *html);

#ifdef __cplusplus
}
#endif
