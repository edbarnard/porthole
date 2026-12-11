// The clock's web server.
//
//   GET  /         settings page (faces, Wi-Fi, time zone, radar location, admin password)
//   POST /save     save the settings; in setup mode, test the Wi-Fi first
//   POST /faces    which faces to show, their order and the start face (applied at once)
//   GET  /result   progress of that test (setup mode)
//   POST /reset    factory reset
//   GET  /status   JSON: project, version, partition, uptime, memory, setup mode
//   POST /ota      firmware upload (ota.c), header "X-OTA-Token: <admin password>" if one is set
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

// Read a form body (at most MAX_FORM bytes) into a new string; NULL on error.
static char *read_body(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > MAX_FORM) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad form");
        return NULL;
    }
    char *body = calloc(1, req->content_len + 1);
    if (!body) {
        return NULL;
    }
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (n <= 0) {
            free(body);
            return NULL;
        }
        got += (size_t)n;
    }
    return body;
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
    httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"porthole\"");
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
    putf(req, "<title>%s - Porthole</title>", net_hostname());
    put(req, "<style>"
             "body{font-family:-apple-system,system-ui,sans-serif;max-width:30em;margin:1.5em auto;padding:0 1em;"
             "background:#111;color:#ddd;line-height:1.4}h1{font-size:1.4em}a{color:#8cf}"
             "fieldset{border:1px solid #333;border-radius:8px;margin:1em 0;padding:.4em 1em 1em}legend{color:#8cf}"
             "label{display:block;margin:.7em 0 .2em}"
             "input,select{width:100%;box-sizing:border-box;padding:.55em;font-size:1em;background:#222;color:#eee;"
             "border:1px solid #444;border-radius:6px;margin:.15em 0}"
             "button{margin:.6em 0;padding:.7em 1.4em;font-size:1em;border:0;border-radius:6px;background:#2a7;color:#fff}"
             ".danger{background:#933}.secondary{background:#345;margin:0 .5em}.note{color:#999;font-size:.85em;margin:.3em 0}"
             ".msg{background:#2a2410;border-left:4px solid #db3;padding:.6em .8em;margin:1em 0}"
             ".ok{background:#10261a;border-left-color:#3b7}"
             ".face{display:flex;align-items:center;gap:.4em;border-bottom:1px solid #2a2a2a}"
             ".face label{flex:1;margin:.5em 0}.face input{width:auto;margin-right:.5em}"
             ".face button{margin:.25em 0;padding:.3em .8em;background:#333}</style></head><body><h1>Porthole settings</h1>");
}

static void page_end(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    putf(req, "<p class=\"note\">%s %s</p></body></html>", app->project_name, app->version);
    put(req, NULL);
}

static void faces_form(httpd_req_t *req)
{
    int order[16];
    int n = settings_face_order(order, 16);
    int count = clock_ui_face_count();
    if (n == 0) {  // nothing saved: all faces, built-in order
        for (n = 0; n < count && n < 16; n++) {
            order[n] = n;
        }
    }
    put(req, "<form method=\"post\" action=\"/faces\"><fieldset><legend>Faces</legend>"
             "<p class=\"note\">Swiping goes through the ticked faces in this order.</p><div>");
    // The shown faces in their order, then the hidden ones.
    for (int k = 0; k < count; k++) {
        bool shown = k < n;
        int i = k;
        if (shown) {
            i = order[k];
        } else {
            // the (k - n)th face that isn't in the order
            int skip = k - n;
            for (i = 0; i < count; i++) {
                bool in = false;
                for (int j = 0; j < n; j++) {
                    in |= order[j] == i;
                }
                if (!in && skip-- == 0) {
                    break;
                }
            }
        }
        putf(req, "<div class=\"face\"><label><input type=\"checkbox\" name=\"f\" value=\"%s\"%s>",
             clock_ui_face_name(i), shown ? " checked" : "");
        put_esc(req, clock_ui_face_title(i));
        put(req, "</label><button type=\"button\" onclick=\"mv(this,-1)\" aria-label=\"Move up\">&uarr;</button>"
                 "<button type=\"button\" onclick=\"mv(this,1)\" aria-label=\"Move down\">&darr;</button></div>");
    }
    int start = settings_get_start_face();
    putf(req, "</div><label>After a restart, show</label><select name=\"start\">"
              "<option value=\"\"%s>The face that was showing</option>", start < 0 ? " selected" : "");
    for (int i = 0; i < count; i++) {
        putf(req, "<option value=\"%s\"%s>", clock_ui_face_name(i), i == start ? " selected" : "");
        put_esc(req, clock_ui_face_title(i));
        put(req, "</option>");
    }
    put(req, "</select><button>Save faces</button></fieldset></form>"
             "<script>function mv(b,d){var r=b.parentNode,p=r.parentNode,"
             "o=d<0?r.previousElementSibling:r.nextElementSibling;"
             "if(o)p.insertBefore(d<0?r:o,d<0?o:r)}</script>");
}

