#include "dni.h"

#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

const dni_glyph_style_t DNI_STYLE_CHART = {
    .color = LV_COLOR_MAKE(0xFF, 0xFF, 0xFF),
    .bg = LV_COLOR_MAKE(0x00, 0x00, 0x00),
    .stroke = 0.107f,
    .frame = 0.143f,
    .overhang = 0.143f,
    .glow = false,
};

// ---------------------------------------------------------------------------
// Glyph geometry, in a unit inner square (x right, y down, 0..1).

// "2": circular arc from the top-left to the bottom-left corner, bulging right.
#define ARC2_SAGITTA 0.22f
// "4": vertical from the bottom centre up to this height, then right to the edge.
#define FOUR_BAR_Y 0.22f

// Glow layers: width multiple of the core stroke, and how much of the stroke
// colour is mixed into the background (0..255). Opaque, pre-mixed colours keep
// crossing strokes from showing brighter overlap spots.
#define GLOW_OUTER_K 2.6f
#define GLOW_OUTER_MIX 16
#define GLOW_INNER_K 1.6f
#define GLOW_INNER_MIX 52

typedef struct {
    float x, y;
} pt_t;

// Fives strokes are the units strokes turned so the left edge becomes the bottom.
static pt_t rotate_to_fives(pt_t p)
{
    return (pt_t){p.y, 1.0f - p.x};
}

typedef enum { PASS_GLOW_OUTER, PASS_GLOW_INNER, PASS_CORE } pass_t;

typedef struct {
    lv_layer_t *layer;
    const lv_area_t *inner;
    float size;      // inner square side in pixels
    float core_w;    // core stroke width in pixels
    float grow;      // extra half-width added in this pass (glow)
    lv_color_t color;
    lv_draw_line_dsc_t line;
    lv_draw_arc_dsc_t arc;
} pen_t;

static void pen_set_pass(pen_t *pen, const dni_glyph_style_t *st, pass_t pass)
{
    float k = 1.0f;
    pen->color = st->color;
    if (pass == PASS_GLOW_OUTER) {
        k = GLOW_OUTER_K;
        pen->color = lv_color_mix(st->color, st->bg, GLOW_OUTER_MIX);
    } else if (pass == PASS_GLOW_INNER) {
        k = GLOW_INNER_K;
        pen->color = lv_color_mix(st->color, st->bg, GLOW_INNER_MIX);
    }
    int32_t w = LV_MAX(1, (int32_t)lroundf(pen->core_w * k));
    pen->grow = (w - pen->core_w) / 2.0f;
    pen->line.color = pen->arc.color = pen->color;
    pen->line.width = pen->arc.width = w;
}

static lv_point_precise_t to_px(const pen_t *pen, pt_t p)
{
    return (lv_point_precise_t){
        .x = (lv_value_precise_t)(pen->inner->x1 + p.x * pen->size),
        .y = (lv_value_precise_t)(pen->inner->y1 + p.y * pen->size),
    };
}

// Draw the first `progress` (0..1) of a polyline's length.
static void stroke_polyline(pen_t *pen, const pt_t *pts, int n, bool fives, float progress)
{
    float total = 0;
    for (int i = 0; i + 1 < n; i++) {
        total += hypotf(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y);
    }
    float remaining = total * progress;
    for (int i = 0; i + 1 < n && remaining > 1e-4f; i++) {
        pt_t a = pts[i], b = pts[i + 1];
        float len = hypotf(b.x - a.x, b.y - a.y);
        if (remaining < len) {
            float f = remaining / len;
            b = (pt_t){a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f};
        }
        remaining -= len;
        if (fives) {
            a = rotate_to_fives(a);
            b = rotate_to_fives(b);
        }
        pen->line.p1 = to_px(pen, a);
        pen->line.p2 = to_px(pen, b);
        lv_draw_line(pen->layer, &pen->line);
    }
}

