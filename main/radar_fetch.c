// Feeds the radar face with live aircraft from the adsb.fi open data API
// (https://github.com/adsbfi/opendata; no key, about 1 request/s allowed).
// Polls only while the radar face is on screen.
#include "app.h"
#include "radar.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "radar";

#define POLL_MS 5000
#define MIN_GAP_MS 1500  // even when the range changes: stay well under 1 request/s
#define MAX_BODY (512 * 1024)

static radar_aircraft_t s_ac[RADAR_MAX_AIRCRAFT];
static int s_saved_km;

// The response and its parsed tree can be a few hundred KB: keep them in PSRAM.
static void *psram_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

static void show_status(const char *msg)
{
    lvgl_port_lock(0);
    radar_set_status(msg);
    lvgl_port_unlock();
}

static float num_or_nan(const cJSON *obj, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(v) ? (float)v->valuedouble : NAN;
}

static void copy_trimmed(char *dst, size_t len, const cJSON *v)
{
    dst[0] = '\0';
    if (!cJSON_IsString(v)) {
        return;
    }
    const char *s = v->valuestring;
    while (*s == ' ') {
        s++;
    }
    size_t n = 0;
    while (s[n] && n < len - 1) {
        dst[n] = (char)toupper((unsigned char)s[n]);
        n++;
    }
    while (n > 0 && dst[n - 1] == ' ') {
        n--;
    }
    dst[n] = '\0';
}

// Returns the number of airborne aircraft parsed into s_ac, or -1 if the JSON is unusable.
static int parse(const char *body)
{
    cJSON *root = cJSON_Parse(body);
    if (!root) {
        return -1;
    }
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "ac");
    if (!cJSON_IsArray(list)) {
        list = cJSON_GetObjectItemCaseSensitive(root, "aircraft");
    }
    int n = 0;
    const cJSON *a;
    cJSON_ArrayForEach(a, list)
    {
        if (n >= RADAR_MAX_AIRCRAFT) {
            break;
        }
        const cJSON *lat = cJSON_GetObjectItemCaseSensitive(a, "lat");
        const cJSON *lon = cJSON_GetObjectItemCaseSensitive(a, "lon");
        if (!cJSON_IsNumber(lat) || !cJSON_IsNumber(lon)) {
            continue;
        }
        const cJSON *alt = cJSON_GetObjectItemCaseSensitive(a, "alt_baro");
        if (cJSON_IsString(alt)) {
            continue;  // "ground": skip taxiing and parked aircraft
        }
        radar_aircraft_t *r = &s_ac[n];
        memset(r, 0, sizeof(*r));
        r->lat = lat->valuedouble;
        r->lon = lon->valuedouble;
        if (cJSON_IsNumber(alt)) {
            r->alt_ft = (int32_t)alt->valuedouble;
        } else {
            float geom = num_or_nan(a, "alt_geom");
            r->alt_ft = isnan(geom) ? RADAR_ALT_UNKNOWN : (int32_t)geom;
        }
        r->track_deg = num_or_nan(a, "track");
        if (isnan(r->track_deg)) {
            r->track_deg = num_or_nan(a, "true_heading");
        }
        r->gs_kt = num_or_nan(a, "gs");
        float seen = num_or_nan(a, "seen_pos");
        r->age_s = isnan(seen) ? 0.0f : fminf(fmaxf(seen, 0.0f), 30.0f);
        copy_trimmed(r->callsign, sizeof(r->callsign), cJSON_GetObjectItemCaseSensitive(a, "flight"));
        if (!r->callsign[0]) {
            copy_trimmed(r->callsign, sizeof(r->callsign), cJSON_GetObjectItemCaseSensitive(a, "hex"));
        }
        copy_trimmed(r->type, sizeof(r->type), cJSON_GetObjectItemCaseSensitive(a, "t"));
        n++;
    }
    cJSON_Delete(root);
    return n;
}

