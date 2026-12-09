// Moon phase face: today's Moon, lit as it is in the sky, with the phase name, how much
// of it is lit, and when the next full or new moon is.
//
// The phase comes from the mean synodic month counted from a known new moon. The real
// Moon runs up to about half a day ahead of or behind that, which doesn't show here.
//
// The Moon fills the screen, shaded per pixel into an RGB565 canvas: a made-up but recognisable map of
// the near side (the dark maria, a couple of bright craters), lit from the Sun's
// direction for the phase, with faint earthshine on the dark part. It is redrawn only
// when the phase has moved enough to show, every 20 minutes or so. South of the
// equator (going by the radar's location) the Moon is seen upside down.
#include "../clock_face.h"
#include "radar.h"

#include <stdbool.h>
#include <stdio.h>

#define MOON_D FACE_SIZE  // the Moon fills the screen
#define MOON_R 238
// The surface map is smooth, so it is kept at half resolution and stretched.
#define MAP_D (MOON_D / 2)
#define MAP_R (MOON_R / 2.0f)

#define SYNODIC_DAYS 29.530588853
#define NEW_MOON_2000 947182440.0  // 2000-01-06 18:14 UTC
#define REDRAW_PHASE 0.0005        // about 21 minutes

#define COLOR_TIME 0xC8CCD2
#define COLOR_NAME 0xF2EFE6
#define COLOR_INFO 0xB4BCC6

static lv_obj_t *s_canvas;
static lv_obj_t *s_time;
static lv_obj_t *s_name;
static lv_obj_t *s_info;
// Allocated once and kept: an old screen can still be drawn briefly after destroy().
static lv_draw_buf_t *s_buf;
static uint8_t *s_albedo;  // MAP_D x MAP_D surface brightness, 0..255
static double s_drawn_phase = -1;
static int s_min = -1;

// --- Surface map

typedef struct {
    float x, y, size;  // unit-disc position (x right, y down, north up) and radius
} blob_t;

