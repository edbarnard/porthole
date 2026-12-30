// Solar dial (analog): a 24-hour dial with noon at the top and midnight at the bottom.
//
// The whole dial is today's sky, by time of day: each direction takes the colour of the sky
// at that hour, so the day is a wedge (blue at noon, gold towards sunrise and sunset) and
// civil, nautical and astronomical twilight and night are darker wedges below it, with lines
// from the rim to the center at sunrise, sunset and each twilight. The sun travels round a
// circular path, bright while it is up and faint below the horizon, with dots at those same
// moments and at solar noon. A translucent sub-dial sits opposite the sun and counts down to
// the next sunrise or sunset. It has hour, minute and second hands, or, with the digital
// option from the settings page, the time in figures (24- or 12-hour) inside a ring of 60
// second ticks that fill as the minute goes by.
//
// The sky only changes with the date: it is drawn pixel by pixel into a buffer when the face
// opens and once a day. The rest is vector drawing on top, once a minute. Uses the location
// from the settings page, like the digital solar face.
#include "../clock_face.h"
#include "clock_ui.h"
#include "../solar.h"

#include <stdio.h>
#include <string.h>

#define R_DISC 240
#define R_RING 182     // the numeral ring: from here out
#define R_NUM 202
#define R_PATH 148     // the sun's path
#define R_SUB 72       // sub-dial with hands
#define R_SUB_DIGITAL 90  // the digital one, larger to fit the figures
#define SUB_SHIFT 26   // how far the sub-dial moves away from the sun

#define C_NUM 0xD6DDF0
#define C_TICK 0x9AA6C8
#define C_PATH_UP 0xF4E38C
#define C_PATH_DOWN 0x8A93B8
#define C_DOT 0xD9DFF2
#define C_SUN 0xFFE07A
#define C_HAND 0xFFFFFF
#define C_COUNT 0xFFD84D
#define C_TEXT 0xF4F1EA
#define C_NIGHT_FAR 0x0C1030
#define C_CIVIL 0x3E4C92
#define C_NAUTICAL 0x2F3B7C
#define C_ASTRO 0x243066
#define C_NIGHT 0x1A2352

#define ANG_N 1440     // sky colours around the dial: one per minute of the day

static lv_obj_t *s_sky;      // canvas with the sky
static lv_obj_t *s_overlay;  // everything drawn on top
static lv_draw_buf_t *s_buf;
static solar_day_t s_day;
static time_t s_now;
static struct tm s_tm;
static int s_minute = -1;
static bool s_sky_drawn;
static char s_count[24];
static char s_time[8];
static const char *s_ampm = "";  // "AM"/"PM" for the 12-hour digital sub-dial
static clock_ui_solar_center_t s_center;
static lv_area_t s_sub_area;  // screen area of the sub-dial, redrawn each second

// Point at a day fraction (0 = midnight, at the bottom) and radius, relative to `o`.
static lv_point_precise_t at(const lv_area_t *o, float frac, float r)
{
    return face_polar(o, frac + 0.5f, r);
}

// LVGL arc angle (0 = 3 o'clock, clockwise) for a day fraction.
static float arc_deg(float frac) { return 90.0f + frac * 360.0f; }

// The sky at a sun height: graded through the day, one colour per twilight phase.
static lv_color_t sky_at(float elev)
{
    if (elev >= SOLAR_SUNRISE_DEG) {
        return solar_sky_color(elev < 0 ? 0 : elev);
    }
    if (elev >= SOLAR_CIVIL_DEG) return lv_color_hex(C_CIVIL);
    if (elev >= SOLAR_NAUTICAL_DEG) return lv_color_hex(C_NAUTICAL);
    if (elev >= SOLAR_ASTRO_DEG) return lv_color_hex(C_ASTRO);
    return lv_color_hex(C_NIGHT);
}

