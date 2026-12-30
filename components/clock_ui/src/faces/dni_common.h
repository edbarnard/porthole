// Shared look for the D'ni faces: warm "linking book" palette.
#pragma once

#include <ctype.h>
#include <time.h>
#include "../clock_face.h"
#include "../dni.h"

#define DNI_COLOR_BG 0x120B06
#define DNI_COLOR_INK 0xEBCF94      // parchment gold
#define DNI_COLOR_TEXT 0x9C8762
#define DNI_COLOR_RING_BG 0x24190F
#define DNI_COLOR_RING 0xA8874F

static const dni_glyph_style_t DNI_STYLE_WARM = {
    .color = LV_COLOR_MAKE(0xEB, 0xCF, 0x94),
    .bg = LV_COLOR_MAKE(0x12, 0x0B, 0x06),
    .stroke = 0.107f,
    .frame = 0.143f,
    .overhang = 0.143f,
    .glow = true,
};

static inline void dni_face_background(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_hex(DNI_COLOR_BG), 0);
}

// Full-screen transparent object to draw on; the caller adds a DRAW_MAIN callback.
static inline lv_obj_t *dni_face_canvas(lv_obj_t *screen, lv_event_cb_t draw_cb)
{
    lv_obj_t *o = lv_obj_create(screen);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, FACE_SIZE, FACE_SIZE);
    lv_obj_center(o);
    lv_obj_add_event_cb(o, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

static inline lv_obj_t *dni_face_label(lv_obj_t *screen, int32_t y_offset)
{
    lv_obj_t *l = lv_label_create(screen);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(DNI_COLOR_TEXT), 0);
    lv_obj_set_style_text_letter_space(l, 4, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y_offset);
    return l;
}

// Thin progress ring just inside the rim.
static inline lv_obj_t *dni_face_ring(lv_obj_t *screen, int32_t range)
{
    lv_obj_t *r = lv_arc_create(screen);
    lv_obj_set_size(r, 460, 460);
    lv_obj_center(r);
    lv_obj_remove_style(r, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(r, 270);
    lv_arc_set_bg_angles(r, 0, 360);
    lv_arc_set_range(r, 0, range);
    lv_obj_set_style_arc_width(r, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(r, lv_color_hex(DNI_COLOR_RING_BG), LV_PART_MAIN);
    lv_obj_set_style_arc_width(r, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(r, lv_color_hex(DNI_COLOR_RING), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(r, false, LV_PART_INDICATOR);
    return r;
}

// Inner square of a glyph whose outer (framed) box starts at x and is vertically centered on cy.
static inline lv_area_t dni_glyph_inner_at(int32_t x, int32_t cy, int32_t size, const dni_glyph_style_t *st)
{
    int32_t inset = (dni_glyph_outer_w(size, st) - size) / 2;
    lv_area_t a = {x + inset, cy - size / 2, x + inset + size - 1, cy - size / 2 + size - 1};
    return a;
}

static inline int64_t dni_unix_ms(const struct tm *local, int millis)
{
    struct tm copy = *local;
    return (int64_t)mktime(&copy) * 1000 + millis;
}

static inline void dni_upper(char *s)
{
    for (; *s; s++) {
        *s = (char)toupper((unsigned char)*s);
    }
}
