// Weather forecast: current conditions with a drawn icon, the next 24 hours as a
// temperature curve over chance-of-rain bars (night hours shaded), and the next four
// days. Data comes in through weather.h; nothing here touches the network.
#include "../clock_face.h"
#include "weather.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// Layout
#define ICON_CX 156
#define ICON_CY 128
#define ICON_SIZE 108
#define GX0 56   // graph x range (hour 0 .. hour 24)
#define GX1 424
#define GY0 250  // curve y range (warmest .. coldest)
#define GY1 290
#define BAND_Y0 226  // shaded night band and rain bars
#define BAND_Y1 316
#define RAIN_H 44
#define DAY_Y 330    // top of the day columns
#define DAY_DX 80
#define GRAPH_HOURS 24

#define C_TEXT 0xEEF3F8
#define C_DIM 0x9FB0C2
#define C_CURVE 0xFFB347
#define C_RAIN 0x4A9EFF
#define C_SUN 0xFFC94A
#define C_MOON 0xE8E4D0
#define C_CLOUD 0xE3E9EF
#define C_CLOUD_DARK 0x95A2AF
#define C_SNOW 0xFFFFFF

typedef enum { IC_SUN, IC_PARTLY, IC_CLOUD, IC_FOG, IC_DRIZZLE, IC_RAIN, IC_SNOW, IC_THUNDER } icon_t;

static weather_t s_w;
static bool s_have;
static bool s_fahrenheit, s_has_location;
static char s_status[32];
static volatile bool s_active;

static lv_obj_t *s_canvas;
static lv_obj_t *s_time, *s_temp, *s_cond, *s_hilo, *s_note;
static int s_min = -1;
static time_t s_now;  // from update(): the simulator's clock may not be the system's

void weather_configure(bool fahrenheit, bool has_location)
{
    s_fahrenheit = fahrenheit;
    s_has_location = has_location;
}

bool weather_wanted(void)
{
    return s_active;
}

static int disp_temp(float c)
{
    return (int)lroundf(s_fahrenheit ? c * 9.0f / 5.0f + 32.0f : c);
}

static icon_t icon_for(int code)
{
    if (code <= 0) return IC_SUN;
    if (code <= 2) return IC_PARTLY;
    if (code == 3) return IC_CLOUD;
    if (code == 45 || code == 48) return IC_FOG;
    if (code >= 51 && code <= 57) return IC_DRIZZLE;
    if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return IC_RAIN;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return IC_SNOW;
    if (code >= 95) return IC_THUNDER;
    return IC_CLOUD;
}

static const char *describe(int code, bool day)
{
    switch (code) {
    case 0: return day ? "Sunny" : "Clear";
    case 1: return day ? "Mostly sunny" : "Mostly clear";
    case 2: return "Partly cloudy";
    case 3: return "Overcast";
    case 45: case 48: return "Fog";
    case 51: case 53: case 55: return "Drizzle";
    case 56: case 57: return "Freezing drizzle";
    case 61: return "Light rain";
    case 63: return "Rain";
    case 65: return "Heavy rain";
    case 66: case 67: return "Freezing rain";
    case 71: return "Light snow";
    case 73: return "Snow";
    case 75: return "Heavy snow";
    case 77: return "Snow grains";
    case 80: return "Light showers";
    case 81: return "Showers";
    case 82: return "Heavy showers";
    case 85: case 86: return "Snow showers";
    case 95: return "Thunderstorm";
    case 96: case 99: return "Thunder and hail";
    default: return "";
    }
}

static uint32_t background_for(int code, bool day)
{
    switch (icon_for(code)) {
    case IC_SUN:
    case IC_PARTLY: return day ? 0x16324F : 0x0A1222;
    case IC_SNOW: return day ? 0x26323E : 0x141B24;
    case IC_THUNDER: return 0x1A1626;
    default: return day ? 0x1C2631 : 0x0F151D;
    }
}

// --- drawing helpers