static void stroke_arc2(pen_t *pen, bool fives, float progress)
{
    // Circle through (0,0) and (0,1) with the given sagitta.
    const float s = ARC2_SAGITTA;
    const float r = (0.25f + s * s) / (2.0f * s);
    const float half = asinf(0.5f / r) * 180.0f / (float)M_PI;
    pt_t c = {s - r, 0.5f};
    float mid = 0.0f;  // the arc points right (LVGL: 0 deg = right, clockwise)
    if (fives) {
        c = rotate_to_fives(c);
        mid -= 90.0f;  // rotate_to_fives turns directions by -90 deg
    }
    lv_point_precise_t cp = to_px(pen, c);
    pen->arc.center.x = (int32_t)lroundf(cp.x);
    pen->arc.center.y = (int32_t)lroundf(cp.y);
    // LVGL's radius is the outer edge of the stroke.
    pen->arc.radius = (uint16_t)lroundf(r * pen->size + pen->arc.width / 2.0f);
    // Units "2" draws top to bottom (clockwise); the rotated fives form draws left to right.
    float start = mid - half;
    float end = start + 2.0f * half * progress;
    pen->arc.start_angle = fmodf(start + 360.0f, 360.0f);
    pen->arc.end_angle = fmodf(end + 360.0f, 360.0f);
    lv_draw_arc(pen->layer, &pen->arc);
}

static void stroke_shape(pen_t *pen, int shape, bool fives, float progress)
{
    static const pt_t ONE[] = {{0.5f, 0.0f}, {0.5f, 1.0f}};
    static const pt_t THREE[] = {{0.5f, 0.0f}, {0.0f, 0.5f}, {0.5f, 1.0f}};
    static const pt_t FOUR[] = {{0.5f, 1.0f}, {0.5f, FOUR_BAR_Y}, {1.0f, FOUR_BAR_Y}};
    if (progress <= 0.001f) {
        return;
    }
    switch (shape) {
    case 1:
        stroke_polyline(pen, ONE, 2, fives, progress);
        break;
    case 2:
        stroke_arc2(pen, fives, progress);
        break;
    case 3:
        stroke_polyline(pen, THREE, 3, fives, progress);
        break;
    case 4:
        stroke_polyline(pen, FOUR, 3, fives, progress);
        break;
    default:
        break;
    }
}

static void fill_rect(pen_t *pen, float x1, float y1, float x2, float y2)
{
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = pen->color;
    int32_t g = (int32_t)lroundf(pen->grow);
    r.radius = g;
    lv_area_t a = {(int32_t)lroundf(x1) - g, (int32_t)lroundf(y1) - g, (int32_t)lroundf(x2) + g,
                   (int32_t)lroundf(y2) + g};
    lv_draw_rect(pen->layer, &r, &a);
}

// Zero's centre dot, scaled by progress.
static void draw_dot(pen_t *pen, float progress)
{
    if (progress <= 0.001f) {
        return;
    }
    float cx = (pen->inner->x1 + pen->inner->x2) / 2.0f, cy = (pen->inner->y1 + pen->inner->y2) / 2.0f;
    float h = pen->core_w * progress / 2.0f;
    fill_rect(pen, cx - h, cy - h, cx + h - 1, cy + h - 1);
}

static void draw_frame(pen_t *pen, const dni_glyph_style_t *st)
{
    const lv_area_t *in = pen->inner;
    float f = LV_MAX(1.0f, roundf(st->frame * pen->size));
    float o = roundf(st->overhang * pen->size);
    fill_rect(pen, in->x1 - f, in->y1, in->x1 - 1, in->y2);
    fill_rect(pen, in->x2 + 1, in->y1, in->x2 + f, in->y2);
    fill_rect(pen, in->x1 - f - o, in->y1 - f, in->x2 + f + o, in->y1 - 1);
    fill_rect(pen, in->x1 - f - o, in->y2 + 1, in->x2 + f + o, in->y2 + f);
}

// Stroke set of a numeral as a bitmask: bit 0 = zero dot, bits 1..4 = units
// shapes 1..4, bits 5..8 = fives shapes 1..4.
static unsigned stroke_mask(int v)
{
    if (v == 0) {
        return 1u;
    }
    unsigned m = 0;
    if (v % 5) {
        m |= 1u << (v % 5);
    }
    if (v / 5) {
        m |= 1u << (4 + v / 5);
    }
    return m;
}

