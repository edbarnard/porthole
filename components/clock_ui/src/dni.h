// D'ni numerals and time (from the Myst games).
//
// Numerals: base 25. A numeral 0..24 is one boxed glyph: the "units" stroke
// (0..4) overlaid on the "fives" stroke (the 1..4 shapes rotated 90 degrees so
// their left edge becomes the bottom). Geometry measured from the chart at
// https://commons.wikimedia.org/wiki/File:D%27ni_numerals.svg
//
// Time: conversion follows the D'ni Date Converter
// (https://github.com/alahmnat/dni-date-converter, MIT), which anchors
// Leefo 1, 9647 DE 0:00:00:00 at 1991-04-21 16:54:00 UTC and counts leap seconds.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"

typedef struct {
    lv_color_t color;  // stroke colour
    lv_color_t bg;     // background the glyph sits on (glow is pre-mixed against it)
    float stroke;      // inner stroke width, as a fraction of the glyph's inner size (chart: 0.107)
    float frame;       // frame bar thickness, fraction of inner size (chart: 0.143); 0 = no frame
    float overhang;    // how far the top/bottom bars extend past the sides (chart: 0.143)
    bool glow;         // soft halo around strokes
} dni_glyph_style_t;

extern const dni_glyph_style_t DNI_STYLE_CHART;  // proportions of the reference chart, white, no glow

// Draw numeral `value` (0..24) with its inner square at `inner` (the frame is
// drawn outside this square).
void dni_draw_glyph(lv_layer_t *layer, const lv_area_t *inner, int value, const dni_glyph_style_t *style);

// Draw a glyph part-way through changing from `from` to `to`, t = 0..1.
// Strokes common to both stay; strokes leaving retract along their path while
// new strokes draw themselves in.
void dni_draw_glyph_morph(lv_layer_t *layer, const lv_area_t *inner, int from, int to, float t,
                          const dni_glyph_style_t *style);

// Area covered by a glyph including frame and glow, for invalidation/layout.
lv_area_t dni_glyph_bounds(const lv_area_t *inner, const dni_glyph_style_t *style);

// Outer width/height of a framed glyph with inner size `size` (without glow).
int32_t dni_glyph_outer_w(int32_t size, const dni_glyph_style_t *style);
int32_t dni_glyph_outer_h(int32_t size, const dni_glyph_style_t *style);

// Animated glyph: holds the displayed value and any morph in progress.
typedef struct {
    lv_area_t inner;
    int from, to;
    uint32_t start_ms;
    bool active;
} dni_glyph_anim_t;

#define DNI_MORPH_MS 450

void dni_anim_init(dni_glyph_anim_t *a, const lv_area_t *inner, int value);
// Set the value; starts a morph (and invalidates `obj`) if it changed.
void dni_anim_set(dni_glyph_anim_t *a, int value, lv_obj_t *obj, const dni_glyph_style_t *style);
// Call every frame: keeps invalidating while a morph runs.
void dni_anim_tick(dni_glyph_anim_t *a, lv_obj_t *obj, const dni_glyph_style_t *style);
void dni_anim_draw(lv_layer_t *layer, const dni_glyph_anim_t *a, const dni_glyph_style_t *style);

typedef struct {
    int hahr;       // year (DE)
    int vailee;     // month, 0..9
    int yahr;       // day of the vailee, 1..29
    int gahrtahvo;  // 0..4   (~6 h 3 m each)
    int tahvo;      // 0..24  (~14.5 min)
    int gorahn;     // 0..24  (~34.8 s)
    int prorahn;    // 0..24  (~1.39 s)
    float prorahn_frac;  // 0..1 progress through the current prorahn (for smooth animation)
} dni_time_t;

void dni_time_from_unix_ms(int64_t unix_ms, dni_time_t *out);
const char *dni_vailee_name(int vailee);
