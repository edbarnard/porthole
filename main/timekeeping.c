// Time sources, in order of trust:
//   1. NTP (once Wi-Fi is up; re-synced hourly) -> also written to the RTC
//   2. PCF85063 RTC (read at boot, so the clock is right before Wi-Fi connects)
// The RTC holds UTC; the time zone is applied only when displaying.
#include "app.h"
#include "board.h"

#include <stdlib.h>
#include <sys/time.h>
#include <time.h>
#include "esp_log.h"
#include "esp_netif_sntp.h"

static const char *TAG = "time";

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

void timekeeping_init(void)
{
    setenv("TZ", CONFIG_CLOCK_TIMEZONE, 1);
    tzset();

    struct tm utc;
    bool valid = false;
    if (board_rtc_read(&utc, &valid) == ESP_OK && valid) {
        struct timeval tv = {.tv_sec = utc_tm_to_time(&utc)};
        settimeofday(&tv, NULL);
        ESP_LOGI(TAG, "Clock set from RTC: %04d-%02d-%02d %02d:%02d:%02d UTC", utc.tm_year + 1900,
                 utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
    } else {
        ESP_LOGW(TAG, "RTC time not valid; waiting for NTP");
    }
}

static void on_sntp_sync(struct timeval *tv)
{
    struct tm utc;
    time_t secs = tv->tv_sec;
    gmtime_r(&secs, &utc);
    esp_err_t err = board_rtc_write(&utc);
    ESP_LOGI(TAG, "NTP sync; RTC %s", err == ESP_OK ? "updated" : "write failed");
}

void timekeeping_start_sntp(void)
{
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_CLOCK_SNTP_SERVER);
    cfg.sync_cb = on_sntp_sync;
    ESP_ERROR_CHECK(esp_netif_sntp_init(&cfg));
}