static void ago(char *out, size_t len, time_t t)
{
    long s = (long)(time(NULL) - t);
    if (s < 90) {
        snprintf(out, len, "just now");
    } else if (s < 90 * 60) {
        snprintf(out, len, "%ld min ago", s / 60);
    } else {
        snprintf(out, len, "%ld h ago", s / 3600);
    }
}

static void updates_form(httpd_req_t *req)
{
    const char *running = esp_app_get_description()->version;
    update_info_t u;
    update_get(&u);
    put(req, "<form method=\"post\" action=\"/updates\"><fieldset><legend>Updates</legend>");
    putf(req, "<p class=\"note\">Running %s.</p>", running);
    if (u.state == UPDATE_OFF) {
        put(req, "<p class=\"note\">This firmware was built without an update source, so it only updates "
                 "when one is pushed to it (tools/ota.sh).</p></fieldset></form>");
        return;
    }
    put(req, "<label>Follow branch</label><select name=\"branch\">");
    for (int i = 0; update_branch_name(i); i++) {
        const char *b = update_branch_name(i);
        putf(req, "<option value=\"%s\"%s>%s%s</option>", b, strcmp(b, u.branch) ? "" : " selected", b,
             i == 0 ? " (stable)" : "");
    }
    putf(req, "</select><label class=\"face\"><input type=\"checkbox\" name=\"auto\" value=\"1\"%s>"
              "Install updates automatically at night (3&ndash;4 am)</label>",
         u.automatic ? " checked" : "");
    if (!strchr(running, '+')) {
        put(req, "<p class=\"note\">This firmware was built locally, so it is not replaced automatically. "
                 "Install the branch's build below to start following it.</p>");
    }

    char when[24] = "";
    if (u.checked) {
        ago(when, sizeof(when), u.checked);
    }
    bool newer = u.latest[0] && strcmp(u.latest, running) != 0;
    put(req, "<p class=\"note\">");
    switch (u.state) {
    case UPDATE_CHECKING: put(req, "Checking&hellip;"); break;
    case UPDATE_INSTALLING: putf(req, "Installing %s: %d%%", u.latest, u.progress); break;
    case UPDATE_CURRENT: putf(req, "Up to date (checked %s).", when); break;
    case UPDATE_AVAILABLE: putf(req, "%s is available (checked %s).", u.latest, when); break;
    case UPDATE_FAILED:
        put(req, "Last attempt failed: ");
        put_esc(req, u.error);
        put(req, ".");
        if (newer) {
            putf(req, " %s is available.", u.latest);
        }
        break;
    default: put(req, "Not checked yet."); break;
    }
    put(req, "</p><button name=\"do\" value=\"save\">Save</button>"
             "<button name=\"do\" value=\"check\" class=\"secondary\">Check now</button>");
    if (newer && u.state != UPDATE_INSTALLING) {
        putf(req, "<button name=\"do\" value=\"install\">Install %s now</button>", u.latest);
    }
    put(req, "</fieldset></form>");
}

