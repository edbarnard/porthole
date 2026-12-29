// Habitaculum: time zone, internet time and an optional real-time clock. See hab_time.h.
#include "hab_time.h"

#include <stdlib.h>
#include <sys/time.h>
#include <time.h>
#include "esp_log.h"
#include "esp_netif_sntp.h"

static const char *TAG = "hab_time";

static hab_rtc_write_fn s_rtc_write;

// newlib has no timegm(): days since 1970-01-01 for a proleptic Gregorian date.
static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static time_t utc_tm_to_time(const struct tm *t)
{
    int64_t days = days_from_civil(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
    return (time_t)(days * 86400 + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec);
}

void hab_time_init(const char *tz, hab_rtc_read_fn rtc_read, hab_rtc_write_fn rtc_write)
{
    s_rtc_write = rtc_write;
    setenv("TZ", tz, 1);
    tzset();

    struct tm utc;
    bool valid = false;
    if (!rtc_read) {
        ESP_LOGI(TAG, "No real-time clock; waiting for NTP");
    } else if (rtc_read(&utc, &valid) == ESP_OK && valid) {
        struct timeval tv = {.tv_sec = utc_tm_to_time(&utc)};
        settimeofday(&tv, NULL);
        ESP_LOGI(TAG, "Time set from RTC: %04d-%02d-%02d %02d:%02d:%02d UTC", utc.tm_year + 1900,
                 utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
    } else {
        ESP_LOGW(TAG, "RTC time not valid; waiting for NTP");
    }
}

static void on_sntp_sync(struct timeval *tv)
{
    if (!s_rtc_write) {
        ESP_LOGI(TAG, "NTP sync");
        return;
    }
    struct tm utc;
    time_t secs = tv->tv_sec;
    gmtime_r(&secs, &utc);
    esp_err_t err = s_rtc_write(&utc);
    ESP_LOGI(TAG, "NTP sync; RTC %s", err == ESP_OK ? "updated" : "write failed");
}

void hab_time_start_sntp(void)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_HAB_SNTP_SERVER);
    cfg.sync_cb = on_sntp_sync;
    ESP_ERROR_CHECK(esp_netif_sntp_init(&cfg));
}
