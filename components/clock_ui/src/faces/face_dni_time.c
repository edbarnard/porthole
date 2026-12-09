// True D'ni time: gahrtahvo . tahvo . gorahn . prorahn, one numeral each
// (the last ticks every ~1.39 s), with the D'ni date above and the hahr below.
// The rim ring shows progress through the yahr (D'ni day, ~30 h 14 m).
#include "dni_common.h"

#include <stdbool.h>
#include <stdio.h>

#define GLYPH 60
#define GAP 12
#define ROW_Y FACE_CY

enum { G_GAHRTAHVO, G_TAHVO, G_GORAHN, G_PRORAHN, G_COUNT };

#define RING_RANGE 1000

static lv_obj_t *s_canvas;
static lv_obj_t *s_ring;
static lv_obj_t *s_date;
static lv_obj_t *s_year;
static dni_glyph_anim_t s_glyphs[G_COUNT];
static bool s_started;
static int s_yahr, s_hahr;

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    for (int g = 0; g < G_COUNT; g++) {
        dni_anim_draw(layer, &s_glyphs[g], &DNI_STYLE_WARM);
    }
}

static void create(lv_obj_t *screen)
{
    const dni_glyph_style_t *st = &DNI_STYLE_WARM;
    s_started = false;
    s_yahr = s_hahr = -1;

    dni_face_background(screen);
    s_ring = dni_face_ring(screen, RING_RANGE);
    s_date = dni_face_label(screen, -84);
    s_year = dni_face_label(screen, 84);
    s_canvas = dni_face_canvas(screen, draw_cb);

    lv_area_t o;
    lv_obj_get_coords(s_canvas, &o);
    int32_t ow = dni_glyph_outer_w(GLYPH, st);
    int32_t total = G_COUNT * ow + (G_COUNT - 1) * GAP;
    int32_t x = o.x1 + FACE_CX - total / 2, cy = o.y1 + ROW_Y;
    for (int g = 0; g < G_COUNT; g++) {
        lv_area_t a = dni_glyph_inner_at(x, cy, GLYPH, st);
        dni_anim_init(&s_glyphs[g], &a, 0);
        x += ow + GAP;
    }
}

static void update(const struct tm *now, int millis)
{
    const dni_glyph_style_t *st = &DNI_STYLE_WARM;
    dni_time_t d;
    dni_time_from_unix_ms(dni_unix_ms(now, millis), &d);
    const int values[G_COUNT] = {d.gahrtahvo, d.tahvo, d.gorahn, d.prorahn};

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

    // Fraction of the yahr elapsed, from the four time units.
    float yahr_frac = (d.gahrtahvo + (d.tahvo + (d.gorahn + (d.prorahn + d.prorahn_frac) / 25.0f) / 25.0f) / 25.0f) /
                      5.0f;
    lv_arc_set_value(s_ring, (int32_t)(yahr_frac * RING_RANGE));

    if (d.yahr != s_yahr) {
        s_yahr = d.yahr;
        char buf[32];
        snprintf(buf, sizeof(buf), "%s %d", dni_vailee_name(d.vailee), d.yahr);
        dni_upper(buf);
        lv_label_set_text(s_date, buf);
    }
    if (d.hahr != s_hahr) {
        s_hahr = d.hahr;
        lv_label_set_text_fmt(s_year, "%d DE", d.hahr);
    }
}

static void destroy(void)
{
    s_canvas = s_ring = s_date = s_year = NULL;
}

const clock_face_t face_dni_time = {
    .name = "dni-time",
    .title = "D'ni time",
    .period_ms = 33,
    .create = create,
    .update = update,
    .destroy = destroy,
};
