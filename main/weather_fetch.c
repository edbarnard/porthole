// Feeds the weather face from Open-Meteo (https://open-meteo.com; free, no key, fine for
// a few requests a day). Fetches only while the weather face is on screen, at most every
// 15 minutes; a failed attempt is retried after a minute.
#include "app.h"
#include "hab_net_fetch.h"
#include "hab_wifi.h"
#include "weather.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "hab_board_display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "weather";

#define REFRESH_S (15 * 60)
#define RETRY_S 60

static weather_t s_w;  // ~1.5 KB: keep it off the task's stack
static double s_lat, s_lon;

static void *psram_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

static void show_status(const char *msg)
{
    hab_board_display_lock(0);
    weather_set_status(msg);
    hab_board_display_unlock();
}

static double num(const cJSON *obj, const char *key, double fallback)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(v) ? v->valuedouble : fallback;
}

// Element i of array `key` in `obj`, or fallback if missing or null.
static double at(const cJSON *obj, const char *key, int i, double fallback)
{
    const cJSON *v = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(obj, key), i);
    return cJSON_IsNumber(v) ? v->valuedouble : fallback;
}

static bool parse(const char *body, weather_t *w)
{
    cJSON *root = cJSON_Parse(body);
    if (!root) {
        return false;
    }
    const cJSON *cur = cJSON_GetObjectItemCaseSensitive(root, "current");
    const cJSON *hourly = cJSON_GetObjectItemCaseSensitive(root, "hourly");
    const cJSON *daily = cJSON_GetObjectItemCaseSensitive(root, "daily");
    bool ok = cJSON_IsObject(cur) && cJSON_IsObject(hourly) && cJSON_IsObject(daily);
    if (ok) {
        memset(w, 0, sizeof(*w));
        w->fetched = time(NULL);
        w->temp_c = (float)num(cur, "temperature_2m", NAN);
        w->feels_c = (float)num(cur, "apparent_temperature", NAN);
        w->wind_kmh = (float)num(cur, "wind_speed_10m", NAN);
        w->code = (uint8_t)num(cur, "weather_code", 3);
        w->is_day = num(cur, "is_day", 1) != 0;
        ok = !isnan(w->temp_c);

        int nh = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(hourly, "time"));
        for (int i = 0; i < nh && w->n_hours < WEATHER_HOURS; i++) {
            weather_hour_t *h = &w->hours[w->n_hours];
            h->t = (time_t)at(hourly, "time", i, 0);
            h->temp_c = (float)at(hourly, "temperature_2m", i, NAN);
            if (!h->t || isnan(h->temp_c)) {
                continue;
            }
            h->code = (uint8_t)at(hourly, "weather_code", i, 3);
            h->precip_pct = (uint8_t)at(hourly, "precipitation_probability", i, WEATHER_PCT_UNKNOWN);
            h->is_day = at(hourly, "is_day", i, 1) != 0;
            w->n_hours++;
        }
        int nd = cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(daily, "time"));
        for (int i = 0; i < nd && w->n_days < WEATHER_DAYS; i++) {
            weather_day_t *d = &w->days[w->n_days];
            d->t = (time_t)at(daily, "time", i, 0);
            d->hi_c = (float)at(daily, "temperature_2m_max", i, NAN);
            d->lo_c = (float)at(daily, "temperature_2m_min", i, NAN);
            if (!d->t || isnan(d->hi_c) || isnan(d->lo_c)) {
                continue;
            }
            d->code = (uint8_t)at(daily, "weather_code", i, 3);
            d->precip_pct = (uint8_t)at(daily, "precipitation_probability_max", i, WEATHER_PCT_UNKNOWN);
            w->n_days++;
        }
    }
    cJSON_Delete(root);
    return ok;
}

static bool fetch_once(void)
{
    char url[512];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.3f&longitude=%.3f"
             "&current=temperature_2m,apparent_temperature,weather_code,is_day,wind_speed_10m"
             "&hourly=temperature_2m,weather_code,precipitation_probability,is_day"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
             "&timezone=auto&timeformat=unixtime&forecast_days=%d&forecast_hours=%d",
             s_lat, s_lon, WEATHER_DAYS, WEATHER_HOURS);
    char *body;
    int status = hab_http_get(url, "porthole-weather", &body);
    if (status != 200) {
        char msg[24];
        snprintf(msg, sizeof(msg), status < 0 ? "No connection" : "HTTP %d", status);
        ESP_LOGW(TAG, "%s", msg);
        show_status(msg);
        free(body);
        return false;
    }
    bool ok = body && parse(body, &s_w);
    free(body);
    if (!ok) {
        ESP_LOGW(TAG, "Bad response");
        show_status("Bad data");
        return false;
    }
    ESP_LOGI(TAG, "%.1f C, code %d, %d hours, %d days", s_w.temp_c, s_w.code, s_w.n_hours, s_w.n_days);
    hab_board_display_lock(0);
    weather_set(&s_w);
    hab_board_display_unlock();
    return true;
}

static void weather_task(void *arg)
{
    (void)arg;
    TickType_t next = 0;  // earliest tick for the next attempt
    bool tried = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(500));
        if (!weather_wanted() || (tried && (int32_t)(xTaskGetTickCount() - next) < 0)) {
            continue;
        }
        tried = true;
        if (!hab_wifi_wait_connected(0)) {
            show_status("No Wi-Fi");
            next = xTaskGetTickCount() + pdMS_TO_TICKS(5000);
            continue;
        }
        bool ok = fetch_once();
        next = xTaskGetTickCount() + pdMS_TO_TICKS((ok ? REFRESH_S : RETRY_S) * 1000);
    }
}

void weather_fetch_start(const clock_config_t *cfg)
{
    if (!cfg->lat[0] || !cfg->lon[0]) {
        ESP_LOGW(TAG, "No location set; the weather face asks for one");
        return;
    }
    s_lat = atof(cfg->lat);
    s_lon = atof(cfg->lon);
    cJSON_Hooks hooks = {.malloc_fn = psram_malloc, .free_fn = free};
    cJSON_InitHooks(&hooks);
    xTaskCreatePinnedToCore(weather_task, "weather", 8192, NULL, 3, NULL, 0);
}