// atan2 to about 0.3 degrees, much faster than atan2f (the sky needs 180 000 of them).
static float fast_atan2(float y, float x)
{
    float ax = fabsf(x), ay = fabsf(y);
    if (ax < 1e-6f && ay < 1e-6f) {
        return 0;
    }
    float a = ax < ay ? ax / ay : ay / ax;
    float s2 = a * a;
    float r = ((-0.0464964749f * s2 + 0.15931422f) * s2 - 0.327622764f) * s2 * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    return y < 0 ? -r : r;
}

// 4x4 ordered dither: smooth gradients without RGB565 banding.
static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// The sky: each pixel takes the colour of the sky at the time of day its direction stands
// for, so phases are wedges meeting at the center.
static void render_sky(void)
{
    if (!s_buf || s_day.count < 2) {
        return;
    }
    static lv_color_t lut[ANG_N], lut_ring[ANG_N];
    for (int k = 0; k < ANG_N; k++) {
        float i = (float)k / ANG_N * (s_day.count - 1);
        int j = (int)i;
        float e = j + 1 < s_day.count ? s_day.elev[j] + (s_day.elev[j + 1] - s_day.elev[j]) * (i - j) : s_day.elev[j];
        lut[k] = sky_at(e);
        lut_ring[k] = lv_color_mix(lv_color_black(), lut[k], 70);  // ring a little darker
    }

    uint16_t *px = (uint16_t *)s_buf->data;
    uint32_t stride = s_buf->header.stride / 2;
    const int r2_disc = R_DISC * R_DISC, r2_ring = R_RING * R_RING;
    const float to_k = ANG_N / (2 * (float)M_PI);
    for (int y = 0; y < FACE_SIZE; y++) {
        int dy = y - FACE_CY;
        uint16_t *row = px + y * stride;
        for (int x = 0; x < FACE_SIZE; x++) {
            int dx = x - FACE_CX;
            int r2 = dx * dx + dy * dy;
            if (r2 >= r2_disc) {
                row[x] = 0;
                continue;
            }
            // Clockwise from midnight at the bottom (see at()).
            float ang = fast_atan2((float)-dx, (float)dy);  // at(): dx = -sin, dy = cos of the day angle
            int k = (int)((ang < 0 ? ang + 2 * (float)M_PI : ang) * to_k);
            k = k < 0 ? 0 : (k >= ANG_N ? ANG_N - 1 : k);
            lv_color_t c = r2 >= r2_ring ? lut_ring[k] : lut[k];
            int t = BAYER[y & 3][x & 3];
            int r = c.red + (t >> 1), g = c.green + (t >> 2), b = c.blue + (t >> 1);
            r = r > 255 ? 255 : r;
            g = g > 255 ? 255 : g;
            b = b > 255 ? 255 : b;
            row[x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
    lv_obj_invalidate(s_sky);
}

static void disc(lv_layer_t *layer, lv_point_precise_t c, float r, uint32_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opa;
    lv_area_t a = {(int32_t)(c.x - r), (int32_t)(c.y - r), (int32_t)(c.x + r), (int32_t)(c.y + r)};
    lv_draw_rect(layer, &d, &a);
}

static void ring(lv_layer_t *layer, lv_point_precise_t c, float r, int w, uint32_t fill, uint32_t border)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_color_hex(fill);
    d.border_color = lv_color_hex(border);
    d.border_width = w;
    lv_area_t a = {(int32_t)(c.x - r), (int32_t)(c.y - r), (int32_t)(c.x + r), (int32_t)(c.y + r)};
    lv_draw_rect(layer, &d, &a);
}

static void text_at(lv_layer_t *layer, const char *s, lv_point_precise_t c, const lv_font_t *font, uint32_t color)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = s;
    d.font = font;
    d.color = lv_color_hex(color);
    d.align = LV_TEXT_ALIGN_CENTER;
    int32_t h = lv_font_get_line_height(font);
    lv_area_t a = {(int32_t)c.x - 90, (int32_t)c.y - h / 2, (int32_t)c.x + 90, (int32_t)c.y + h / 2};
    lv_draw_label(layer, &d, &a);
}

static void event_dot(lv_layer_t *layer, const lv_area_t *o, time_t t, float r, uint32_t color)
{
    if (t) {
        disc(layer, at(o, solar_day_fraction(&s_day, t), R_PATH), r, color, LV_OPA_COVER);
    }
}

// Sub-dial with hour, minute and second hands, and the countdown below the center.
static void draw_sub_hands(lv_layer_t *layer, const lv_area_t *so, lv_point_precise_t sc, lv_draw_line_dsc_t *l)
{
    for (int k = 0; k < 12; k++) {
        bool major = k % 3 == 0;
        l->color = lv_color_hex(C_HAND);
        l->opa = major ? LV_OPA_COVER : LV_OPA_70;
        l->width = major ? 3 : 2;
        l->p1 = face_polar(so, k / 12.0f, major ? R_SUB - 15 : R_SUB - 10);
        l->p2 = face_polar(so, k / 12.0f, R_SUB - 4);
        lv_draw_line(layer, l);
    }
    l->opa = LV_OPA_COVER;
    text_at(layer, s_count, (lv_point_precise_t){sc.x, sc.y + 30}, &lv_font_montserrat_14, C_COUNT);
    float minute = s_tm.tm_min + s_tm.tm_sec / 60.0f;
    float hour = (s_tm.tm_hour % 12) + minute / 60.0f;
    l->color = lv_color_hex(C_HAND);
    l->width = 7;
    l->p1 = sc;
    l->p2 = face_polar(so, hour / 12.0f, R_SUB - 32);
    lv_draw_line(layer, l);
    l->width = 5;
    l->p2 = face_polar(so, minute / 60.0f, R_SUB - 12);
    lv_draw_line(layer, l);
    l->color = lv_color_hex(C_COUNT);
    l->width = 2;
    l->p1 = face_polar(so, s_tm.tm_sec / 60.0f + 0.5f, 14);
    l->p2 = face_polar(so, s_tm.tm_sec / 60.0f, R_SUB - 6);
    lv_draw_line(layer, l);
    disc(layer, sc, 5, C_HAND, LV_OPA_COVER);
    disc(layer, sc, 2, C_COUNT, LV_OPA_COVER);
}

// Digital sub-dial: the time in figures, the countdown below, and 60 second ticks round the
// edge, bright up to the current second and faint after it.
static void draw_sub_digital(lv_layer_t *layer, const lv_area_t *so, lv_point_precise_t sc, lv_draw_line_dsc_t *l)
{
    l->color = lv_color_hex(C_HAND);
    for (int k = 0; k < 60; k++) {
        bool major = k % 5 == 0;
        l->opa = k <= s_tm.tm_sec ? LV_OPA_COVER : LV_OPA_30;
        l->width = major ? 3 : 2;
        l->p1 = face_polar(so, k / 60.0f, R_SUB_DIGITAL - (major ? 14 : 11));
        l->p2 = face_polar(so, k / 60.0f, R_SUB_DIGITAL - 4);
        lv_draw_line(layer, l);
    }
    l->opa = LV_OPA_COVER;
    text_at(layer, s_time, (lv_point_precise_t){sc.x, sc.y - 2}, &lv_font_montserrat_48, C_HAND);
    if (s_center == CLOCK_UI_SOLAR_DIGITAL_12) {
        text_at(layer, s_ampm, (lv_point_precise_t){sc.x, sc.y - 38}, &lv_font_montserrat_14, C_HAND);
    }
    text_at(layer, s_count, (lv_point_precise_t){sc.x, sc.y + 36}, &lv_font_montserrat_14, C_COUNT);
}

static void format_time(void)
{
    int h = s_tm.tm_hour % 24, m = s_tm.tm_min % 60;
    if (s_center == CLOCK_UI_SOLAR_DIGITAL_12) {
        snprintf(s_time, sizeof(s_time), "%d:%02d", h % 12 ? h % 12 : 12, m);
        s_ampm = h < 12 ? "AM" : "PM";
    } else {
        snprintf(s_time, sizeof(s_time), "%02d:%02d", h, m);
    }
}

void clock_ui_set_solar_dial_center(clock_ui_solar_center_t center)
{
    s_center = center;
    format_time();
    if (s_overlay) {
        lv_obj_invalidate(s_overlay);
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(s_overlay, &o);
    lv_point_precise_t c = {o.x1 + FACE_CX, o.y1 + FACE_CY};

    // Numeral ring: hour ticks on its inner edge, numerals every two hours.
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.round_start = l.round_end = 1;
    for (int h = 0; h < 24; h++) {
        l.color = lv_color_hex(C_TICK);
        l.width = h % 2 ? 1 : 2;
        l.p1 = at(&o, h / 24.0f, R_RING);
        l.p2 = at(&o, h / 24.0f, R_RING + (h % 2 ? 5 : 8));
        lv_draw_line(layer, &l);
    }
    for (int h = 2; h <= 24; h += 2) {
        char num[4];
        snprintf(num, sizeof(num), "%02d", h);
        text_at(layer, num, at(&o, (h % 24) / 24.0f, R_NUM), &lv_font_montserrat_20, C_NUM);
    }

    // Sunrise, sunset and the twilights: lines from the rim to the center.
    const time_t moments[] = {s_day.astro_dawn, s_day.nautical_dawn, s_day.civil_dawn, s_day.rise,
                              s_day.set, s_day.civil_dusk, s_day.nautical_dusk, s_day.astro_dusk};
    for (int k = 0; k < 8; k++) {
        if (!moments[k]) {
            continue;
        }
        bool horizon = k == 3 || k == 4;
        float mf = solar_day_fraction(&s_day, moments[k]);
        l.color = lv_color_hex(horizon ? C_PATH_UP : C_DOT);
        l.opa = horizon ? LV_OPA_50 : LV_OPA_30;
        l.width = horizon ? 2 : 1;
        l.p1 = c;
        l.p2 = at(&o, mf, R_DISC);
        lv_draw_line(layer, &l);
    }
    l.opa = LV_OPA_COVER;

    // The sun's path: bright where the sun is up, faint where it is down.
    lv_draw_arc_dsc_t a;
    lv_draw_arc_dsc_init(&a);
    a.center.x = (int32_t)c.x;
    a.center.y = (int32_t)c.y;
    a.radius = R_PATH + 1;
    int n = s_day.count, start = 0;
    for (int i = 1; i <= n; i++) {
        bool up = s_day.elev[start] >= SOLAR_SUNRISE_DEG;
        if (i < n && (s_day.elev[i] >= SOLAR_SUNRISE_DEG) == up) {
            continue;
        }
        float f0 = (float)start / (n - 1), f1 = (float)(i == n ? n - 1 : i) / (n - 1);
        a.color = lv_color_hex(up ? C_PATH_UP : C_PATH_DOWN);
        a.width = up ? 3 : 2;
        a.opa = up ? LV_OPA_COVER : LV_OPA_60;
        a.start_angle = arc_deg(f0);
        a.end_angle = arc_deg(f1);
        lv_draw_arc(layer, &a);
        start = i;
    }
    event_dot(layer, &o, s_day.astro_dawn, 3, C_DOT);
    event_dot(layer, &o, s_day.nautical_dawn, 3, C_DOT);
    event_dot(layer, &o, s_day.civil_dawn, 3, C_DOT);
    event_dot(layer, &o, s_day.rise, 4.5f, C_PATH_UP);
    event_dot(layer, &o, s_day.noon, 3, C_PATH_UP);
    event_dot(layer, &o, s_day.set, 4.5f, C_PATH_UP);
    event_dot(layer, &o, s_day.civil_dusk, 3, C_DOT);
    event_dot(layer, &o, s_day.nautical_dusk, 3, C_DOT);
    event_dot(layer, &o, s_day.astro_dusk, 3, C_DOT);

    // Sub-dial, shifted away from the sun.
    float f = solar_day_fraction(&s_day, s_now);
    lv_point_precise_t sun = at(&o, f, R_PATH);
    float ux = (sun.x - c.x) / R_PATH, uy = (sun.y - c.y) / R_PATH;
    lv_area_t so = {(int32_t)(o.x1 - ux * SUB_SHIFT), (int32_t)(o.y1 - uy * SUB_SHIFT), 0, 0};
    lv_point_precise_t sc = {so.x1 + FACE_CX, so.y1 + FACE_CY};
    int r = s_center != CLOCK_UI_SOLAR_HANDS ? R_SUB_DIGITAL : R_SUB;
    disc(layer, sc, r, 0xFFFFFF, LV_OPA_20);
    s_sub_area = (lv_area_t){(int32_t)sc.x - r - 2, (int32_t)sc.y - r - 2,
                             (int32_t)sc.x + r + 2, (int32_t)sc.y + r + 2};
    if (s_center != CLOCK_UI_SOLAR_HANDS) {
        draw_sub_digital(layer, &so, sc, &l);
    } else {
        draw_sub_hands(layer, &so, sc, &l);
    }

    // The sun: a glowing disc by day, a dark disc with a light rim once it has set.
    if (solar_elevation_at(&s_day, s_now) >= SOLAR_SUNRISE_DEG) {
        disc(layer, sun, 27, C_SUN, LV_OPA_20);
        disc(layer, sun, 21, C_SUN, LV_OPA_40);
        disc(layer, sun, 15, C_SUN, LV_OPA_COVER);
    } else {
        ring(layer, sun, 14, 3, C_NIGHT_FAR, 0xFFFFFF);
    }
}

// The next sunrise or sunset after now (today's, or tomorrow's estimated a day on).
static void next_event(const char **what, time_t *when)
{
    *what = NULL;
    *when = 0;
    if (s_day.rise && s_now < s_day.rise) {
        *what = "SUNRISE";
        *when = s_day.rise;
    } else if (s_day.set && s_now < s_day.set) {
        *what = "SUNSET";
        *when = s_day.set;
    } else if (s_day.rise) {
        *what = "SUNRISE";
        *when = s_day.rise + 86400;  // close enough for tomorrow's
    }
}

static void create(lv_obj_t *screen)
{
    s_minute = -1;
    s_sky_drawn = false;
    s_count[0] = '\0';
    memset(&s_day, 0, sizeof(s_day));
    if (!s_buf) {  // kept between visits: re-allocating 450 KB each time would fragment PSRAM
        s_buf = lv_draw_buf_create(FACE_SIZE, FACE_SIZE, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    }
    s_sky = lv_canvas_create(screen);
    if (s_buf) {
        lv_canvas_set_draw_buf(s_sky, s_buf);
    }
    lv_obj_center(s_sky);

    s_overlay = lv_obj_create(screen);
    lv_obj_remove_style_all(s_overlay);
    lv_obj_set_size(s_overlay, FACE_SIZE, FACE_SIZE);
    lv_obj_center(s_overlay);
    lv_obj_add_event_cb(s_overlay, draw_cb, LV_EVENT_DRAW_MAIN, NULL);

}

static void update(const struct tm *now, int millis)
{
    (void)millis;
    s_tm = *now;
    struct tm copy = *now;
    s_now = mktime(&copy);
    bool new_day = solar_day_update(&s_day, s_now);
    if (now->tm_min == s_minute && !new_day) {
        lv_obj_invalidate_area(s_overlay, &s_sub_area);  // just the second hand moving
        return;
    }
    s_minute = now->tm_min;
    format_time();

    const char *what;
    time_t when;
    next_event(&what, &when);
    if (what) {
        long mins = (long)(difftime(when, s_now) / 60);
        snprintf(s_count, sizeof(s_count), "in %ld:%02ld", mins / 60, mins % 60);
    } else {
        s_count[0] = '\0';
    }

    if (new_day || !s_sky_drawn) {
        render_sky();
        s_sky_drawn = true;
    }
    lv_obj_invalidate(s_overlay);
}

static void destroy(void)
{
    s_sky = s_overlay = NULL;  // the buffer stays for next time
}

const clock_face_t face_solar_dial = {
    .name = "solar_dial",
    .title = "Solar dial",
    .period_ms = 1000,
    .create = create,
    .update = update,
    .destroy = destroy,
};