static void settings_page(httpd_req_t *req, const clock_config_t *c, const char *msg, bool ok)
{
    page_start(req, NULL);
    if (msg) {
        put(req, ok ? "<div class=\"msg ok\">" : "<div class=\"msg\">");
        put_esc(req, msg);
        put(req, "</div>");
    }
    if (net_in_setup()) {
        put(req, "<p>Choose the Wi-Fi network the clock should use. It checks the password before saving.</p>");
    } else {
        faces_form(req);
        updates_form(req);
    }
    char def[33];
    net_name_for("", def, sizeof(def));
    put(req, "<form method=\"post\" action=\"/save\"><fieldset><legend>Clock name</legend>"
             "<input name=\"name\" maxlength=\"32\" autocapitalize=\"none\" pattern=\"[a-zA-Z0-9-]*\" placeholder=\"");
    put_esc(req, def);
    put(req, "\" value=\"");
    put_esc(req, c->name);
    putf(req, "\"><p class=\"note\">The clock answers at <b>&lt;name&gt;.local</b>, e.g. kitchen.local. Letters, "
              "digits and hyphens. Empty: %s.</p></fieldset>", def);
    put(req, "<fieldset><legend>Wi-Fi</legend><label>Network</label>");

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

    put(req, "<fieldset><legend>Location</legend><label>Latitude</label>"
             "<input name=\"lat\" inputmode=\"decimal\" maxlength=\"15\" value=\"");
    put_esc(req, c->lat);
    put(req, "\"><label>Longitude (east is positive)</label><input name=\"lon\" inputmode=\"decimal\" maxlength=\"15\" "
             "value=\"");
    put_esc(req, c->lon);
    put(req, "\"><p class=\"note\">Decimal degrees, e.g. 51.4775 and -0.4614. For the flight radar (sent to "
             "adsb.fi), the weather (sent to Open-Meteo) and the Moon face. Leave both empty to turn the radar "
             "and weather off.</p>");
    bool f = c->units[0] == 'F';
    putf(req, "<label>Temperatures in</label><select name=\"units\">"
              "<option value=\"C\"%s>Celsius</option><option value=\"F\"%s>Fahrenheit</option></select>"
              "</fieldset>",
         f ? "" : " selected", f ? " selected" : "");

    bool has_admin = settings_has_admin();
    putf(req, "<fieldset><legend>Admin password</legend>"
              "<input name=\"admin\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\" "
              "placeholder=\"%s\"><label>Again</label>"
              "<input name=\"admin2\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\">",
         has_admin ? "(unchanged)" : "New password");
    if (has_admin) {
        put(req, "<label class=\"face\"><input type=\"checkbox\" name=\"noadmin\" value=\"1\">"
                 "Remove the password</label>");
    }
    putf(req, "<p class=\"note\">%s Optional. Protects this page and firmware uploads. If you forget it, hold the clock's "
              "screen for 8 seconds to open setup.</p></fieldset>",
         has_admin ? "" : "Not set: anyone on your network can change settings and update the firmware.");

    put(req, net_in_setup() ? "<button>Connect and save</button></form>" : "<button>Save and restart</button></form>");
    if (!net_in_setup()) {
        put(req, "<form method=\"post\" action=\"/reset\" onsubmit=\"return confirm("
                 "'Erase all settings, including Wi-Fi? The clock restarts in setup mode.')\">"
                 "<button class=\"danger\">Factory reset</button></form>"
                 "<form method=\"post\" action=\"/forget\" onsubmit=\"return confirm("
                 "'Forget the Wi-Fi network? Everything else is kept. The clock restarts in setup mode, ready for "
                 "its owner to pick their own network.')\">"
                 "<button class=\"secondary\">Forget Wi-Fi</button></form>"
                 "<p class=\"note\">Forget Wi-Fi prepares the clock for another home: it keeps all other settings "
                 "and starts with the setup screen, as a new clock does.</p>");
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
    char q[24] = "";
    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (strcmp(q, "upd=check") == 0) {
        update_info_t u;
        update_get(&u);
        if (u.state == UPDATE_CHECKING || u.state == UPDATE_UNKNOWN) {  // reload until it's done
            message_page(req, "2;url=/?upd=check", true, "Checking for updates&hellip;");
            return ESP_OK;
        }
    }
    const char *msg = strcmp(q, "saved=faces") == 0     ? "Faces saved."
                      : strcmp(q, "saved=updates") == 0 ? "Update settings saved."
                                                        : NULL;
    settings_page(req, &c, msg, true);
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
        char text[96], name[33];
        net_name_for(s_try.cfg.name, name, sizeof(name));
        snprintf(text, sizeof(text), "http://%s.local\n%s\n\nRestarting shortly", name, net_ip());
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
    char *body = read_body(req);
    if (!body) {
        return ESP_FAIL;
    }

    clock_config_t cur, c;
    settings_load(&cur);
    c = cur;
    char ssid[33], pass[65], tzsel[64], tz[64], admin[65], admin2[65], noadmin[4];
    form_get(body, "ssid", ssid, sizeof(ssid));
    form_get(body, "pass", pass, sizeof(pass));
    form_get(body, "tzsel", tzsel, sizeof(tzsel));
    form_get(body, "tz", tz, sizeof(tz));
    form_get(body, "lat", c.lat, sizeof(c.lat));
    form_get(body, "lon", c.lon, sizeof(c.lon));
    form_get(body, "name", c.name, sizeof(c.name));
    for (char *p = c.name; *p; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    char units[4];
    form_get(body, "units", units, sizeof(units));
    if (units[0] == 'C' || units[0] == 'F') {
        c.units[0] = units[0];
        c.units[1] = '\0';
    }
    form_get(body, "admin", admin, sizeof(admin));
    form_get(body, "admin2", admin2, sizeof(admin2));
    form_get(body, "noadmin", noadmin, sizeof(noadmin));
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
    } else if (c.name[0] && !net_name_valid(c.name)) {
        err = "Use only letters, digits and hyphens for the clock name (up to 32, not starting or ending with a hyphen).";
    } else if (noadmin[0] && admin[0]) {
        err = "Either enter a new admin password or tick \"Remove the password\", not both.";
    } else if (strcmp(admin, admin2) != 0) {
        err = "The two admin passwords don't match.";
    } else if (admin[0] && strlen(admin) < 4) {
        err = "Use at least 4 characters for the admin password.";
    }
    memset(pass, 0, sizeof(pass));
    memset(admin2, 0, sizeof(admin2));
    if (err) {
        memset(admin, 0, sizeof(admin));
        settings_page(req, &c, err, false);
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
    } else if (noadmin[0]) {
        settings_clear_admin();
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
    char html[320], name[33];
    net_name_for(s_try.cfg.name, name, sizeof(name));
    switch (s_try.state) {
    case TRY_RUNNING:
        message_page(req, "2", false, "Connecting to your Wi-Fi… This page updates by itself.");
        break;
    case TRY_OK:
        snprintf(html, sizeof(html),
                 "Connected and saved. The clock restarts in a moment. Once your phone is back on your own Wi-Fi, "
                 "settings are at <a href=\"http://%s.local/\">http://%s.local/</a> or http://%s/.",
                 name, name, net_ip());
        message_page(req, NULL, true, html);
        break;
    case TRY_FAILED: {
        char msg[160];  // ssid (32) + why (80) + text
        snprintf(msg, sizeof(msg), "Couldn't join \"%s\": %s", s_try.cfg.ssid, s_try.why);
        s_try.state = TRY_IDLE;
        settings_page(req, &s_try.cfg, msg, false);
        break;
    }
    default:
        redirect(req, "/");
        break;
    }
    return ESP_OK;
}

// Every value of key `f`, in the order the form sent them (the order on the page).
static int form_faces(const char *body, int *faces, int max)
{
    int n = 0;
    for (const char *p = body; p && *p && n < max;) {
        const char *end = strchr(p, '&');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len > 2 && len < 40 && p[0] == 'f' && p[1] == '=') {
            char raw[40], name[40];
            memcpy(raw, p + 2, len - 2);
            raw[len - 2] = '\0';
            url_decode(raw, name, sizeof(name));
            int i = clock_ui_face_find(name);
            if (i >= 0) {
                faces[n++] = i;
            }
        }
        p = end ? end + 1 : NULL;
    }
    return n;
}

static esp_err_t faces_post(httpd_req_t *req)
{
    if (!authorized(req)) {
        return ESP_OK;
    }
    char *body = read_body(req);
    if (!body) {
        return ESP_FAIL;
    }
    int order[16];
    int n = form_faces(body, order, 16);
    char start[24];
    form_get(body, "start", start, sizeof(start));
    free(body);
    if (n == 0) {
        clock_config_t c;
        settings_load(&c);
        settings_page(req, &c, "Tick at least one face.", false);
        return ESP_OK;
    }
    // All faces in the built-in order is saved as "all", so faces added later show up too.
    bool builtin = n == clock_ui_face_count();
    for (int i = 0; builtin && i < n; i++) {
        builtin = order[i] == i;
    }
    settings_set_face_order(order, builtin ? 0 : n);
    settings_set_start_face(clock_ui_face_find(start));
    lvgl_port_lock(0);
    clock_ui_set_order(order, n);
    lvgl_port_unlock();
    ESP_LOGI(TAG, "Faces saved (%d shown)", n);
    redirect(req, "/?saved=faces");
    return ESP_OK;
}

static esp_err_t updates_post(httpd_req_t *req)
{
    if (!authorized(req)) {
        return ESP_OK;
    }
    char *body = read_body(req);
    if (!body) {
        return ESP_FAIL;
    }
    char branch[24], automatic[4], action[12];
    form_get(body, "branch", branch, sizeof(branch));
    form_get(body, "auto", automatic, sizeof(automatic));
    form_get(body, "do", action, sizeof(action));
    free(body);
    if (update_branch_valid(branch)) {
        update_configure(branch, automatic[0] != '\0');
    }
    if (strcmp(action, "install") == 0) {
        update_request(true);
        message_page(req, "90;url=/", true,
                     "Installing. The clock shows the progress and restarts when it's done, usually within "
                     "a minute. <a href=\"/\">Back to settings</a>");
    } else if (strcmp(action, "check") == 0) {
        update_request(false);
        vTaskDelay(pdMS_TO_TICKS(300));  // let the check start, so the next page sees it
        redirect(req, "/?upd=check");
    } else {
        redirect(req, "/?saved=updates");
    }
    return ESP_OK;
}

// Forget Wi-Fi and factory reset: the POST only schedules the action and sends the browser
// to /done, which just shows a message. So reloading that page (or a tab reopened later)
// never repeats the action. The action waits a moment: forgetting drops the connection at
// once, and the browser still has to fetch /done.
typedef enum { ACTION_FORGET, ACTION_RESET } action_t;

static void action_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1500));
    if ((action_t)(uintptr_t)arg == ACTION_FORGET) {
        net_forget_wifi();
        ESP_LOGI(TAG, "Wi-Fi forgotten; restarting into setup");
    } else {
        settings_factory_reset();
        ESP_LOGI(TAG, "Factory reset; restarting into setup");
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

static esp_err_t action_post(httpd_req_t *req, action_t action, const char *done)
{
    if (!authorized(req)) {
        return ESP_OK;
    }
    xTaskCreate(action_task, "action", 4096, (void *)(uintptr_t)action, 5, NULL);
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", done);
    return httpd_resp_sendstr(req, "");
}

static esp_err_t forget_post(httpd_req_t *req) { return action_post(req, ACTION_FORGET, "/done?forget"); }
static esp_err_t reset_post(httpd_req_t *req) { return action_post(req, ACTION_RESET, "/done?reset"); }

// A plain page load of /forget or /reset (an old tab, a reload): no action, back to settings.
static esp_err_t action_get(httpd_req_t *req)
{
    redirect(req, "/");
    return ESP_OK;
}

static esp_err_t done_get(httpd_req_t *req)
{
    char q[16] = "";
    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (strcmp(q, "reset") == 0) {
        message_page(req, NULL, true, "Erased. The clock restarts in setup mode.");
    } else {
        message_page(req, NULL, true,
                     "Wi-Fi forgotten. The clock restarts with the setup screen; whoever joins its "
                     "Porthole-Setup network can then pick theirs. All other settings are kept.");
    }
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
             "\"setup\":%s,\"admin\":%s,\"internal_kb\":{\"free\":%u,\"min_free\":%u,\"largest\":%u},"
             "\"psram_kb\":{\"free\":%u,\"min_free\":%u}}\n",
             app->project_name, app->version, app->idf_ver, running->label, esp_timer_get_time() / 1000000,
             net_in_setup() ? "true" : "false", settings_has_admin() ? "true" : "false", (unsigned)(heap_caps_get_free_size(in) / 1024),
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
    if (net_in_setup() && (strcmp(req->uri, "/hotspot-detect.html") == 0 ||
                           strncmp(req->uri, "/library/test/success.html", 26) == 0)) {
        // Apple's connectivity check: anything but its "Success" page means a sign-in page.
        // Answered with a small page that leads to setup rather than a redirect, to see whether
        // iPhones that joined from the QR code then open it by themselves.
        httpd_resp_set_type(req, "text/html");
        httpd_resp_sendstr(req, "<!DOCTYPE html><html><head><title>Porthole setup</title>"
                                "<meta http-equiv=\"refresh\" content=\"0;url=http://192.168.4.1/\"></head>"
                                "<body><a href=\"http://192.168.4.1/\">Porthole setup</a></body></html>");
        return ESP_OK;
    }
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
    cfg.max_uri_handlers = 16;
    cfg.max_open_sockets = 5;  // leave sockets for DNS, mDNS and the radar's HTTPS client
    cfg.lru_purge_enable = true;  // phones open many connections while probing the portal
    cfg.stack_size = 6144;
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));

    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = root_get},
        {.uri = "/save", .method = HTTP_POST, .handler = save_post},
        {.uri = "/faces", .method = HTTP_POST, .handler = faces_post},
        {.uri = "/updates", .method = HTTP_POST, .handler = updates_post},
        {.uri = "/result", .method = HTTP_GET, .handler = result_get},
        {.uri = "/reset", .method = HTTP_POST, .handler = reset_post},
        {.uri = "/forget", .method = HTTP_POST, .handler = forget_post},
        {.uri = "/reset", .method = HTTP_GET, .handler = action_get},
        {.uri = "/forget", .method = HTTP_GET, .handler = action_get},
        {.uri = "/done", .method = HTTP_GET, .handler = done_get},
        {.uri = "/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/ota", .method = HTTP_POST, .handler = ota_post_handler},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(server, &uris[i]);
    }
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, not_found);
}