static void disc(lv_layer_t *layer, float cx, float cy, float r, uint32_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = {(int32_t)(cx - r), (int32_t)(cy - r), (int32_t)(cx + r), (int32_t)(cy + r)};
    lv_draw_rect(layer, &d, &a);
}

static void box(lv_layer_t *layer, float x1, float y1, float x2, float y2, uint32_t color, lv_opa_t opa,
                int32_t radius)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opa;
    d.radius = radius;
    lv_area_t a = {(int32_t)x1, (int32_t)y1, (int32_t)x2 - 1, (int32_t)y2 - 1};
    lv_draw_rect(layer, &d, &a);
}

static void line(lv_layer_t *layer, float x1, float y1, float x2, float y2, float w, uint32_t color)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.width = (int32_t)(w + 0.5f);
    d.round_start = d.round_end = 1;
    d.p1.x = x1;
    d.p1.y = y1;
    d.p2.x = x2;
    d.p2.y = y2;
    lv_draw_line(layer, &d);
}

static void text(lv_layer_t *layer, const char *s, const lv_font_t *font, uint32_t color, int32_t cx, int32_t y)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = s;
    d.text_local = 1;  // drawn after this returns: let LVGL copy it
    d.font = font;
    d.color = lv_color_hex(color);
    d.align = LV_TEXT_ALIGN_CENTER;
    lv_area_t a = {cx - 60, y, cx + 60, y + lv_font_get_line_height(font)};
    lv_draw_label(layer, &d, &a);
}

// --- icons, drawn from circles and lines so they scale to any size

static void sun(lv_layer_t *layer, float cx, float cy, float s)
{
    for (int i = 0; i < 8; i++) {
        float a = (float)i * (float)M_PI / 4.0f;
        line(layer, cx + cosf(a) * s * 0.33f, cy + sinf(a) * s * 0.33f, cx + cosf(a) * s * 0.46f,
             cy + sinf(a) * s * 0.46f, fmaxf(2.0f, s * 0.06f), C_SUN);
    }
    disc(layer, cx, cy, s * 0.24f, C_SUN);
}

static void moon(lv_layer_t *layer, float cx, float cy, float s, uint32_t bg)
{
    disc(layer, cx, cy, s * 0.28f, C_MOON);
    disc(layer, cx + s * 0.14f, cy - s * 0.10f, s * 0.24f, bg);  // bite out of it: a crescent
}

static void cloud(lv_layer_t *layer, float cx, float cy, float s, uint32_t color)
{
    disc(layer, cx - s * 0.17f, cy + s * 0.02f, s * 0.16f, color);
    disc(layer, cx + s * 0.03f, cy - s * 0.07f, s * 0.22f, color);
    disc(layer, cx + s * 0.22f, cy + s * 0.04f, s * 0.15f, color);
    box(layer, cx - s * 0.34f, cy + s * 0.02f, cx + s * 0.38f, cy + s * 0.19f, color, LV_OPA_COVER,
        (int32_t)(s * 0.085f));
}

