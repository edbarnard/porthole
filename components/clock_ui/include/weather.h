// Forecast feed for the weather face. The face only draws; main/weather_fetch.c on the
// device (Open-Meteo) or the simulator's made-up weather pushes forecasts in.
// Temperatures are always Celsius here; the face converts for display.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WEATHER_HOURS 48
#define WEATHER_DAYS 6
#define WEATHER_PCT_UNKNOWN 255

typedef struct {
    time_t t;            // start of the hour
    float temp_c;
    uint8_t code;        // WMO weather code (as Open-Meteo reports it)
    uint8_t precip_pct;  // chance of precipitation, or WEATHER_PCT_UNKNOWN
    bool is_day;
} weather_hour_t;

typedef struct {
    time_t t;  // local midnight starting the day
    float hi_c, lo_c;
    uint8_t code;
    uint8_t precip_pct;
} weather_day_t;

typedef struct {
    time_t fetched;
    float temp_c, feels_c, wind_kmh;
    uint8_t code;
    bool is_day;
    int n_hours, n_days;
    weather_hour_t hours[WEATHER_HOURS];  // from the current hour on
    weather_day_t days[WEATHER_DAYS];     // from today on
} weather_t;

// Call once, before the UI starts. Without a location the face says how to set one.
void weather_configure(bool fahrenheit, bool has_location);

// --- LVGL thread / LVGL lock held ---

void weather_set(const weather_t *w);
// Show a problem ("No Wi-Fi", "HTTP 500"...) under the forecast; NULL clears it.
void weather_set_status(const char *msg);

// --- Safe from any thread (for the fetcher) ---

bool weather_wanted(void);  // the weather face is on screen

#ifdef __cplusplus
}
#endif