static float ease_in_out(float t)
{
    return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2;
}

void dni_draw_glyph_morph(lv_layer_t *layer, const lv_area_t *inner, int from, int to, float t,
                          const dni_glyph_style_t *style)
{
    if (from < 0 || from > 24 || to < 0 || to > 24) {
        return;
    }
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    float e = ease_in_out(t);
    unsigned m_from = stroke_mask(from), m_to = stroke_mask(to);

    pen_t pen = {.layer = layer, .inner = inner, .size = (float)lv_area_get_width(inner)};
    pen.core_w = LV_MAX(1.0f, roundf(style->stroke * pen.size));
    lv_draw_line_dsc_init(&pen.line);
    pen.line.round_start = 1;
    pen.line.round_end = 1;
    lv_draw_arc_dsc_init(&pen.arc);
    pen.arc.rounded = 1;

    // All glow layers go down before any core strokes, so a halo never covers
    // a neighbouring stroke.
    for (int pass = style->glow ? PASS_GLOW_OUTER : PASS_CORE; pass <= PASS_CORE; pass++) {
        pen_set_pass(&pen, style, (pass_t)pass);
        if (style->frame > 0) {
            draw_frame(&pen, style);
        }
        for (int bit = 0; bit <= 8; bit++) {
            bool in_from = m_from & (1u << bit), in_to = m_to & (1u << bit);
            if (!in_from && !in_to) {
                continue;
            }
            float progress = (in_from && in_to) ? 1.0f : (in_to ? e : 1.0f - e);
            if (bit == 0) {
                draw_dot(&pen, progress);
            } else if (bit <= 4) {
                stroke_shape(&pen, bit, false, progress);
            } else {
                stroke_shape(&pen, bit - 4, true, progress);
            }
        }
    }
}

void dni_draw_glyph(lv_layer_t *layer, const lv_area_t *inner, int value, const dni_glyph_style_t *style)
{
    dni_draw_glyph_morph(layer, inner, value, value, 1.0f, style);
}

int32_t dni_glyph_outer_w(int32_t size, const dni_glyph_style_t *style)
{
    if (style->frame <= 0) {
        return size;
    }
    return size + 2 * (int32_t)lroundf(style->frame * size) + 2 * (int32_t)lroundf(style->overhang * size);
}

int32_t dni_glyph_outer_h(int32_t size, const dni_glyph_style_t *style)
{
    return size + (style->frame > 0 ? 2 * (int32_t)lroundf(style->frame * size) : 0);
}

lv_area_t dni_glyph_bounds(const lv_area_t *inner, const dni_glyph_style_t *style)
{
    int32_t size = lv_area_get_width(inner);
    int32_t ow = dni_glyph_outer_w(size, style), oh = dni_glyph_outer_h(size, style);
    float core = LV_MAX(1.0f, roundf(style->stroke * size));
    int32_t glow = (int32_t)ceilf(core * ((style->glow ? GLOW_OUTER_K : 1.0f) / 2.0f)) + 2;
    int32_t px = LV_MAX((ow - size) / 2 + (style->glow ? glow : 0), glow);
    int32_t py = LV_MAX((oh - size) / 2 + (style->glow ? glow : 0), glow);
    return (lv_area_t){inner->x1 - px, inner->y1 - py, inner->x2 + px, inner->y2 + py};
}

// ---------------------------------------------------------------------------
// Animation

void dni_anim_init(dni_glyph_anim_t *a, const lv_area_t *inner, int value)
{
    *a = (dni_glyph_anim_t){.inner = *inner, .from = value, .to = value, .active = false};
}

static void anim_invalidate(const dni_glyph_anim_t *a, lv_obj_t *obj, const dni_glyph_style_t *style)
{
    lv_area_t b = dni_glyph_bounds(&a->inner, style);
    lv_obj_invalidate_area(obj, &b);
}