static void draw_icon(lv_layer_t *layer, icon_t ic, bool day, float cx, float cy, float s, uint32_t bg)
{
    float w = fmaxf(2.0f, s * 0.055f);
    switch (ic) {
    case IC_SUN:
        if (day) {
            sun(layer, cx, cy, s);
        } else {
            moon(layer, cx, cy, s, bg);
        }
        break;
    case IC_PARTLY:
        if (day) {
            sun(layer, cx - s * 0.14f, cy - s * 0.14f, s * 0.8f);
        } else {
            moon(layer, cx - s * 0.12f, cy - s * 0.14f, s * 0.8f, bg);
        }
        cloud(layer, cx + s * 0.06f, cy + s * 0.10f, s * 0.85f, C_CLOUD);
        break;
    case IC_CLOUD:
        cloud(layer, cx + s * 0.12f, cy - s * 0.10f, s * 0.7f, C_CLOUD_DARK);
        cloud(layer, cx - s * 0.04f, cy + s * 0.06f, s * 0.9f, C_CLOUD);
        break;
    case IC_FOG:
        cloud(layer, cx, cy - s * 0.12f, s * 0.85f, C_CLOUD_DARK);
        for (int i = 0; i < 3; i++) {
            float y = cy + s * (0.16f + 0.11f * (float)i);
            float off = (i % 2) ? s * 0.06f : 0.0f;
            line(layer, cx - s * 0.34f + off, y, cx + s * 0.34f + off, y, w, C_CLOUD);
        }
        break;
    case IC_DRIZZLE:
    case IC_RAIN:
    case IC_THUNDER: {
        cloud(layer, cx, cy - s * 0.12f, s * 0.9f, ic == IC_DRIZZLE ? C_CLOUD : C_CLOUD_DARK);
        float len = ic == IC_DRIZZLE ? 0.08f : 0.16f;
        for (int i = 0; i < 3; i++) {
            if (ic == IC_THUNDER && i == 1) {
                continue;  // room for the bolt
            }
            float x = cx + s * (-0.2f + 0.2f * (float)i);
            float y = cy + s * 0.18f;
            line(layer, x, y, x - s * len * 0.4f, y + s * len, w, C_RAIN);
            if (ic == IC_DRIZZLE) {
                line(layer, x - s * 0.08f, y + s * 0.16f, x - s * 0.1f, y + s * 0.2f, w, C_RAIN);
            }
        }
        if (ic == IC_THUNDER) {
            lv_draw_triangle_dsc_t t;
            lv_draw_triangle_dsc_init(&t);
            t.color = lv_color_hex(C_SUN);
            t.p[0].x = cx + s * 0.05f; t.p[0].y = cy + s * 0.06f;
            t.p[1].x = cx - s * 0.12f; t.p[1].y = cy + s * 0.28f;
            t.p[2].x = cx + s * 0.02f; t.p[2].y = cy + s * 0.27f;
            lv_draw_triangle(layer, &t);
            t.p[0].x = cx + s * 0.07f; t.p[0].y = cy + s * 0.22f;
            t.p[1].x = cx - s * 0.04f; t.p[1].y = cy + s * 0.22f;
            t.p[2].x = cx - s * 0.08f; t.p[2].y = cy + s * 0.46f;
            lv_draw_triangle(layer, &t);
        }
        break;
    }
    case IC_SNOW:
        cloud(layer, cx, cy - s * 0.12f, s * 0.9f, C_CLOUD);
        for (int i = 0; i < 5; i++) {
            float x = cx + s * (-0.22f + 0.11f * (float)i);
            float y = cy + s * ((i % 2) ? 0.33f : 0.22f);
            disc(layer, x, y, fmaxf(1.5f, s * 0.04f), C_SNOW);
        }
        break;
    }
}

// --- forecast lookups

static int hour_index(time_t now)
{
    for (int i = 0; i < s_w.n_hours; i++) {
        if (s_w.hours[i].t + 3600 > now) {
            return i;
        }
    }
    return -1;
}

static int today_index(time_t now)
{
    for (int i = 0; i < s_w.n_days; i++) {
        if (now < s_w.days[i].t + 86400) {
            return i;
        }
    }
    return -1;
}

