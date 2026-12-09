// Digital face: slanted seven-segment digits drawn as vector strokes (no font
// needed, crisp at any size), unlit segments faintly visible, and a seconds
// ring around the rim.
#include "../clock_face.h"

#include <stdbool.h>

#define COLOR_LIT 0x7FD4FF
#define COLOR_RING_BG 0x15232B
#define COLOR_DATE 0x7C8C95
#define UNLIT_MIX 24  // unlit segments: this much of COLOR_LIT over black (0..255)

#define DIG_W 62
#define DIG_H 136
#define STROKE 13
#define DIG_GAP 18
#define COLON_W 40
#define SKEW 0.10f  // horizontal shift per unit of height (italic slant)
#define PAD (STROKE)

#define DIGITS_W (4 * DIG_W + 2 * DIG_GAP + COLON_W + (int)(SKEW * DIG_H) + 2 * PAD)
#define DIGITS_H (DIG_H + 2 * PAD)

// Segment bits: a b c d e f g = bit 0..6
static const uint8_t DIGIT_SEGS[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

static lv_obj_t *s_digits;
static lv_obj_t *s_date;
static lv_obj_t *s_ring;
static int s_hour, s_min, s_sec, s_mday;

static lv_point_precise_t seg_pt(int32_t ox, int32_t oy, float x, float y)
{
    lv_point_precise_t p = {
        .x = (lv_value_precise_t)(ox + x + (DIG_H - y) * SKEW),
        .y = (lv_value_precise_t)(oy + y),
    };
    return p;
}

static void draw_digit(lv_layer_t *layer, int32_t ox, int32_t oy, int value)
{
    // Segment endpoints as (x0, y0, x1, y1) in the upright digit box
    static const float W = DIG_W, H = DIG_H, M = DIG_H / 2.0f;
    static const float SEG[7][4] = {
        {0, 0, W, 0},  // a
        {W, 0, W, M},  // b
        {W, M, W, H},  // c
        {0, H, W, H},  // d
        {0, M, 0, H},  // e
        {0, 0, 0, M},  // f
        {0, M, W, M},  // g
    };
    const float inset = STROKE * 0.9f;  // leave a small gap at the corners

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.width = STROKE;
    line.round_start = 1;
    line.round_end = 1;
    // Solid colours rather than opacity: translucent round caps would overlap
    // the line body and show darker blobs at each end.
    const lv_color_t on = lv_color_hex(COLOR_LIT);
    const lv_color_t off = lv_color_mix(on, lv_color_black(), UNLIT_MIX);

    uint8_t lit = DIGIT_SEGS[value % 10];
    for (int s = 0; s < 7; s++) {
        float x0 = SEG[s][0], y0 = SEG[s][1], x1 = SEG[s][2], y1 = SEG[s][3];
        float len = (x0 == x1) ? (y1 - y0) : (x1 - x0);
        float dx = (x1 - x0) / len * inset, dy = (y1 - y0) / len * inset;
        line.color = (lit >> s) & 1 ? on : off;
        line.p1 = seg_pt(ox, oy, x0 + dx, y0 + dy);
        line.p2 = seg_pt(ox, oy, x1 - dx, y1 - dy);
        lv_draw_line(layer, &line);
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(obj, &o);

    int32_t x = o.x1 + PAD, y = o.y1 + PAD;
    const int d[4] = {s_hour / 10, s_hour % 10, s_min / 10, s_min % 10};

    draw_digit(layer, x, y, d[0]);
    x += DIG_W + DIG_GAP;
    draw_digit(layer, x, y, d[1]);
    x += DIG_W;

    // Colon: lit on even seconds, dim on odd
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.radius = LV_RADIUS_CIRCLE;
    dot.bg_color = (s_sec % 2 == 0) ? lv_color_hex(COLOR_LIT)
                                    : lv_color_mix(lv_color_hex(COLOR_LIT), lv_color_black(), UNLIT_MIX);
    const float rows[2] = {DIG_H * 0.32f, DIG_H * 0.68f};
    for (int i = 0; i < 2; i++) {
        lv_point_precise_t c = seg_pt(x, y, COLON_W / 2.0f, rows[i]);
        int r = STROKE / 2 + 1;
        lv_area_t a = {(int32_t)c.x - r, (int32_t)c.y - r, (int32_t)c.x + r, (int32_t)c.y + r};
        lv_draw_rect(layer, &dot, &a);
    }
    x += COLON_W;

    draw_digit(layer, x, y, d[2]);
    x += DIG_W + DIG_GAP;
    draw_digit(layer, x, y, d[3]);
}

static void create(lv_obj_t *screen)
{
    s_hour = s_min = s_sec = s_mday = -1;

    s_ring = lv_arc_create(screen);
    lv_obj_set_size(s_ring, 464, 464);
    lv_obj_center(s_ring);
    lv_obj_remove_style(s_ring, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_rotation(s_ring, 270);
    lv_arc_set_bg_angles(s_ring, 0, 360);
    lv_arc_set_range(s_ring, 0, 60);
    lv_obj_set_style_arc_width(s_ring, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_ring, lv_color_hex(COLOR_RING_BG), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_ring, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_ring, lv_color_hex(COLOR_LIT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_ring, false, LV_PART_INDICATOR);

    s_digits = lv_obj_create(screen);
    lv_obj_remove_style_all(s_digits);
    lv_obj_set_size(s_digits, DIGITS_W, DIGITS_H);
    lv_obj_align(s_digits, LV_ALIGN_CENTER, 0, -16);
    lv_obj_add_event_cb(s_digits, draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    s_date = lv_label_create(screen);
    lv_obj_set_style_text_font(s_date, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_date, lv_color_hex(COLOR_DATE), 0);
    lv_obj_set_style_text_letter_space(s_date, 4, 0);
    lv_obj_align(s_date, LV_ALIGN_CENTER, 0, 84);
}

static void update(const struct tm *now, int millis)
{
    static const char *const DAYS[] = {"SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY",
                                       "THURSDAY", "FRIDAY", "SATURDAY"};
    static const char *const MONTHS[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    (void)millis;

    if (now->tm_sec != s_sec) {
        s_sec = now->tm_sec;
        lv_arc_set_value(s_ring, s_sec);
        lv_obj_invalidate(s_digits);  // colon blink
    }
    if (now->tm_hour != s_hour || now->tm_min != s_min) {
        s_hour = now->tm_hour;
        s_min = now->tm_min;
        lv_obj_invalidate(s_digits);
    }
    if (now->tm_mday != s_mday) {
        s_mday = now->tm_mday;
        lv_label_set_text_fmt(s_date, "%s  %d %s", DAYS[now->tm_wday], now->tm_mday, MONTHS[now->tm_mon]);
    }
}

static void destroy(void)
{
    s_digits = s_date = s_ring = NULL;
}

const clock_face_t face_segments = {
    .name = "segments",
    .title = "Seven-segment",
    .period_ms = 100,
    .create = create,
    .update = update,
    .destroy = destroy,
};