// GET the URL into a PSRAM buffer. Returns the HTTP status, or -1 on a transport error.
// Also used by weather_fetch.c.
int http_get_psram(const char *url, const char *user_agent, char **out)
{
    *out = NULL;
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 8000,
        .user_agent = user_agent,
        .buffer_size = 4096,
        .buffer_size_tx = 2048,  // GitHub's download redirects go to very long URLs
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        return -1;
    }
    int status = -1;
    for (int hop = 0; hop < 5; hop++) {
        if (esp_http_client_open(c, 0) != ESP_OK) {
            status = -1;
            break;
        }
        esp_http_client_fetch_headers(c);
        status = esp_http_client_get_status_code(c);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            // Follow it (as esp_https_ota does): drop this body, then open the new URL.
            esp_http_client_flush_response(c, NULL);
            if (esp_http_client_set_redirection(c) != ESP_OK) {
                break;
            }
            continue;
        }
        size_t cap = 64 * 1024, len = 0;
        char *buf = psram_malloc(cap);
        while (buf) {
            if (len + 4096 + 1 > cap) {
                if (cap >= MAX_BODY) {
                    break;  // more than we'd ever draw; parse what we have (it will fail cleanly)
                }
                char *bigger = heap_caps_realloc(buf, cap * 2, MALLOC_CAP_SPIRAM);
                if (!bigger) {
                    break;
                }
                buf = bigger;
                cap *= 2;
            }
            int r = esp_http_client_read(c, buf + len, 4096);
            if (r <= 0) {
                break;
            }
            len += (size_t)r;
        }
        if (buf) {
            buf[len] = '\0';
            *out = buf;
        }
        break;
    }
    esp_http_client_cleanup(c);
    return status;
}

static void fetch_once(void)
{
    double lat, lon;
    radar_location(&lat, &lon);
    float dist_nm = radar_fetch_radius_km() / 1.852f;
    char url[128];
    snprintf(url, sizeof(url), "https://opendata.adsb.fi/api/v3/lat/%.4f/lon/%.4f/dist/%.0f", lat, lon,
             ceilf(dist_nm));

    char *body;
    int status = http_get_psram(url, "esp32-clock-radar", &body);
    if (status != 200) {
        char msg[24];
        if (status < 0) {
            snprintf(msg, sizeof(msg), "No connection");
        } else {
            snprintf(msg, sizeof(msg), "HTTP %d", status);
        }
        ESP_LOGW(TAG, "%s", msg);
        show_status(msg);
        free(body);
        return;
    }
    int n = body ? parse(body) : -1;
    free(body);
    if (n < 0) {
        ESP_LOGW(TAG, "Bad response");
        show_status("Bad data");
        return;
    }
    ESP_LOGD(TAG, "%d aircraft", n);
    lvgl_port_lock(0);
    radar_set_traffic(s_ac, n);
    lvgl_port_unlock();
}

static void radar_task(void *arg)
{
    (void)arg;
    TickType_t last = 0;
    uint32_t last_gen = 0;
    bool fetched = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(200));
        if (!radar_wanted()) {
            continue;
        }
        uint32_t gen = radar_generation();
        if (gen != last_gen && radar_range_km() != s_saved_km) {
            s_saved_km = radar_range_km();  // remember the range picked by swiping
            settings_set_radar_km(s_saved_km);
        }
        TickType_t since = xTaskGetTickCount() - last;
        if (fetched && (since < pdMS_TO_TICKS(MIN_GAP_MS) || (gen == last_gen && since < pdMS_TO_TICKS(POLL_MS)))) {
            continue;
        }
        last = xTaskGetTickCount();
        last_gen = gen;
        fetched = true;
        if (!net_wait_connected(0)) {
            show_status("No Wi-Fi");
            continue;
        }
        fetch_once();
    }
}

void radar_fetch_start(void)
{
    if (!radar_has_location()) {
        ESP_LOGW(TAG, "No radar location set; the radar face asks for one");
        return;
    }
    s_saved_km = radar_range_km();
    cJSON_Hooks hooks = {.malloc_fn = psram_malloc, .free_fn = free};
    cJSON_InitHooks(&hooks);
    xTaskCreatePinnedToCore(radar_task, "radar", 8192, NULL, 3, NULL, 0);
}
