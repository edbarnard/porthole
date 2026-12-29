// Habitaculum: the device's web server and settings page. See hab_web.h.
#include "hab_web.h"
#include "hab_settings.h"
#include "hab_updates.h"
#include "hab_wifi.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"

static const char *TAG = "hab_web";

ESP_EVENT_DEFINE_BASE(HAB_WEB_EVENT);

#define MAX_FORM 2048
#define TRY_TIMEOUT_MS 20000
#define RESTART_AFTER_OK_MS 20000  // time for the phone to fetch the "connected" page
#define MAX_SECTIONS 4
#define MAX_BLOCKS 4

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

static httpd_handle_t s_server;
static char s_device[24] = "device";  // "clock"
static char s_Device[24] = "Device";  // "Clock"
static char s_setup_hint[96] = "open setup on the device";
static const hab_web_section_t *s_sections[MAX_SECTIONS];
static int s_section_count;
static hab_web_block_fn s_blocks[MAX_BLOCKS];
static int s_block_count;

// The library's own fields of the main form.
typedef struct {
    char name[HAB_NAME_LEN];
    char ssid[HAB_SSID_LEN];
    char pass[HAB_PASS_LEN];
    char tz[HAB_TZ_LEN];
} form_t;

typedef enum { TRY_IDLE, TRY_RUNNING, TRY_OK, TRY_FAILED } try_state_t;
static struct {
    volatile try_state_t state;
    form_t form;
    char *posted;  // the whole form, for the app's sections (passwords included: wiped when done)
    size_t posted_len;
    char admin[65];
    char why[80];
} s_try;

// --- Helpers

void hab_web_put(httpd_req_t *req, const char *s)
{
    httpd_resp_sendstr_chunk(req, s);
}

void hab_web_putf(httpd_req_t *req, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    hab_web_put(req, buf);
}

#define put hab_web_put
#define putf hab_web_putf
#define put_esc hab_web_put_esc

void hab_web_put_esc(httpd_req_t *req, const char *s)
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

void hab_web_url_decode(const char *in, char *out, size_t len)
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

void hab_web_form_get(const char *body, const char *key, char *out, size_t len)
{
    char raw[200];  // a 63-character password, fully %-encoded, fits
    out[0] = '\0';
    if (body && httpd_query_key_value(body, key, raw, sizeof(raw)) == ESP_OK) {
        hab_web_url_decode(raw, out, len);
    }
}

char *hab_web_read_body(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > MAX_FORM) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad form");
        return NULL;
    }
    char *body = calloc(1, req->content_len + 1);
    if (!body) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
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

static void wipe_free(char *p, size_t len)
{
    if (p) {
        memset(p, 0, len);
        free(p);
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

bool hab_web_authorized(httpd_req_t *req)
{
    if (hab_wifi_in_setup() || !hab_settings_has_admin()) {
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
            bool ok = colon && hab_settings_check_admin(colon + 1);
            memset(dec, 0, sizeof(dec));
            if (ok) {
                return true;
            }
        }
    }
    char realm[64];  // the product in lower case ("porthole"), so browsers keep saved logins
    int n = snprintf(realm, sizeof(realm), "Basic realm=\"");
    for (const char *p = hab_wifi_product(); *p && n < (int)sizeof(realm) - 3; p++) {
        realm[n++] = (char)tolower((unsigned char)*p);
    }
    realm[n++] = '"';
    realm[n] = '\0';
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate", realm);
    httpd_resp_sendstr(req, "Admin password required.\n");
    return false;
}

void hab_web_redirect(httpd_req_t *req, const char *to)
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
    put(req, "<title>");
    put_esc(req, hab_wifi_hostname());
    put(req, " - ");
    put_esc(req, hab_wifi_product());
    put(req, "</title><style>"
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
             ".face button{margin:.25em 0;padding:.3em .8em;background:#333}</style></head><body><h1>");
    put_esc(req, hab_wifi_product());
    put(req, " settings</h1>");
}

