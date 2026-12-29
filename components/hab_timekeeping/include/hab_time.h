// Habitaculum: time sources, in order of trust:
//   1. NTP (once Wi-Fi is up; re-synced hourly), also written to the real-time clock
//   2. the board's real-time clock, if it has one (read at start, so the time is right
//      before Wi-Fi connects)
// The real-time clock holds UTC; the time zone only applies to local time.
#pragma once

#include <stdbool.h>
#include <time.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef esp_err_t (*hab_rtc_read_fn)(struct tm *utc, bool *valid);
typedef esp_err_t (*hab_rtc_write_fn)(const struct tm *utc);

// Sets the time zone (POSIX TZ string) and, if the board has a real-time clock, the system
// time from it. Pass NULL for both functions on boards without one.
void hab_time_init(const char *tz, hab_rtc_read_fn rtc_read, hab_rtc_write_fn rtc_write);
// Starts NTP (CONFIG_HAB_SNTP_SERVER). Call after the network stack is up (hab_wifi_start()).
void hab_time_start_sntp(void);

#ifdef __cplusplus
}
#endif
