// Solar (digital): the sun's height through today, as a curve across the face.
//
// The horizontal line is the horizon; the curve rises above it from sunrise to sunset and
// sinks below it at night, past dashed lines at the twilight depths (6°, 12°, 18° below).
// The sun rides the curve at the current time, and the sky behind the face takes the
// colour of the sun's height: deep blue at night, violet and rose through twilight, gold
// near the horizon, blue by day. Time and date on top; the phase of the day, sunrise and
// sunset, and the day's length below.
//
// Uses the location from the settings page (as the radar does); without one the sun times
// are a rough guess from the time zone, and the face says so.
#include "../clock_face.h"
#include "../solar.h"

#include <stdio.h>
#include <string.h>

#define HORIZON_Y 292
#define PX_PER_DEG 2.0f   // below the horizon, and above it unless the sun climbs too high
#define MAX_RISE_PX 128   // the curve's highest point stays under the date
#define X0 36
#define X1 444

#define C_CURVE_DAY 0xFFE3A6
#define C_CURVE_NIGHT 0x56607E
#define C_TWILIGHT 0x3A4060
#define C_HORIZON 0xB9C2D8
#define C_SUN 0xFFD15C
#define C_MOON 0xA7B0CC
#define C_TEXT 0xF4F1EA
#define C_DIM 0xA9AEBF

static lv_obj_t *s_canvas;
static lv_obj_t *s_time, *s_date, *s_phase, *s_rise, *s_length;
static solar_day_t s_day;
static time_t s_now;
static int s_minute = -1;

static float x_at(float frac) { return X0 + frac * (X1 - X0); }
static float y_at(float elev)
{
    float up = PX_PER_DEG;
    if (s_day.max_elev * up > MAX_RISE_PX) {
        up = MAX_RISE_PX / s_day.max_elev;  // near the tropics the noon sun is almost overhead
    }
    return HORIZON_Y - elev * (elev > 0 ? up : PX_PER_DEG);
}

static void disc(lv_layer_t *layer, float cx, float cy, float r, uint32_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opa;
    lv_area_t a = {(int32_t)(cx - r), (int32_t)(cy - r), (int32_t)(cx + r), (int32_t)(cy + r)};
    lv_draw_rect(layer, &d, &a);
}

static void ring(lv_layer_t *layer, float cx, float cy, float r, float w, uint32_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = LV_OPA_TRANSP;
    d.border_color = lv_color_hex(color);
    d.border_width = (int32_t)w;
    d.border_opa = LV_OPA_COVER;
    lv_area_t a = {(int32_t)(cx - r), (int32_t)(cy - r), (int32_t)(cx + r), (int32_t)(cy + r)};
    lv_draw_rect(layer, &d, &a);
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(s_canvas, &o);
    float elev_now = solar_elevation_at(&s_day, s_now);

    // Sky above the horizon: the colour of the sun's height, lighter towards the horizon.
    lv_color_t sky = solar_sky_color(elev_now);
    lv_color_t glow = solar_sky_color(elev_now > 0 ? elev_now * 0.4f : elev_now + 4.0f);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = sky;
    r.bg_grad.dir = LV_GRAD_DIR_VER;
    r.bg_grad.stops_count = 2;
    r.bg_grad.stops[0].color = lv_color_mix(sky, lv_color_black(), 200);
    r.bg_grad.stops[0].opa = LV_OPA_COVER;
    r.bg_grad.stops[0].frac = 0;
    r.bg_grad.stops[1].color = glow;
    r.bg_grad.stops[1].opa = LV_OPA_COVER;
    r.bg_grad.stops[1].frac = 255;
    lv_area_t sky_a = {o.x1, o.y1, o.x2, o.y1 + HORIZON_Y};
    lv_draw_rect(layer, &r, &sky_a);

    // Ground: the same sky, much darker.
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_mix(sky, lv_color_hex(0x05060A), 40);
    lv_area_t ground = {o.x1, o.y1 + HORIZON_Y + 1, o.x2, o.y2};
    lv_draw_rect(layer, &r, &ground);

    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);

    // Twilight depths, dashed.
    l.color = lv_color_hex(C_TWILIGHT);
    l.width = 1;
    l.dash_width = 6;
    l.dash_gap = 6;
    const float depths[] = {SOLAR_CIVIL_DEG, SOLAR_NAUTICAL_DEG, SOLAR_ASTRO_DEG};
    for (int i = 0; i < 3; i++) {
        float y = o.y1 + y_at(depths[i]);
        l.p1 = (lv_point_precise_t){o.x1 + X0, y};
        l.p2 = (lv_point_precise_t){o.x1 + X1, y};
        lv_draw_line(layer, &l);
    }
    l.dash_width = l.dash_gap = 0;

    // Horizon, with ticks every 3 hours (taller at 6, 12 and 18).
    l.color = lv_color_hex(C_HORIZON);
    l.width = 2;
    l.p1 = (lv_point_precise_t){o.x1, o.y1 + HORIZON_Y};
    l.p2 = (lv_point_precise_t){o.x2, o.y1 + HORIZON_Y};
    lv_draw_line(layer, &l);
    for (int h = 0; h <= 24; h += 3) {
        float x = o.x1 + x_at(h / 24.0f);
        float len = (h % 6 == 0) ? 7 : 4;
        l.p1 = (lv_point_precise_t){x, o.y1 + HORIZON_Y - len};
        l.p2 = (lv_point_precise_t){x, o.y1 + HORIZON_Y + len};
        lv_draw_line(layer, &l);
    }

    // The day's curve: bright above the horizon, dim below.
    l.width = 3;
    l.round_start = l.round_end = 1;
    for (int i = 1; i < s_day.count; i++) {
        float f0 = (float)(i - 1) / (s_day.count - 1), f1 = (float)i / (s_day.count - 1);
        float e0 = s_day.elev[i - 1], e1 = s_day.elev[i];
        bool up = (e0 + e1) * 0.5f >= SOLAR_SUNRISE_DEG;
        l.color = lv_color_hex(up ? C_CURVE_DAY : C_CURVE_NIGHT);
        l.p1 = (lv_point_precise_t){o.x1 + x_at(f0), o.y1 + y_at(e0)};
        l.p2 = (lv_point_precise_t){o.x1 + x_at(f1), o.y1 + y_at(e1)};
        lv_draw_line(layer, &l);
    }

    // The sun now, on the curve: a glowing disc by day, a pale ring once it has set.
    float sx = o.x1 + x_at(solar_day_fraction(&s_day, s_now));
    float sy = o.y1 + y_at(elev_now);
    l.width = 1;
    l.color = lv_color_hex(elev_now >= SOLAR_SUNRISE_DEG ? C_SUN : C_MOON);
    l.opa = LV_OPA_40;
    l.p1 = (lv_point_precise_t){sx, sy};
    l.p2 = (lv_point_precise_t){sx, o.y1 + HORIZON_Y};
    lv_draw_line(layer, &l);
    if (elev_now >= SOLAR_SUNRISE_DEG) {
        disc(layer, sx, sy, 26, C_SUN, LV_OPA_20);
        disc(layer, sx, sy, 19, C_SUN, LV_OPA_40);
        disc(layer, sx, sy, 13, C_SUN, LV_OPA_COVER);
    } else {
        ring(layer, sx, sy, 11, 3, C_MOON);
    }
}