// The maria, as overlapping blobs that merge into one dark field.
static const blob_t MARIA[] = {
    {-0.62f, -0.05f, 0.30f}, {-0.50f, 0.25f, 0.25f}, {-0.68f, -0.35f, 0.20f},  // Oceanus Procellarum
    {-0.32f, -0.42f, 0.27f},                                                   // Mare Imbrium
    {0.15f, -0.38f, 0.17f},                                                    // Mare Serenitatis
    {0.33f, -0.08f, 0.20f}, {0.42f, 0.05f, 0.14f},                             // Mare Tranquillitatis
    {0.72f, -0.28f, 0.12f},                                                    // Mare Crisium
    {0.58f, 0.18f, 0.15f},                                                     // Mare Fecunditatis
    {0.36f, 0.33f, 0.10f},                                                     // Mare Nectaris
    {-0.15f, 0.38f, 0.18f},                                                    // Mare Nubium
    {-0.48f, 0.42f, 0.10f},                                                    // Mare Humorum
    {0.05f, -0.18f, 0.09f},                                                    // Sinus Medii
    {-0.35f, -0.72f, 0.10f}, {-0.05f, -0.74f, 0.10f}, {0.25f, -0.70f, 0.10f}, // Mare Frigoris
};
// Young craters that stand out bright.
static const blob_t CRATERS[] = {
    {-0.12f, 0.72f, 0.05f},   // Tycho
    {-0.28f, -0.18f, 0.04f},  // Copernicus
    {-0.60f, -0.12f, 0.03f},  // Kepler
    {-0.78f, -0.40f, 0.03f},  // Aristarchus
};
#define SMALL_CRATERS 140
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static uint32_t hash(uint32_t x, uint32_t y)
{
    uint32_t h = x * 374761393u + y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float noise1(uint32_t x, uint32_t y)  // -1..1
{
    return ((int)(hash(x, y) & 0xFF) - 128) / 128.0f;
}

// Smooth value noise with cells `cell` pixels wide, -1..1.
static float value_noise(int px, int py, int cell, uint32_t seed)
{
    int cx = px / cell, cy = py / cell;
    float fx = (float)(px % cell) / cell, fy = (float)(py % cell) / cell;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = noise1(cx + seed, cy), b = noise1(cx + 1 + seed, cy);
    float c = noise1(cx + seed, cy + 1), d = noise1(cx + 1 + seed, cy + 1);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

static float smooth(float lo, float hi, float v)
{
    float t = (v - lo) / (hi - lo);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return t * t * (3 - 2 * t);
}

static void build_albedo(void)
{
    for (int py = 0; py < MAP_D; py++) {
        for (int px = 0; px < MAP_D; px++) {
            float x = (px - MAP_D / 2 + 0.5f) / MAP_R, y = (py - MAP_D / 2 + 0.5f) / MAP_R;
            // Wobble the coordinates a little so the maria's edges aren't round.
            float wx = x + value_noise(px, py, 16, 7) * 0.035f, wy = y + value_noise(px, py, 16, 91) * 0.035f;
            float field = 0;
            for (int i = 0; i < COUNT(MARIA); i++) {
                float dx = wx - MARIA[i].x, dy = wy - MARIA[i].y, r = MARIA[i].size * 0.95f;
                field += expf(-(dx * dx + dy * dy) / (r * r));
            }
            // A soft edge, with shading that follows the field inside it.
            float mare = 0.5f * smooth(0.45f, 1.1f, field) + 0.5f * smooth(0.15f, 1.5f, field);
            float a = 0.88f - 0.34f * mare;
            a += value_noise(px, py, 9, 3) * 0.05f * (1 - 0.5f * mare);  // mottled highlands
            for (int i = 0; i < COUNT(CRATERS); i++) {
                float dx = x - CRATERS[i].x, dy = y - CRATERS[i].y, r = CRATERS[i].size;
                a += 0.14f * expf(-(dx * dx + dy * dy) / (r * r));
            }
            a += value_noise(px, py, 4, 11) * 0.025f;                     // finer mottling
            a = a < 0.3f ? 0.3f : a > 1.0f ? 1.0f : a;
            s_albedo[py * MAP_D + px] = (uint8_t)(a * 255);
        }
    }

    // Small craters: a darker bowl with a bright rim.
    uint32_t seed = 2024;
    for (int i = 0; i < SMALL_CRATERS; i++) {
        seed = seed * 1664525u + 1013904223u;
        float cx = (float)(seed >> 8 & 0xFFF) / 4095.0f * MAP_D;
        seed = seed * 1664525u + 1013904223u;
        float cy = (float)(seed >> 8 & 0xFFF) / 4095.0f * MAP_D;
        seed = seed * 1664525u + 1013904223u;
        float u = (float)(seed >> 8 & 0xFFF) / 4095.0f;
        float r = 1.2f + 5.0f * u * u * u;  // mostly small
        int x0 = (int)(cx - 1.4f * r), x1 = (int)(cx + 1.4f * r) + 1;
        int y0 = (int)(cy - 1.4f * r), y1 = (int)(cy + 1.4f * r) + 1;
        for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < MAP_D; y++) {
            for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < MAP_D; x++) {
                float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy)) / r;
                float delta = (d < 1 ? -0.07f * (1 - d * d) : 0) + 0.06f * expf(-(d - 1) * (d - 1) / 0.04f);
                int v = s_albedo[y * MAP_D + x] + (int)(delta * 255);
                s_albedo[y * MAP_D + x] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
        }
    }
}

// --- Phase

static double phase_at(time_t t)  // 0 = new, 0.25 = first quarter, 0.5 = full
{
    double p = fmod(((double)t - NEW_MOON_2000) / 86400.0 / SYNODIC_DAYS, 1.0);
    return p < 0 ? p + 1 : p;
}

