// Earth time in D'ni numerals, seconds included: hour : minutes on the top row,
// and the seconds as two smaller base-25 glyphs below (e.g. 38 = 1*25 + 13),
// morphing every second.
#include "dni_common.h"

#include <stdbool.h>
#include <stdio.h>

#define GLYPH 70         // hour/minute numerals, px
#define COLON_W 36
#define MIN_GAP 14
#define TOP_Y (FACE_CY - 10)

#define SEC_GLYPH 48     // seconds numerals, px
#define SEC_GAP 12
#define SEC_Y (FACE_CY + 100)

enum { G_HOUR, G_MIN_HI, G_MIN_LO, G_SEC_HI, G_SEC_LO, G_COUNT };

static lv_obj_t *s_canvas;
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
    s_date = dni_face_label(screen, -104);
    s_canvas = dni_face_canvas(screen, draw_cb);

    lv_area_t o;
    lv_obj_get_coords(s_canvas, &o);

    // Top row: hour : minutes
    int32_t ow = dni_glyph_outer_w(GLYPH, st);
    int32_t x = o.x1 + FACE_CX - (3 * ow + COLON_W + MIN_GAP) / 2, cy = o.y1 + TOP_Y;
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

    // Bottom row: seconds, centered
    int32_t sow = dni_glyph_outer_w(SEC_GLYPH, st);
    x = o.x1 + FACE_CX - (2 * sow + SEC_GAP) / 2;
    cy = o.y1 + SEC_Y;
    a = dni_glyph_inner_at(x, cy, SEC_GLYPH, st);
    dni_anim_init(&s_glyphs[G_SEC_HI], &a, 0);
    x += sow + SEC_GAP;
    a = dni_glyph_inner_at(x, cy, SEC_GLYPH, st);
    dni_anim_init(&s_glyphs[G_SEC_LO], &a, 0);
}

static void update(const struct tm *now, int millis)
{
    static const char *const DAYS[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char *const MONTHS[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    (void)millis;
    const dni_glyph_style_t *st = &DNI_STYLE_WARM;
    const int values[G_COUNT] = {now->tm_hour, now->tm_min / 25, now->tm_min % 25, now->tm_sec / 25,
                                 now->tm_sec % 25};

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

    if (now->tm_mday != s_mday) {
        s_mday = now->tm_mday;
        lv_label_set_text_fmt(s_date, "%s  %d %s", DAYS[now->tm_wday], now->tm_mday, MONTHS[now->tm_mon]);
    }
}

static void destroy(void)
{
    s_canvas = s_date = NULL;
}

const clock_face_t face_dni_seconds = {
    .name = "dni-seconds",
    .title = "D'ni numerals with seconds",
    .period_ms = 33,
    .create = create,
    .update = update,
    .destroy = destroy,
};
