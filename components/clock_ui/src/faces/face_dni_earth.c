// Earth time written in D'ni numerals: hour (0..23, one glyph) : minutes
// (base 25, two glyphs, e.g. 47 = 1*25 + 22). Seconds sweep around the rim.
#include "dni_common.h"

#include <stdbool.h>
#include <stdio.h>

#define GLYPH 76     // inner size of each numeral, px
#define COLON_W 40   // space between hour and minutes
#define MIN_GAP 16   // space between the two minute glyphs
#define ROW_Y (FACE_CY - 14)

enum { G_HOUR, G_MIN_HI, G_MIN_LO, G_COUNT };

static lv_obj_t *s_canvas;
static lv_obj_t *s_ring;
static lv_obj_t *s_date;
static dni_glyph_anim_t s_glyphs[G_COUNT];
static lv_point_t s_colon[2];
static bool s_started;
static int s_mday;

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    const dni_glyph_style_t *st = &DNI_STYLE_WARM;

    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.radius = LV_RADIUS_CIRCLE;
    dot.bg_color = lv_color_mix(st->color, st->bg, 200);
    for (int i = 0; i < 2; i++) {
        lv_area_t a = {s_colon[i].x - 5, s_colon[i].y - 5, s_colon[i].x + 5, s_colon[i].y + 5};
        lv_draw_rect(layer, &dot, &a);
    }
    for (int g = 0; g < G_COUNT; g++) {
        dni_anim_draw(layer, &s_glyphs[g], st);
    }
}

static void create(lv_obj_t *screen)
{
    const dni_glyph_style_t *st = &DNI_STYLE_WARM;
    s_started = false;
    s_mday = -1;

    dni_face_background(screen);
    s_ring = dni_face_ring(screen, 600);
    s_date = dni_face_label(screen, 96);
    s_canvas = dni_face_canvas(screen, draw_cb);

    lv_area_t o;
    lv_obj_get_coords(s_canvas, &o);
    int32_t ow = dni_glyph_outer_w(GLYPH, st);
    int32_t total = 3 * ow + COLON_W + MIN_GAP;
    int32_t x = o.x1 + FACE_CX - total / 2, cy = o.y1 + ROW_Y;

    lv_area_t a = dni_glyph_inner_at(x, cy, GLYPH, st);
    dni_anim_init(&s_glyphs[G_HOUR], &a, 0);
    x += ow + COLON_W;
    a = dni_glyph_inner_at(x, cy, GLYPH, st);
    dni_anim_init(&s_glyphs[G_MIN_HI], &a, 0);
    x += ow + MIN_GAP;
    a = dni_glyph_inner_at(x, cy, GLYPH, st);
    dni_anim_init(&s_glyphs[G_MIN_LO], &a, 0);

    int32_t colon_x = s_glyphs[G_HOUR].inner.x2 + (s_glyphs[G_MIN_HI].inner.x1 - s_glyphs[G_HOUR].inner.x2) / 2;
    s_colon[0] = (lv_point_t){colon_x, cy - GLYPH / 5};
    s_colon[1] = (lv_point_t){colon_x, cy + GLYPH / 5};
}

static void update(const struct tm *now, int millis)
{
    static const char *const DAYS[] = {"SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY",
                                       "THURSDAY", "FRIDAY", "SATURDAY"};
    static const char *const MONTHS[] = {"JANUARY", "FEBRUARY", "MARCH",     "APRIL",   "MAY",      "JUNE",
                                         "JULY",    "AUGUST",   "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};
    const dni_glyph_style_t *st = &DNI_STYLE_WARM;
    const int values[G_COUNT] = {now->tm_hour, now->tm_min / 25, now->tm_min % 25};

    for (int g = 0; g < G_COUNT; g++) {
        if (!s_started) {
            dni_anim_init(&s_glyphs[g], &s_glyphs[g].inner, values[g]);
        } else {
            dni_anim_set(&s_glyphs[g], values[g], s_canvas, st);
            dni_anim_tick(&s_glyphs[g], s_canvas, st);
        }
    }
    if (!s_started) {
        lv_obj_invalidate(s_canvas);
        s_started = true;
    }

    lv_arc_set_value(s_ring, now->tm_sec * 10 + millis / 100);

    if (now->tm_mday != s_mday) {
        s_mday = now->tm_mday;
        lv_label_set_text_fmt(s_date, "%s  %d %s", DAYS[now->tm_wday], now->tm_mday, MONTHS[now->tm_mon]);
    }
}

static void destroy(void)
{
    s_canvas = s_ring = s_date = NULL;
}

const clock_face_t face_dni_earth = {
    .name = "dni-earth",
    .title = "D'ni numerals",
    .period_ms = 33,
    .create = create,
    .update = update,
    .destroy = destroy,
};