void dni_anim_set(dni_glyph_anim_t *a, int value, lv_obj_t *obj, const dni_glyph_style_t *style)
{
    if (value == a->to) {
        return;
    }
    // If a morph is still running, carry on from whatever was its target.
    a->from = a->to;
    a->to = value;
    a->start_ms = lv_tick_get();
    a->active = true;
    anim_invalidate(a, obj, style);
}

void dni_anim_tick(dni_glyph_anim_t *a, lv_obj_t *obj, const dni_glyph_style_t *style)
{
    if (!a->active) {
        return;
    }
    if (lv_tick_elaps(a->start_ms) >= DNI_MORPH_MS) {
        a->active = false;
        a->from = a->to;
    }
    anim_invalidate(a, obj, style);
}

void dni_anim_draw(lv_layer_t *layer, const dni_glyph_anim_t *a, const dni_glyph_style_t *style)
{
    if (!a->active) {
        dni_draw_glyph(layer, &a->inner, a->to, style);
        return;
    }
    float t = lv_tick_elaps(a->start_ms) / (float)DNI_MORPH_MS;
    dni_draw_glyph_morph(layer, &a->inner, a->from, a->to, t, style);
}

// ---------------------------------------------------------------------------
// Time

#define REF_UNIX_S 672252840LL  // 1991-04-21 16:54:00 UTC = Leefo 1, 9647 DE 0:00:00:00
#define REF_HAHR 9647
#define MS_PER_HAHR 31556925216.0
#define PRORAHNTEE_PER_HAHR (10.0 * 29 * 5 * 25 * 25 * 25)  // 22,656,250

// Leap seconds inserted after the reference instant (Unix time of the following midnight).
// None have been added since 2017.
static const int64_t LEAP_SECONDS_S[] = {
    709948800,  741484800,  773020800,  820454400,  867715200,  915148800,
    1136073600, 1230768000, 1341100800, 1435708800, 1483228800,
};

void dni_time_from_unix_ms(int64_t unix_ms, dni_time_t *out)
{
    int leaps = 0;
    for (size_t i = 0; i < sizeof(LEAP_SECONDS_S) / sizeof(LEAP_SECONDS_S[0]); i++) {
        if (unix_ms >= LEAP_SECONDS_S[i] * 1000) {
            leaps++;
        }
    }
    double delta_ms = (double)(unix_ms - REF_UNIX_S * 1000) + leaps * 1000.0;

    double hahrs = floor(delta_ms / MS_PER_HAHR);
    double p = (delta_ms - hahrs * MS_PER_HAHR) * (PRORAHNTEE_PER_HAHR / MS_PER_HAHR);

    const double per_vailee = 29.0 * 5 * 25 * 25 * 25;
    const double per_yahr = 5.0 * 25 * 25 * 25;
    const double per_gahrtahvo = 25.0 * 25 * 25;
    const double per_tahvo = 25.0 * 25;

    out->hahr = REF_HAHR + (int)hahrs;
    out->vailee = (int)floor(p / per_vailee);
    p -= out->vailee * per_vailee;
    out->yahr = (int)floor(p / per_yahr);
    p -= out->yahr * per_yahr;
    out->yahr += 1;
    out->gahrtahvo = (int)floor(p / per_gahrtahvo);
    p -= out->gahrtahvo * per_gahrtahvo;
    out->tahvo = (int)floor(p / per_tahvo);
    p -= out->tahvo * per_tahvo;
    out->gorahn = (int)floor(p / 25.0);
    p -= out->gorahn * 25.0;
    out->prorahn = (int)floor(p);
    out->prorahn_frac = (float)(p - out->prorahn);
}

const char *dni_vailee_name(int vailee)
{
    static const char *const NAMES[10] = {"Leefo",   "Leebro",  "Leesahn",   "Leetar",   "Leevot",
                                          "Leevofo", "Leevobro", "Leevosahn", "Leevotar", "Leenovoo"};
    return (vailee >= 0 && vailee < 10) ? NAMES[vailee] : "?";
}