static void draw_graph(lv_layer_t *layer, time_t now)
{
    int i0 = hour_index(now);
    if (i0 < 0) {
        return;
    }
    int n = LV_MIN(GRAPH_HOURS + 1, s_w.n_hours - i0);
    if (n < 2) {
        return;
    }
    const weather_hour_t *h = &s_w.hours[i0];
    const float dx = (float)(GX1 - GX0) / GRAPH_HOURS;

    // Night hours shaded, rain chance as bars
    for (int k = 0; k < n - 1;) {  // one box per run of night hours (overlaps would show)
        int end = k;
        while (end < n - 1 && !h[end].is_day) {
            end++;
        }
        if (end > k) {
            box(layer, GX0 + dx * (float)k, BAND_Y0, GX0 + dx * (float)end, BAND_Y1, 0x000000, 70, 0);
        }
        k = end > k ? end : k + 1;
    }
    for (int k = 0; k < n - 1; k++) {
        float x = GX0 + dx * (float)k;
        if (h[k].precip_pct != WEATHER_PCT_UNKNOWN && h[k].precip_pct > 0) {
            float bh = RAIN_H * (float)h[k].precip_pct / 100.0f;
            box(layer, x + 2, BAND_Y1 - 22 - bh, x + dx - 1, BAND_Y1 - 22, C_RAIN, 140, 2);
        }
    }

    float lo = 1e9f, hi = -1e9f;
    for (int k = 0; k < n; k++) {
        float t = (float)disp_temp(h[k].temp_c);
        lo = fminf(lo, t);
        hi = fmaxf(hi, t);
    }
    if (hi - lo < 6.0f) {  // don't turn a flat day into a rollercoaster
        float mid = (hi + lo) / 2.0f;
        lo = mid - 3.0f;
        hi = mid + 3.0f;
    }
    float ys[GRAPH_HOURS + 1];
    for (int k = 0; k < n; k++) {
        ys[k] = GY1 - ((float)disp_temp(h[k].temp_c) - lo) / (hi - lo) * (GY1 - GY0);
    }
    for (int k = 0; k + 1 < n; k++) {
        line(layer, GX0 + dx * (float)k, ys[k], GX0 + dx * (float)(k + 1), ys[k + 1], 3, C_CURVE);
    }

    for (int k = 0; k < n; k += 6) {
        float x = GX0 + dx * (float)k;
        disc(layer, x, ys[k], 4, C_CURVE);
        char buf[16];
        snprintf(buf, sizeof buf, "%d\xC2\xB0", disp_temp(h[k].temp_c));
        text(layer, buf, &lv_font_montserrat_14, C_TEXT, (int32_t)x, (int32_t)ys[k] - 22);
        if (k == 0) {
            snprintf(buf, sizeof buf, "Now");
        } else {
            struct tm lt;
            localtime_r(&h[k].t, &lt);
            snprintf(buf, sizeof buf, "%02d:00", lt.tm_hour);
        }
        text(layer, buf, &lv_font_montserrat_14, C_DIM, (int32_t)x, BAND_Y1 - 18);
    }
}

static void draw_days(lv_layer_t *layer, time_t now, uint32_t bg)
{
    static const char *const DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    int d0 = today_index(now);
    if (d0 < 0) {
        return;
    }
    d0++;  // today is in the header
    int n = LV_MIN(4, s_w.n_days - d0);
    for (int i = 0; i < n; i++) {
        const weather_day_t *d = &s_w.days[d0 + i];
        int32_t cx = FACE_CX + (int32_t)(((float)i - (float)(n - 1) / 2.0f) * DAY_DX);
        time_t noon = d->t + 12 * 3600;
        struct tm lt;
        localtime_r(&noon, &lt);
        text(layer, DAYS[lt.tm_wday], &lv_font_montserrat_20, C_TEXT, cx, DAY_Y);
        draw_icon(layer, icon_for(d->code), true, (float)cx, DAY_Y + 46, 44, bg);
        char buf[24];
        snprintf(buf, sizeof buf, "%d\xC2\xB0 %d\xC2\xB0", disp_temp(d->hi_c), disp_temp(d->lo_c));
        text(layer, buf, &lv_font_montserrat_14, C_DIM, cx, DAY_Y + 72);
    }
}

