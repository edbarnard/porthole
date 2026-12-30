// The sun's height through the local day, for the solar faces.
//
// Elevation from the usual low-precision solar position formulas (about 0.01° here, plenty
// for a clock). Twilight phases by the sun's angle below the horizon:
//   daylight          above -0.833° (the sun's upper edge, with refraction)
//   civil twilight    0.833° to 6° below
//   nautical twilight 6° to 12° below
//   astronomical      12° to 18° below
//   night             lower than 18° below
// Uses the radar's location (settings page). Without one, a rough guess from the time zone,
// marked `approx`.
#pragma once

#include <stdbool.h>
#include <time.h>
#include "lvgl.h"

#define SOLAR_STEP_S 300  // one sample every 5 minutes
#define SOLAR_MAX_SAMPLES 320  // a 25-hour day (DST change) is 301

#define SOLAR_SUNRISE_DEG (-0.833f)
#define SOLAR_CIVIL_DEG (-6.0f)
#define SOLAR_NAUTICAL_DEG (-12.0f)
#define SOLAR_ASTRO_DEG (-18.0f)

typedef struct {
    time_t midnight, next_midnight;  // the local day
    int count;
    float elev[SOLAR_MAX_SAMPLES];  // degrees, at midnight + i * SOLAR_STEP_S
    float max_elev, min_elev;
    // When the sun crosses each angle, rising (dawn) and setting (dusk); 0 = not today
    // (polar day or night, or a phase that never ends).
    time_t rise, set, civil_dawn, civil_dusk, nautical_dawn, nautical_dusk, astro_dawn, astro_dusk;
    time_t noon;  // highest point
    bool approx;  // no location set: guessed from the time zone
    double lat, lon;
} solar_day_t;

double solar_elevation(time_t t, double lat, double lon);

// Fills `d` for the local day containing `now`. Cheap to call often: it only recomputes
// when the day or the location changes. Returns true if it recomputed.
bool solar_day_update(solar_day_t *d, time_t now);

float solar_day_fraction(const solar_day_t *d, time_t t);  // 0 at midnight, 1 at the next
float solar_elevation_at(const solar_day_t *d, time_t t);  // from the samples
const char *solar_phase_name(float elev);
lv_color_t solar_sky_color(float elev);  // a sky for that sun height, night to midday