static void page_end(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    putf(req, "<p class=\"note\">%s %s</p></body></html>", app->project_name, app->version);
    put(req, NULL);
}

void hab_web_message_page(httpd_req_t *req, const char *refresh, bool ok, const char *html)
{
    page_start(req, refresh);
    putf(req, "<div class=\"msg%s\">", ok ? " ok" : "");
    put(req, html);
    put(req, "</div>");
    page_end(req);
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

static void updates_block(httpd_req_t *req)
{
    const char *running = esp_app_get_description()->version;
    hab_update_info_t u;
    hab_updates_get(&u);
    put(req, "<form method=\"post\" action=\"/updates\"><fieldset><legend>Updates</legend>");
    putf(req, "<p class=\"note\">Running %s.</p>", running);
    if (u.state == HAB_UPDATE_OFF) {
        put(req, "<p class=\"note\">This firmware was built without an update source, so it only updates "
                 "when one is pushed to it (tools/ota.sh).</p></fieldset></form>");
        return;
    }
    put(req, "<label>Follow branch</label><select name=\"branch\">");
    for (int i = 0; hab_updates_branch_name(i); i++) {
        const char *b = hab_updates_branch_name(i);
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
    case HAB_UPDATE_CHECKING: put(req, "Checking&hellip;"); break;
    case HAB_UPDATE_INSTALLING: putf(req, "Installing %s: %d%%", u.latest, u.progress); break;
    case HAB_UPDATE_CURRENT: putf(req, "Up to date (checked %s).", when); break;
    case HAB_UPDATE_AVAILABLE: putf(req, "%s is available (checked %s).", u.latest, when); break;
    case HAB_UPDATE_FAILED:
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
    if (newer && u.state != HAB_UPDATE_INSTALLING) {
        putf(req, "<button name=\"do\" value=\"install\">Install %s now</button>", u.latest);
    }
    put(req, "</fieldset></form>");
}

static void load_form(form_t *f)
{
    hab_settings_get_name(f->name);
    hab_settings_get_wifi(f->ssid, f->pass);
    hab_settings_get_tz(f->tz);
}

// `posted`: the submitted form when shown again with an error (for the app's sections).
static void settings_page(httpd_req_t *req, const form_t *f, const char *posted, const char *msg, bool ok)
{
    bool setup = hab_wifi_in_setup();
    page_start(req, NULL);
    if (msg) {
        put(req, ok ? "<div class=\"msg ok\">" : "<div class=\"msg\">");
        put_esc(req, msg);
        put(req, "</div>");
    }
    if (setup) {
        putf(req, "<p>Choose the Wi-Fi network the %s should use. It checks the password before saving.</p>",
             s_device);
    } else {
        for (int i = 0; i < s_block_count; i++) {
            s_blocks[i](req);
        }
        updates_block(req);
    }
    char def[33];
    hab_wifi_name_for("", def, sizeof(def));
    putf(req, "<form method=\"post\" action=\"/save\"><fieldset><legend>%s name</legend>"
              "<input name=\"name\" maxlength=\"32\" autocapitalize=\"none\" pattern=\"[a-zA-Z0-9-]*\" placeholder=\"",
         s_Device);
    put_esc(req, def);
    put(req, "\" value=\"");
    put_esc(req, f->name);
    putf(req, "\"><p class=\"note\">The %s answers at <b>&lt;name&gt;.local</b>, e.g. kitchen.local. Letters, "
              "digits and hyphens. Empty: %s.</p></fieldset>",
         s_device, def);
    put(req, "<fieldset><legend>Wi-Fi</legend><label>Network</label>");

    const hab_wifi_scan_t *scan = hab_wifi_scan_results();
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
    put_esc(req, f->ssid);
    put(req, "\"><label>Password</label><input name=\"pass\" type=\"password\" maxlength=\"63\" autocomplete=\"off\"");
    put(req, f->pass[0] ? " placeholder=\"(unchanged)\">" : ">");
    put(req, "<p class=\"note\">Leave empty to keep the saved password, or for an open network.</p></fieldset>");

    put(req, "<fieldset><legend>Time zone</legend><select name=\"tzsel\">");
    bool preset = false;
    for (int i = 0; i < ZONE_COUNT; i++) {
        bool sel = strcmp(f->tz, ZONES[i][1]) == 0;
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
    put_esc(req, preset ? "" : f->tz);
    put(req, "\"><p class=\"note\">Strings for every zone: "
             "<a href=\"https://github.com/nayarsystems/posix_tz_db/blob/master/zones.csv\">posix_tz_db</a>.</p>"
             "</fieldset>");

    for (int i = 0; i < s_section_count; i++) {
        s_sections[i]->render(req, posted);
    }

    bool has_admin = hab_settings_has_admin();
    putf(req, "<fieldset><legend>Admin password</legend>"
              "<input name=\"admin\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\" "
              "placeholder=\"%s\"><label>Again</label>"
              "<input name=\"admin2\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\">",
         has_admin ? "(unchanged)" : "New password");
    if (has_admin) {
        put(req, "<label class=\"face\"><input type=\"checkbox\" name=\"noadmin\" value=\"1\">"
                 "Remove the password</label>");
    }
    putf(req, "<p class=\"note\">%s Optional. Protects this page and firmware uploads. If you forget it, ",
         has_admin ? "" : "Not set: anyone on your network can change settings and update the firmware.");
    put_esc(req, s_setup_hint);
    put(req, " to open setup.</p></fieldset>");

    put(req, setup ? "<button>Connect and save</button></form>" : "<button>Save and restart</button></form>");
    if (!setup) {
        putf(req, "<form method=\"post\" action=\"/reset\" onsubmit=\"return confirm("
                  "'Erase all settings, including Wi-Fi? The %s restarts in setup mode.')\">"
                  "<button class=\"danger\">Factory reset</button></form>",
             s_device);
        putf(req, "<form method=\"post\" action=\"/forget\" onsubmit=\"return confirm("
                  "'Forget the Wi-Fi network? Everything else is kept. The %s restarts in setup mode, ready for "
                  "its owner to pick their own network.')\">"
                  "<button class=\"secondary\">Forget Wi-Fi</button></form>",
             s_device);
        putf(req, "<p class=\"note\">Forget Wi-Fi prepares the %s for another home: it keeps all other settings "
                  "and starts with the setup screen, as a new %s does.</p>",
             s_device, s_device);
    }
    page_end(req);
}

void hab_web_settings_page(httpd_req_t *req, const char *msg, bool ok)
{
    form_t f;
    load_form(&f);
    settings_page(req, &f, NULL, msg, ok);
    memset(&f, 0, sizeof(f));
}

// --- Handlers

static esp_err_t root_get(httpd_req_t *req)
{
    if (!hab_web_authorized(req)) {
        return ESP_OK;
    }
    if (s_try.state == TRY_RUNNING || s_try.state == TRY_OK) {
        hab_web_redirect(req, "/result");
        return ESP_OK;
    }
    char q[32] = "";
    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (strcmp(q, "upd=check") == 0) {
        hab_update_info_t u;
        hab_updates_get(&u);
        if (u.state == HAB_UPDATE_CHECKING || u.state == HAB_UPDATE_UNKNOWN) {  // reload until it's done
            hab_web_message_page(req, "2;url=/?upd=check", true, "Checking for updates&hellip;");
            return ESP_OK;
        }
    }
    // "?saved=<what>" after a block's form was saved (POST, then redirect here).
    char msg[48] = "";
    if (strcmp(q, "saved=updates") == 0) {
        strlcpy(msg, "Update settings saved.", sizeof(msg));
    } else if (strncmp(q, "saved=", 6) == 0 && q[6] && strlen(q + 6) < 24) {
        bool word = true;
        for (const char *p = q + 6; *p; p++) {
            word &= (*p >= 'a' && *p <= 'z');
        }
        if (word) {
            snprintf(msg, sizeof(msg), "%c%s saved.", (char)toupper((unsigned char)q[6]), q + 7);
        }
    }
    hab_web_settings_page(req, msg[0] ? msg : NULL, true);
    return ESP_OK;
}

static void save_sections(const char *posted)
{
    for (int i = 0; i < s_section_count; i++) {
        if (s_sections[i]->save) {
            s_sections[i]->save(posted);
        }
    }
}

static void save_form(const form_t *f)
{
    const char *keys[] = {"ssid", "pass", "tz", "name"};
    const char *vals[] = {f->ssid, f->pass, f->tz, f->name};
    hab_settings_set_strs(keys, vals, 4);
}

static void try_done(void)
{
    wipe_free(s_try.posted, s_try.posted_len);
    s_try.posted = NULL;
    memset(s_try.admin, 0, sizeof(s_try.admin));
}

static void try_task(void *arg)
{
    esp_err_t err = hab_wifi_try_station(s_try.form.ssid, s_try.form.pass, TRY_TIMEOUT_MS, s_try.why, sizeof(s_try.why));
    if (err == ESP_OK) {
        save_form(&s_try.form);
        save_sections(s_try.posted);
        if (s_try.admin[0]) {
            hab_settings_set_admin(s_try.admin);
        }
        try_done();
        s_try.state = TRY_OK;
        ESP_LOGI(TAG, "Joined \"%s\"; settings saved", s_try.form.ssid);
        hab_web_setup_saved_t ev = {0};
        hab_wifi_name_for(s_try.form.name, ev.hostname, sizeof(ev.hostname));
        strlcpy(ev.ip, hab_wifi_ip(), sizeof(ev.ip));
        esp_event_post(HAB_WEB_EVENT, HAB_WEB_EVENT_SETUP_SAVED, &ev, sizeof(ev), pdMS_TO_TICKS(100));
        restart_later(RESTART_AFTER_OK_MS);
    } else {
        ESP_LOGW(TAG, "Couldn't join \"%s\": %s", s_try.form.ssid, s_try.why);
        memset(s_try.admin, 0, sizeof(s_try.admin));
        s_try.state = TRY_FAILED;  // result_get shows the form again, then wipes the rest
    }
    vTaskDelete(NULL);
}

static esp_err_t save_post(httpd_req_t *req)
{
    if (!hab_web_authorized(req)) {
        return ESP_OK;
    }
    if (s_try.state == TRY_RUNNING || s_try.state == TRY_OK) {
        hab_web_redirect(req, "/result");
        return ESP_OK;
    }
    char *body = hab_web_read_body(req);
    if (!body) {
        return ESP_FAIL;
    }
    size_t body_len = req->content_len;

    form_t cur, f;
    load_form(&cur);
    f = cur;
    char ssid[HAB_SSID_LEN], pass[HAB_PASS_LEN], tzsel[64], tz[64], admin[65], admin2[65], noadmin[4];
    hab_web_form_get(body, "ssid", ssid, sizeof(ssid));
    hab_web_form_get(body, "pass", pass, sizeof(pass));
    hab_web_form_get(body, "tzsel", tzsel, sizeof(tzsel));
    hab_web_form_get(body, "tz", tz, sizeof(tz));
    hab_web_form_get(body, "name", f.name, sizeof(f.name));
    for (char *p = f.name; *p; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    hab_web_form_get(body, "admin", admin, sizeof(admin));
    hab_web_form_get(body, "admin2", admin2, sizeof(admin2));
    hab_web_form_get(body, "noadmin", noadmin, sizeof(noadmin));

    strlcpy(f.ssid, ssid, sizeof(f.ssid));
    if (pass[0]) {
        strlcpy(f.pass, pass, sizeof(f.pass));
    } else if (strcmp(ssid, cur.ssid) != 0) {
        f.pass[0] = '\0';  // a different network with no password: an open one
    }
    strlcpy(f.tz, strcmp(tzsel, "custom") == 0 ? tz : tzsel, sizeof(f.tz));
    memset(&cur, 0, sizeof(cur));

    const char *err = NULL;
    if (!f.ssid[0]) {
        err = "Enter the Wi-Fi network's name.";
    } else if (f.pass[0] && strlen(f.pass) < 8) {
        err = "Wi-Fi passwords are at least 8 characters.";
    } else if (!f.tz[0]) {
        err = "Choose a time zone, or enter a POSIX TZ string.";
    }
    for (int i = 0; !err && i < s_section_count; i++) {
        if (s_sections[i]->validate) {
            err = s_sections[i]->validate(body);
        }
    }
    if (!err && f.name[0] && !hab_wifi_name_valid(f.name)) {
        static char name_err[160];
        snprintf(name_err, sizeof(name_err),
                 "Use only letters, digits and hyphens for the %s name (up to 32, not starting or ending with a hyphen).",
                 s_device);
        err = name_err;
    } else if (!err && noadmin[0] && admin[0]) {
        err = "Either enter a new admin password or tick \"Remove the password\", not both.";
    } else if (!err && strcmp(admin, admin2) != 0) {
        err = "The two admin passwords don't match.";
    } else if (!err && admin[0] && strlen(admin) < 4) {
        err = "Use at least 4 characters for the admin password.";
    }
    memset(pass, 0, sizeof(pass));
    memset(admin2, 0, sizeof(admin2));
    if (err) {
        memset(admin, 0, sizeof(admin));
        settings_page(req, &f, body, err, false);
        wipe_free(body, body_len);
        memset(&f, 0, sizeof(f));
        return ESP_OK;
    }

    if (hab_wifi_in_setup()) {
        // Check the network before saving anything; the phone may lose the setup network
        // for a moment while the device tries (it moves to the router's channel).
        try_done();  // what a failed attempt nobody looked at left behind
        s_try.form = f;
        s_try.posted = body;  // try_task saves the sections from it, then wipes it
        s_try.posted_len = body_len;
        strlcpy(s_try.admin, admin, sizeof(s_try.admin));
        memset(admin, 0, sizeof(admin));
        memset(&f, 0, sizeof(f));
        s_try.why[0] = '\0';
        s_try.state = TRY_RUNNING;
        xTaskCreate(try_task, "wifi_try", 4096, NULL, 4, NULL);
        hab_web_redirect(req, "/result");
        return ESP_OK;
    }

    save_form(&f);
    save_sections(body);
    wipe_free(body, body_len);
    memset(&f, 0, sizeof(f));
    if (admin[0]) {
        hab_settings_set_admin(admin);
    } else if (noadmin[0]) {
        hab_settings_clear_admin();
    }
    memset(admin, 0, sizeof(admin));
    ESP_LOGI(TAG, "Settings saved; restarting");
    char html[160];
    snprintf(html, sizeof(html),
             "Saved. The %s is restarting and will be back in a few seconds. <a href=\"/\">Back to settings</a>",
             s_device);
    hab_web_message_page(req, NULL, true, html);
    restart_later(1500);
    return ESP_OK;
}

static esp_err_t result_get(httpd_req_t *req)
{
    char html[320], name[33];
    hab_wifi_name_for(s_try.form.name, name, sizeof(name));
    switch (s_try.state) {
    case TRY_RUNNING:
        hab_web_message_page(req, "2", false, "Connecting to your Wi-Fi… This page updates by itself.");
        break;
    case TRY_OK:
        snprintf(html, sizeof(html),
                 "Connected and saved. The %s restarts in a moment. Once your phone is back on your own Wi-Fi, "
                 "settings are at <a href=\"http://%s.local/\">http://%s.local/</a> or http://%s/.",
                 s_device, name, name, hab_wifi_ip());
        hab_web_message_page(req, NULL, true, html);
        break;
    case TRY_FAILED: {
        char msg[160];  // ssid (32) + why (80) + text
        snprintf(msg, sizeof(msg), "Couldn't join \"%s\": %s", s_try.form.ssid, s_try.why);
        settings_page(req, &s_try.form, s_try.posted, msg, false);
        try_done();
        memset(&s_try.form, 0, sizeof(s_try.form));
        s_try.state = TRY_IDLE;
        break;
    }
    default:
        hab_web_redirect(req, "/");
        break;
    }
    return ESP_OK;
}

static esp_err_t updates_post(httpd_req_t *req)
{
    if (!hab_web_authorized(req)) {
        return ESP_OK;
    }
    char *body = hab_web_read_body(req);
    if (!body) {
        return ESP_FAIL;
    }
    char branch[24], automatic[4], action[12];
    hab_web_form_get(body, "branch", branch, sizeof(branch));
    hab_web_form_get(body, "auto", automatic, sizeof(automatic));
    hab_web_form_get(body, "do", action, sizeof(action));
    free(body);
    if (hab_updates_branch_valid(branch)) {
        hab_updates_configure(branch, automatic[0] != '\0');
    }
    if (strcmp(action, "install") == 0) {
        hab_updates_request(true);
        char html[200];
        snprintf(html, sizeof(html),
                 "Installing. The %s shows the progress and restarts when it's done, usually within "
                 "a minute. <a href=\"/\">Back to settings</a>",
                 s_device);
        hab_web_message_page(req, "90;url=/", true, html);
    } else if (strcmp(action, "check") == 0) {
        hab_updates_request(false);
        vTaskDelay(pdMS_TO_TICKS(300));  // let the check start, so the next page sees it
        hab_web_redirect(req, "/?upd=check");
    } else {
        hab_web_redirect(req, "/?saved=updates");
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
        hab_wifi_forget();
        ESP_LOGI(TAG, "Wi-Fi forgotten; restarting into setup");
    } else {
        hab_settings_factory_reset();
        ESP_LOGI(TAG, "Factory reset; restarting into setup");
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

static esp_err_t action_post(httpd_req_t *req, action_t action, const char *done)
{
    if (!hab_web_authorized(req)) {
        return ESP_OK;
    }
    xTaskCreate(action_task, "action", 4096, (void *)(uintptr_t)action, 5, NULL);
    hab_web_redirect(req, done);
    return ESP_OK;
}

static esp_err_t forget_post(httpd_req_t *req) { return action_post(req, ACTION_FORGET, "/done?forget"); }
static esp_err_t reset_post(httpd_req_t *req) { return action_post(req, ACTION_RESET, "/done?reset"); }

// A plain page load of /forget or /reset (an old tab, a reload): no action, back to settings.
static esp_err_t action_get(httpd_req_t *req)
{
    hab_web_redirect(req, "/");
    return ESP_OK;
}

static esp_err_t done_get(httpd_req_t *req)
{
    char q[16] = "", html[240];
    httpd_req_get_url_query_str(req, q, sizeof(q));
    if (strcmp(q, "reset") == 0) {
        snprintf(html, sizeof(html), "Erased. The %s restarts in setup mode.", s_device);
    } else {
        snprintf(html, sizeof(html),
                 "Wi-Fi forgotten. The %s restarts with the setup screen; whoever joins its "
                 "%s-Setup network can then pick theirs. All other settings are kept.",
                 s_device, hab_wifi_product());
    }
    hab_web_message_page(req, NULL, true, html);
    return ESP_OK;
}

static esp_err_t status_get(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    // Memory in KB. "internal" is the fast on-chip RAM; when it runs low, allocations spill
    // into the much slower PSRAM.
    const uint32_t in = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    char body[400];
    snprintf(body, sizeof(body),
             "{\"project\":\"%s\",\"version\":\"%s\",\"idf\":\"%s\",\"partition\":\"%s\",\"uptime_s\":%lld,"
             "\"setup\":%s,\"admin\":%s,\"internal_kb\":{\"free\":%u,\"min_free\":%u,\"largest\":%u},"
             "\"psram_kb\":{\"free\":%u,\"min_free\":%u}}\n",
             app->project_name, app->version, app->idf_ver, running->label, esp_timer_get_time() / 1000000,
             hab_wifi_in_setup() ? "true" : "false", hab_settings_has_admin() ? "true" : "false",
             (unsigned)(heap_caps_get_free_size(in) / 1024), (unsigned)(heap_caps_get_minimum_free_size(in) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(in) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM) / 1024));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, body);
}

// Unknown URLs: in setup mode, send phones' connectivity checks to the setup page.
static esp_err_t not_found(httpd_req_t *req, httpd_err_code_t code)
{
    if (hab_wifi_in_setup() && (strcmp(req->uri, "/hotspot-detect.html") == 0 ||
                                strncmp(req->uri, "/library/test/success.html", 26) == 0)) {
        // Apple's connectivity check: anything but its "Success" page means a sign-in page.
        // Answered with a small page that leads to setup rather than a redirect: iPhones that
        // joined from the QR code then open it by themselves.
        char page[320];
        snprintf(page, sizeof(page),
                 "<!DOCTYPE html><html><head><title>%s setup</title>"
                 "<meta http-equiv=\"refresh\" content=\"0;url=" HAB_WIFI_SETUP_URL "\"></head>"
                 "<body><a href=\"" HAB_WIFI_SETUP_URL "\">%s setup</a></body></html>",
                 hab_wifi_product(), hab_wifi_product());
        httpd_resp_set_type(req, "text/html");
        httpd_resp_sendstr(req, page);  // in one piece, with a length (not chunked)
        return ESP_OK;
    }
    if (hab_wifi_in_setup()) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", HAB_WIFI_SETUP_URL);
        httpd_resp_sendstr(req, "");
        return ESP_OK;
    }
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    return ESP_FAIL;
}

void hab_web_add_section(const hab_web_section_t *section)
{
    if (s_section_count < MAX_SECTIONS) {
        s_sections[s_section_count++] = section;
    }
}

void hab_web_add_block(hab_web_block_fn block)
{
    if (s_block_count < MAX_BLOCKS) {
        s_blocks[s_block_count++] = block;
    }
}

esp_err_t hab_web_register(const httpd_uri_t *uri)
{
    return s_server ? httpd_register_uri_handler(s_server, uri) : ESP_ERR_INVALID_STATE;
}

void hab_web_start(const hab_web_config_t *cfg)
{
    if (cfg && cfg->device && cfg->device[0]) {
        strlcpy(s_device, cfg->device, sizeof(s_device));
        strlcpy(s_Device, cfg->device, sizeof(s_Device));
        s_Device[0] = (char)toupper((unsigned char)s_Device[0]);
    }
    if (cfg && cfg->setup_hint) {
        strlcpy(s_setup_hint, cfg->setup_hint, sizeof(s_setup_hint));
    }
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.recv_wait_timeout = 10;
    hc.max_uri_handlers = 20;
    hc.max_open_sockets = 5;     // leave sockets for DNS, mDNS and the app's HTTPS clients
    hc.lru_purge_enable = true;  // phones open many connections while probing the portal
    hc.stack_size = 6144;
    ESP_ERROR_CHECK(httpd_start(&s_server, &hc));

    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = root_get},
        {.uri = "/save", .method = HTTP_POST, .handler = save_post},
        {.uri = "/updates", .method = HTTP_POST, .handler = updates_post},
        {.uri = "/result", .method = HTTP_GET, .handler = result_get},
        {.uri = "/reset", .method = HTTP_POST, .handler = reset_post},
        {.uri = "/forget", .method = HTTP_POST, .handler = forget_post},
        {.uri = "/reset", .method = HTTP_GET, .handler = action_get},
        {.uri = "/forget", .method = HTTP_GET, .handler = action_get},
        {.uri = "/done", .method = HTTP_GET, .handler = done_get},
        {.uri = "/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/ota", .method = HTTP_POST, .handler = hab_updates_ota_post_handler},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(s_server, &uris[i]);
    }
    httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, not_found);
}
