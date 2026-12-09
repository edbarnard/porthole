// Aircraft feed for the radar face. The face only draws; whoever has a network
// connection (main/radar_fetch.c on the device, synthetic traffic in the simulator)
// pushes aircraft in through these functions.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RADAR_MAX_AIRCRAFT 96
#define RADAR_ALT_UNKNOWN INT32_MIN

typedef struct {
    char callsign[9];  // flight number or, failing that, ICAO hex; may be empty
    char type[5];      // ICAO type designator, e.g. "B738"; may be empty
    double lat, lon;   // degrees
    float track_deg;   // course over ground, 0 = north; NAN if unknown
    float gs_kt;       // ground speed in knots; NAN if unknown
    int32_t alt_ft;    // barometric altitude, or RADAR_ALT_UNKNOWN
    float age_s;       // how old the position already was when it was fetched
} radar_aircraft_t;

// Set the radar's centre and initial range. Call once, before the UI starts.
void radar_configure(double lat, double lon, int range_km);

// --- LVGL thread / LVGL lock held ---

// Replace the traffic picture. Positions are dead-reckoned from now on.
void radar_set_traffic(const radar_aircraft_t *aircraft, int count);
// Show a problem ("No Wi-Fi", "HTTP 429"...) in place of the aircraft count; NULL clears it.
void radar_set_status(const char *msg);

// --- Safe from any thread (for the fetcher) ---

bool radar_wanted(void);           // the radar face is on screen
bool radar_has_location(void);     // radar_configure was given a real position
void radar_location(double *lat, double *lon);
float radar_fetch_radius_km(void);  // area worth fetching for the current range
uint32_t radar_generation(void);    // changes when the range does: fetch again now
int radar_range_km(void);           // current outer-ring range (to save it)

#ifdef __cplusplus
}
#endif
