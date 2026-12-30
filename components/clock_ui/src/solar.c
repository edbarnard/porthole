// The sun's height through the local day. See solar.h.
#include "solar.h"
#include "radar.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define RAD (M_PI / 180.0)

double solar_elevation(time_t t, double lat, double lon)
{
    double n = (double)t / 86400.0 + 2440587.5 - 2451545.0;  // days since J2000.0
    double L = fmod(280.460 + 0.9856474 * n, 360.0);          // mean longitude
    double g = fmod(357.528 + 0.9856003 * n, 360.0) * RAD;     // mean anomaly
    double lambda = (L + 1.915 * sin(g) + 0.020 * sin(2 * g)) * RAD;  // ecliptic longitude
    double eps = (23.439 - 0.0000004 * n) * RAD;               // obliquity
    double ra = atan2(cos(eps) * sin(lambda), cos(lambda));
    double dec = asin(sin(eps) * sin(lambda));
    double gmst = fmod(280.46061837 + 360.98564736629 * n, 360.0);  // sidereal time, degrees
    double ha = (gmst + lon) * RAD - ra;                       // hour angle
    double la = lat * RAD;
    double s = sin(la) * sin(dec) + cos(la) * cos(dec) * cos(ha);
    return asin(s < -1 ? -1 : s > 1 ? 1 : s) / RAD;
}

// Where the sun is without a location: longitude from the time zone (15° an hour), a
// mid-northern latitude.
static void guess_location(time_t now, double *lat, double *lon)
{
    struct tm g;
    gmtime_r(&now, &g);
    g.tm_isdst = -1;
    double offset_h = difftime(now, mktime(&g)) / 3600.0;  // local - UTC
    *lat = 40.0;
    *lon = offset_h * 15.0;
}

// First crossing of `deg` going up (rising) or the last going down, interpolated.
static time_t crossing(const solar_day_t *d, float deg, bool rising)
{
    if (rising) {
        for (int i = 1; i < d->count; i++) {
            if (d->elev[i - 1] < deg && d->elev[i] >= deg) {
                float f = (deg - d->elev[i - 1]) / (d->elev[i] - d->elev[i - 1]);
                return d->midnight + (time_t)((i - 1 + f) * SOLAR_STEP_S);
            }
        }
    } else {
        for (int i = d->count - 1; i > 0; i--) {
            if (d->elev[i - 1] >= deg && d->elev[i] < deg) {
                float f = (d->elev[i - 1] - deg) / (d->elev[i - 1] - d->elev[i]);
                return d->midnight + (time_t)((i - 1 + f) * SOLAR_STEP_S);
            }
        }
    }
    return 0;
}

bool solar_day_update(solar_day_t *d, time_t now)
{
    struct tm lt;
    localtime_r(&now, &lt);
    lt.tm_hour = lt.tm_min = lt.tm_sec = 0;
    lt.tm_isdst = -1;
    time_t midnight = mktime(&lt);
    lt.tm_mday += 1;
    lt.tm_isdst = -1;
    time_t next = mktime(&lt);

    double lat, lon;
    bool approx = !radar_has_location();
    if (approx) {
        guess_location(now, &lat, &lon);
    } else {
        radar_location(&lat, &lon);
    }
    if (d->midnight == midnight && d->count > 0 && d->lat == lat && d->lon == lon) {
        return false;
    }

    memset(d, 0, sizeof(*d));
    d->midnight = midnight;
    d->next_midnight = next;
    d->approx = approx;
    d->lat = lat;
    d->lon = lon;
    d->count = (int)((next - midnight) / SOLAR_STEP_S) + 1;
    if (d->count > SOLAR_MAX_SAMPLES) {
        d->count = SOLAR_MAX_SAMPLES;
    }
    d->max_elev = -90;
    d->min_elev = 90;
    int top = 0;
    for (int i = 0; i < d->count; i++) {
        d->elev[i] = (float)solar_elevation(midnight + (time_t)i * SOLAR_STEP_S, lat, lon);
        if (d->elev[i] > d->max_elev) {
            d->max_elev = d->elev[i];
            top = i;
        }
        if (d->elev[i] < d->min_elev) {
            d->min_elev = d->elev[i];
        }
    }
    d->noon = midnight + (time_t)top * SOLAR_STEP_S;
    d->rise = crossing(d, SOLAR_SUNRISE_DEG, true);
    d->set = crossing(d, SOLAR_SUNRISE_DEG, false);
    d->civil_dawn = crossing(d, SOLAR_CIVIL_DEG, true);
    d->civil_dusk = crossing(d, SOLAR_CIVIL_DEG, false);
    d->nautical_dawn = crossing(d, SOLAR_NAUTICAL_DEG, true);
    d->nautical_dusk = crossing(d, SOLAR_NAUTICAL_DEG, false);
    d->astro_dawn = crossing(d, SOLAR_ASTRO_DEG, true);
    d->astro_dusk = crossing(d, SOLAR_ASTRO_DEG, false);
    return true;
}

float solar_day_fraction(const solar_day_t *d, time_t t)
{
    double span = difftime(d->next_midnight, d->midnight);
    float f = span > 0 ? (float)(difftime(t, d->midnight) / span) : 0;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

float solar_elevation_at(const solar_day_t *d, time_t t)
{
    if (d->count < 2) {
        return 0;
    }
    double i = difftime(t, d->midnight) / SOLAR_STEP_S;
    if (i <= 0) {
        return d->elev[0];
    }
    if (i >= d->count - 1) {
        return d->elev[d->count - 1];
    }
    int k = (int)i;
    float f = (float)(i - k);
    return d->elev[k] + (d->elev[k + 1] - d->elev[k]) * f;
}

const char *solar_phase_name(float elev)
{
    if (elev >= SOLAR_SUNRISE_DEG) {
        return elev < 6.0f ? "Golden hour" : "Daylight";
    }
    if (elev >= SOLAR_CIVIL_DEG) {
        return "Civil twilight";
    }
    if (elev >= SOLAR_NAUTICAL_DEG) {
        return "Nautical twilight";
    }
    if (elev >= SOLAR_ASTRO_DEG) {
        return "Astronomical twilight";
    }
    return "Night";
}

// Sky colours at sun heights (degrees), blended in between.
static const struct {
    float deg;
    uint32_t rgb;
} SKY[] = {
    {-90, 0x05060C}, {-18, 0x070912}, {-12, 0x141A3A}, {-6, 0x2D2F63},
    {-2, 0x6B4A7E},  {0, 0xC4685A},   {3, 0xE0915A},   {8, 0x8FA7C4},
    {20, 0x4F86C4},  {90, 0x2F6DB5},
};

lv_color_t solar_sky_color(float elev)
{
    int n = (int)(sizeof(SKY) / sizeof(SKY[0]));
    if (elev <= SKY[0].deg) {
        return lv_color_hex(SKY[0].rgb);
    }
    for (int i = 1; i < n; i++) {
        if (elev <= SKY[i].deg) {
            float f = (elev - SKY[i - 1].deg) / (SKY[i].deg - SKY[i - 1].deg);
            uint8_t mix = (uint8_t)(f * 255.0f);
            return lv_color_mix(lv_color_hex(SKY[i].rgb), lv_color_hex(SKY[i - 1].rgb), mix);
        }
    }
    return lv_color_hex(SKY[n - 1].rgb);
}