static void fmt_hm(char *out, size_t len, time_t t)
{
    if (!t) {
        snprintf(out, len, "--:--");
        return;
    }
    struct tm lt;
    localtime_r(&t, &lt);
    snprintf(out, len, "%d:%02d", lt.tm_hour, lt.tm_min);
}

static void refresh_text(const struct tm *now)
{
    static const char *const DAYS[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char *const MONTHS[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    lv_label_set_text_fmt(s_time, "%d:%02d", now->tm_hour, now->tm_min);
    lv_label_set_text_fmt(s_date, "%s %d %s", DAYS[now->tm_wday], now->tm_mday, MONTHS[now->tm_mon]);

    float elev = solar_elevation_at(&s_day, s_now);
    lv_label_set_text(s_phase, solar_phase_name(elev));

    char rise[8], set[8], buf[64];
    if (!s_day.rise && !s_day.set) {
        snprintf(buf, sizeof(buf), s_day.max_elev > 0 ? "Sun up all day" : "Sun down all day");
    } else {
        fmt_hm(rise, sizeof(rise), s_day.rise);
        fmt_hm(set, sizeof(set), s_day.set);
        snprintf(buf, sizeof(buf), "Rise %s   Set %s", rise, set);
    }
    lv_label_set_text(s_rise, buf);

    if (s_day.approx) {
        lv_label_set_text(s_length, "Approximate: set location");
    } else if (s_day.rise && s_day.set) {
        long mins = (long)(difftime(s_day.set, s_day.rise) / 60);
        lv_label_set_text_fmt(s_length, "Day length %ldh %02ldm", mins / 60, mins % 60);
    } else {
        lv_label_set_text(s_length, "");
    }
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    lv_label_set_text(l, "");
    return l;
}

static void create(lv_obj_t *screen)
{
    s_minute = -1;
    memset(&s_day, 0, sizeof(s_day));
    s_canvas = lv_obj_create(screen);
    lv_obj_remove_style_all(s_canvas);
    lv_obj_set_size(s_canvas, FACE_SIZE, FACE_SIZE);
    lv_obj_center(s_canvas);
    lv_obj_add_event_cb(s_canvas, draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    s_time = label(screen, &lv_font_montserrat_48, C_TEXT, 54);
    s_date = label(screen, &lv_font_montserrat_20, C_DIM, 112);
    lv_obj_set_style_text_letter_space(s_date, 3, 0);
    s_phase = label(screen, &lv_font_montserrat_20, C_TEXT, 350);
    s_rise = label(screen, &lv_font_montserrat_14, C_DIM, 382);
    s_length = label(screen, &lv_font_montserrat_14, C_DIM, 402);
}

static void update(const struct tm *now, int millis)
{
    (void)millis;
    struct tm copy = *now;
    s_now = mktime(&copy);
    bool new_day = solar_day_update(&s_day, s_now);
    if (now->tm_min == s_minute && !new_day) {
        return;
    }
    s_minute = now->tm_min;
    refresh_text(now);
    lv_obj_invalidate(s_canvas);
}

static void destroy(void)
{
    s_canvas = s_time = s_date = s_phase = s_rise = s_length = NULL;
}

const clock_face_t face_solar = {
    .name = "solar",
    .title = "Solar",
    .period_ms = 1000,
    .create = create,
    .update = update,
    .destroy = destroy,
};