static const char *phase_name(double p)
{
    const double day = 1.0 / SYNODIC_DAYS;  // about a day either side of the main phases
    if (p < day || p > 1 - day) {
        return "New moon";
    } else if (p < 0.25 - day) {
        return "Waxing crescent";
    } else if (p < 0.25 + day) {
        return "First quarter";
    } else if (p < 0.5 - day) {
        return "Waxing gibbous";
    } else if (p < 0.5 + day) {
        return "Full moon";
    } else if (p < 0.75 - day) {
        return "Waning gibbous";
    } else if (p < 0.75 + day) {
        return "Last quarter";
    }
    return "Waning crescent";
}

// Calendar days from `now` to `then`, in local time (0 = today).
static int days_between(time_t now, time_t then)
{
    struct tm a, b;
    localtime_r(&now, &a);
    localtime_r(&then, &b);
    a.tm_hour = b.tm_hour = 12;
    a.tm_min = b.tm_min = a.tm_sec = b.tm_sec = 0;
    a.tm_isdst = b.tm_isdst = -1;
    return (int)lround(difftime(mktime(&b), mktime(&a)) / 86400.0);
}

static void info_text(time_t now, double p, char *buf, size_t len)
{
    int lit = (int)lround((1 - cos(2 * M_PI * p)) / 2 * 100);
    double to_full = fmod(0.5 - p + 1, 1.0), to_new = 1 - p;
    bool full = to_full < to_new;
    time_t when = now + (time_t)((full ? to_full : to_new) * SYNODIC_DAYS * 86400);
    int days = days_between(now, when);
    char in[24];
    if (days <= 0) {
        snprintf(in, sizeof(in), "today");
    } else if (days == 1) {
        snprintf(in, sizeof(in), "tomorrow");
    } else {
        snprintf(in, sizeof(in), "in %d days", days);
    }
    snprintf(buf, len, "%d%% lit, %s moon %s", lit, full ? "full" : "new", in);
}

// --- Drawing

// Surface brightness at full-size pixel (px, py), 0..1: the map, bilinear.
static float albedo_at(int px, int py)
{
    float mx = (px + 0.5f) / 2 - 0.5f, my = (py + 0.5f) / 2 - 0.5f;
    int x0 = (int)mx, y0 = (int)my;
    x0 = x0 < 0 ? 0 : x0 > MAP_D - 2 ? MAP_D - 2 : x0;
    y0 = y0 < 0 ? 0 : y0 > MAP_D - 2 ? MAP_D - 2 : y0;
    float fx = mx - x0, fy = my - y0;
    fx = fx < 0 ? 0 : fx > 1 ? 1 : fx;
    fy = fy < 0 ? 0 : fy > 1 ? 1 : fy;
    const uint8_t *m = s_albedo + y0 * MAP_D + x0;
    float top = m[0] + (m[1] - m[0]) * fx, bottom = m[MAP_D] + (m[MAP_D + 1] - m[MAP_D]) * fx;
    return (top + (bottom - top) * fy) / 255.0f;
}