static void draw_cb(lv_event_t *e)
{
    if (!s_have) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    time_t now = s_now;
    uint32_t bg = background_for(s_w.code, s_w.is_day);
    draw_icon(layer, icon_for(s_w.code), s_w.is_day, ICON_CX, ICON_CY, ICON_SIZE, bg);
    draw_graph(layer, now);
    draw_days(layer, now, bg);
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

// Labels and background from s_w (and the status/age note).
static void refresh(time_t now)
{
    if (!s_canvas) {
        return;
    }
    char note[48] = "";
    if (!s_has_location) {
        snprintf(note, sizeof note, "Set a location on\nthe settings page");
    } else if (s_status[0]) {
        snprintf(note, sizeof note, "%s", s_status);
    } else if (!s_have) {
        snprintf(note, sizeof note, "Loading forecast...");
    } else if (now - s_w.fetched > 3 * 3600) {
        snprintf(note, sizeof note, "Updated %d h ago", (int)((now - s_w.fetched) / 3600));
    }
    lv_label_set_text(s_note, note);
    lv_obj_align(s_note, s_have ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_CENTER, 0, s_have ? -22 : 0);

    bool show = s_have;
    lv_obj_t *const parts[] = {s_temp, s_cond, s_hilo};
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        if (show) {
            lv_obj_remove_flag(parts[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(parts[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (!show) {
        lv_obj_set_style_bg_color(s_canvas, lv_color_hex(0x0F151D), 0);
        return;
    }
    lv_obj_set_style_bg_color(s_canvas, lv_color_hex(background_for(s_w.code, s_w.is_day)), 0);
    lv_label_set_text_fmt(s_temp, "%d\xC2\xB0", disp_temp(s_w.temp_c));
    lv_label_set_text(s_cond, describe(s_w.code, s_w.is_day));
    int d = today_index(now);
    if (d >= 0) {
        lv_label_set_text_fmt(s_hilo, "H %d\xC2\xB0  L %d\xC2\xB0", disp_temp(s_w.days[d].hi_c),
                              disp_temp(s_w.days[d].lo_c));
    } else {
        lv_label_set_text(s_hilo, "");
    }
    lv_obj_invalidate(s_canvas);
}

void weather_set(const weather_t *w)
{
    s_w = *w;
    s_have = true;
    s_status[0] = '\0';
    refresh(s_now);
}

void weather_set_status(const char *msg)
{
    snprintf(s_status, sizeof s_status, "%s", msg ? msg : "");
    refresh(s_now);
}

static void create(lv_obj_t *screen)
{
    s_min = -1;

    s_canvas = lv_obj_create(screen);
    lv_obj_remove_style_all(s_canvas);
    lv_obj_set_size(s_canvas, FACE_SIZE, FACE_SIZE);
    lv_obj_set_style_bg_opa(s_canvas, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_canvas, draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);

    s_time = label(screen, &lv_font_montserrat_28, C_TEXT);
    lv_obj_align(s_time, LV_ALIGN_TOP_MID, 0, 26);

    s_temp = label(screen, &lv_font_montserrat_48, C_TEXT);
    lv_obj_set_style_transform_scale(s_temp, 360, 0);  // 256 = 1x
    lv_obj_set_style_transform_pivot_x(s_temp, 0, 0);
    lv_obj_set_style_transform_pivot_y(s_temp, 0, 0);
    lv_obj_set_pos(s_temp, 226, 74);

    s_cond = label(screen, &lv_font_montserrat_20, C_TEXT);
    lv_obj_set_pos(s_cond, 230, 152);

    s_hilo = label(screen, &lv_font_montserrat_20, C_DIM);
    lv_obj_set_pos(s_hilo, 230, 178);

    s_note = label(screen, &lv_font_montserrat_14, C_DIM);
    lv_obj_set_style_text_align(s_note, LV_TEXT_ALIGN_CENTER, 0);

    s_active = true;
}

static void update(const struct tm *now, int millis)
{
    (void)millis;
    if (now->tm_min == s_min) {
        return;
    }
    s_min = now->tm_min;
    struct tm copy = *now;
    s_now = mktime(&copy);
    lv_label_set_text_fmt(s_time, "%02d:%02d", now->tm_hour, now->tm_min);
    // The curve starts at the current hour and the age note counts hours: redraw each minute.
    refresh(s_now);
}

static void destroy(void)
{
    s_active = false;
    s_canvas = s_time = s_temp = s_cond = s_hilo = s_note = NULL;
}

const clock_face_t face_weather = {
    .name = "weather",
    .title = "Weather forecast",
    .period_ms = 1000,
    .create = create,
    .update = update,
    .destroy = destroy,
};