static void draw_moon(double p)
{
    double lat = 0, lon = 0;
    radar_location(&lat, &lon);
    bool south = radar_has_location() && lat < 0;
    // Sun direction as seen from Earth, in the Moon's frame (z towards us): behind the
    // Moon at new moon, to its right (west, northern view) at first quarter.
    float sx = (float)sin(2 * M_PI * p), sz = (float)-cos(2 * M_PI * p);
    if (south) {
        sx = -sx;
    }
    static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    for (int py = 0; py < MOON_D; py++) {
        uint16_t *row = (uint16_t *)(s_buf->data + py * s_buf->header.stride);
        for (int px = 0; px < MOON_D; px++) {
            float x = (px - MOON_D / 2 + 0.5f) / MOON_R, y = (py - MOON_D / 2 + 0.5f) / MOON_R;
            float d2 = x * x + y * y;
            float cover = (1.0f - sqrtf(d2)) * MOON_R + 0.5f;  // anti-aliased rim
            if (cover <= 0) {
                row[px] = 0;
                continue;
            }
            cover = cover > 1 ? 1 : cover;
            float z = sqrtf(d2 < 1 ? 1 - d2 : 0);
            float sun = x * sx + z * sz;
            float lit = (sun + 0.011f) / 0.022f;  // soft terminator, a few pixels wide
            lit = lit < 0 ? 0 : lit > 1 ? 1 : lit;
            lit = lit * lit * (3 - 2 * lit);
            int ax = south ? MOON_D - 1 - px : px, ay = south ? MOON_D - 1 - py : py;
            float a = albedo_at(ax, ay) + noise1((uint32_t)ax, (uint32_t)ay) * 0.025f;  // + fine grain
            float day = a * (0.80f + 0.20f * z) * lit, night = a * 0.07f * (1 - lit);
            float r = (day * 1.00f + night * 0.78f) * cover * 255;
            float g = (day * 0.98f + night * 0.86f) * cover * 255;
            float b = (day * 0.93f + night * 1.00f) * cover * 255;
            float dth = (BAYER[py & 3][px & 3] + 0.5f) / 16.0f;
            int R = (int)(r / 8 + dth), G = (int)(g / 4 + dth), B = (int)(b / 8 + dth);
            row[px] = (uint16_t)((LV_MIN(R, 31) << 11) | (LV_MIN(G, 63) << 5) | LV_MIN(B, 31));
        }
    }
    s_drawn_phase = p;
    lv_obj_invalidate(s_canvas);
}

// A translucent dark pill, so text reads over the bright Moon. Children stack.
static lv_obj_t *pill(lv_obj_t *screen)
{
    lv_obj_t *p = lv_obj_create(screen);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(p, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(p, 150, 0);
    lv_obj_set_style_radius(p, 22, 0);
    lv_obj_set_style_pad_hor(p, 18, 0);
    lv_obj_set_style_pad_ver(p, 6, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(p, 2, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_CLICKABLE);  // let swipes through to the screen
    return p;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

// --- Face interface

static void create(lv_obj_t *screen)
{
    if (!s_buf) {
        s_buf = lv_draw_buf_create(MOON_D, MOON_D, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
        s_albedo = lv_malloc(MAP_D * MAP_D);
        LV_ASSERT_MALLOC(s_buf);
        LV_ASSERT_MALLOC(s_albedo);
        build_albedo();
    }
    s_canvas = lv_canvas_create(screen);
    lv_canvas_set_draw_buf(s_canvas, s_buf);
    lv_obj_center(s_canvas);

    lv_obj_t *top = pill(screen);
    lv_obj_align(top, LV_ALIGN_TOP_MID, 0, 40);
    s_time = label(top, &lv_font_montserrat_28, COLOR_TIME);
    lv_obj_t *bottom = pill(screen);
    lv_obj_align(bottom, LV_ALIGN_BOTTOM_MID, 0, -46);
    s_name = label(bottom, &lv_font_montserrat_28, COLOR_NAME);
    s_info = label(bottom, &lv_font_montserrat_20, COLOR_INFO);
    s_drawn_phase = -1;
    s_min = -1;
}

static void update(const struct tm *now, int millis)
{
    (void)millis;
    if (now->tm_min == s_min) {
        return;
    }
    s_min = now->tm_min;
    int h12 = now->tm_hour % 12 ? now->tm_hour % 12 : 12;
    lv_label_set_text_fmt(s_time, "%d:%02d", h12, now->tm_min);

    struct tm copy = *now;
    time_t t = mktime(&copy);
    double p = phase_at(t);
    if (s_drawn_phase < 0 || fabs(p - s_drawn_phase) > REDRAW_PHASE) {
        draw_moon(p);
    }
    lv_label_set_text(s_name, phase_name(p));
    char buf[48];
    info_text(t, p, buf, sizeof(buf));
    lv_label_set_text(s_info, buf);
}

static void destroy(void)
{
    s_canvas = s_time = s_name = s_info = NULL;
}

const clock_face_t face_moon = {
    .name = "moon",
    .title = "Moon phase",
    .period_ms = 1000,
    .create = create,
    .update = update,
    .destroy = destroy,
};
