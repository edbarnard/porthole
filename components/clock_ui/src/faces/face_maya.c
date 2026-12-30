// Maya calendar: today's date in the Maya calendars, with the time.
//
// Outer ring: the 20 Tzolk'in day signs in their fixed order, Imix at the top, as the Maya
// books lay them out. Inner ring: the numbers 1-13 in bar-and-dot, also fixed. Today's sign
// and today's number are lit, so each highlight steps on one place a day and the two drift
// against each other, coming back together every 260 days. In the middle: the Haab' month
// sign and day number, the Calendar Round in words, the time as bar-and-dot numerals with
// digits below, and the Long Count with the Lord of the Night.
//
// The signs are simplified line drawings, not copies of carved glyphs: each keeps an idea
// of its sign (Ik''s T, Kimi's closed eye, Ajaw's face) or of the name's meaning.
#include "../clock_face.h"
#include "../maya.h"

#include <stdio.h>
#include <string.h>

#define R_SIGN 194  // centers of the day signs
#define SIGN 52     // a day sign's box
#define R_NUM 140   // centers of the numbers

#define C_BG 0x17110D
#define C_BAND 0x2A2019     // stone band under the signs
#define C_STONE 0xE6D8BA    // signs and numerals
#define C_DIM 0x9C8E78
#define C_TODAY 0x4FB3BF    // Maya blue
#define C_OCHRE 0xC8643C

static lv_obj_t *s_obj;
static maya_date_t s_m;
static struct tm s_tm;
static int s_minute = -1;
static char s_lc[40];
static char s_haab[40];  // the Calendar Round: "3 Imix  14 K'ank'in"
static char s_time[8];

// --- Drawing helpers

static void line(lv_layer_t *layer, float x1, float y1, float x2, float y2, float w, uint32_t color)
{
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(color);
    l.width = (int32_t)(w + 0.5f);
    l.round_start = l.round_end = 1;
    l.p1 = (lv_point_precise_t){x1, y1};
    l.p2 = (lv_point_precise_t){x2, y2};
    lv_draw_line(layer, &l);
}

static void dot(lv_layer_t *layer, float x, float y, float r, uint32_t color)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = {(int32_t)(x - r), (int32_t)(y - r), (int32_t)(x + r), (int32_t)(y + r)};
    lv_draw_rect(layer, &d, &a);
}

static void arc(lv_layer_t *layer, float x, float y, float r, float a0, float a1, float w, uint32_t color)
{
    lv_draw_arc_dsc_t a;
    lv_draw_arc_dsc_init(&a);
    a.color = lv_color_hex(color);
    a.center.x = (int32_t)x;
    a.center.y = (int32_t)y;
    a.radius = (uint16_t)(r + w / 2);
    a.width = (int32_t)(w + 0.5f);
    a.start_angle = a0;
    a.end_angle = a1;
    a.rounded = 1;
    lv_draw_arc(layer, &a);
}

static void frame(lv_layer_t *layer, float x1, float y1, float x2, float y2, float radius, float w,
                  uint32_t color, lv_opa_t fill)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = fill;
    d.border_color = lv_color_hex(color);
    d.border_width = (int32_t)(w + 0.5f);
    d.radius = (int32_t)radius;
    lv_area_t a = {(int32_t)x1, (int32_t)y1, (int32_t)x2, (int32_t)y2};
    lv_draw_rect(layer, &d, &a);
}

static void text(lv_layer_t *layer, const char *s, float x, float y, const lv_font_t *font, uint32_t color)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = s;
    d.font = font;
    d.color = lv_color_hex(color);
    d.align = LV_TEXT_ALIGN_CENTER;
    int32_t h = lv_font_get_line_height(font);
    lv_area_t a = {(int32_t)x - 120, (int32_t)y - h / 2, (int32_t)x + 120, (int32_t)y + h / 2};
    lv_draw_label(layer, &d, &a);
}

// --- Bar-and-dot numerals

// One place, 0..19, centered on (x, y): dots above bars, a shell for zero. `u` is the
// bar length; everything else scales with it.
static void numeral(lv_layer_t *layer, float x, float y, int n, float u, uint32_t color)
{
    float bar_w = u * 0.22f, gap = u * 0.36f, r = u * 0.13f;
    if (n == 0) {  // shell: an eye-shaped outline with two lines across
        arc(layer, x, y + u * 0.35f, u * 0.5f, 220, 320, bar_w * 0.6f, color);
        arc(layer, x, y - u * 0.35f, u * 0.5f, 40, 140, bar_w * 0.6f, color);
        line(layer, x - u * 0.15f, y - u * 0.12f, x - u * 0.15f, y + u * 0.12f, bar_w * 0.5f, color);
        line(layer, x + u * 0.15f, y - u * 0.12f, x + u * 0.15f, y + u * 0.12f, bar_w * 0.5f, color);
        return;
    }
    int bars = n / 5, dots = n % 5;
    int rows = bars + (dots ? 1 : 0);
    float top = y - (rows - 1) * gap / 2;
    float ry = top;
    if (dots) {
        float step = u / 4.0f;
        float x0 = x - (dots - 1) * step / 2;
        for (int i = 0; i < dots; i++) {
            dot(layer, x0 + i * step, ry, r, color);
        }
        ry += gap;
    }
    for (int i = 0; i < bars; i++, ry += gap) {
        line(layer, x - u / 2, ry, x + u / 2, ry, bar_w, color);
    }
}

// Height of a place drawn by numeral(), for stacking.
static float numeral_h(int n, float u)
{
    int rows = n ? n / 5 + (n % 5 ? 1 : 0) : 1;
    return (rows - 1) * u * 0.36f + u * 0.3f;
}

// A number in base 20, places stacked vertically (twenties above units), centered on (x, y).
static void vigesimal(lv_layer_t *layer, float x, float y, int n, float u, uint32_t color)
{
    if (n < 20) {
        numeral(layer, x, y, n, u, color);
        return;
    }
    int hi = n / 20, lo = n % 20;
    float sep = u * 0.45f;
    float hh = numeral_h(hi, u), lh = numeral_h(lo, u);
    float total = hh + sep + lh;
    numeral(layer, x, y - total / 2 + hh / 2, hi, u, color);
    numeral(layer, x, y + total / 2 - lh / 2, lo, u, color);
}

// --- Day signs: a cartouche with a pedestal, and the sign inside. Coordinates in units of
// SIGN/100 from the box center.

static void cartouche(lv_layer_t *layer, float x, float y, float s, uint32_t color)
{
    frame(layer, x - 40 * s, y - 44 * s, x + 40 * s, y + 30 * s, 16 * s, 3 * s, color, LV_OPA_TRANSP);
    for (int i = -1; i <= 1; i++) {  // the pedestal: three little scrolls
        arc(layer, x + i * 22 * s, y + 38 * s, 8 * s, 0, 180, 3 * s, color);
    }
}

static void sign(lv_layer_t *layer, int day, float x, float y, float box, uint32_t color)
{
    float s = box / 100.0f;
    cartouche(layer, x, y, s, color);
    float cy = y - 7 * s;  // middle of the cartouche
#define P(v) ((v) * s)
    switch (day) {
    case 0:  // Imix (water lily, crocodile): a cap over a line, stems and dots below
        arc(layer, x, cy - P(4), P(18), 180, 360, P(5), color);
        line(layer, x - P(26), cy - P(2), x + P(26), cy - P(2), P(4), color);
        for (int i = 0; i < 3; i++) {
            line(layer, x - P(20) + i * P(9), cy + P(8), x - P(20) + i * P(9), cy + P(22), P(4), color);
        }
        dot(layer, x + P(12), cy + P(10), P(4), color);
        dot(layer, x + P(12), cy + P(21), P(4), color);
        break;
    case 1:  // Ik' (wind): the T
        line(layer, x - P(22), cy - P(14), x + P(22), cy - P(14), P(10), color);
        line(layer, x, cy - P(14), x, cy + P(20), P(10), color);
        break;
    case 2:  // Ak'bal (night): two dark scrolls over a band of dots
        arc(layer, x - P(12), cy - P(2), P(11), 180, 360, P(6), color);
        arc(layer, x + P(12), cy - P(2), P(11), 180, 360, P(6), color);
        line(layer, x - P(26), cy + P(4), x + P(26), cy + P(4), P(4), color);
        for (int i = -1; i <= 1; i++) {
            dot(layer, x + i * P(13), cy + P(17), P(4), color);
        }
        break;
    case 3:  // K'an (maize, yellow): the cross
        line(layer, x, cy - P(24), x, cy + P(22), P(6), color);
        line(layer, x - P(22), cy, x + P(22), cy, P(6), color);
        for (int i = -1; i <= 1; i += 2) {
            for (int j = -1; j <= 1; j += 2) {
                dot(layer, x + i * P(15), cy + j * P(14), P(3.5f), color);
            }
        }
        break;
    case 5:  // Kimi (death): the closed eye, a "%" sign
        line(layer, x + P(16), cy - P(24), x - P(16), cy + P(22), P(5), color);
        dot(layer, x - P(13), cy - P(12), P(6), color);
        dot(layer, x + P(13), cy + P(11), P(6), color);
        break;
    case 4:  // Chikchan (serpent): a coiled body with a spot
        arc(layer, x - P(8), cy - P(10), P(12), 90, 360, P(5), color);
        arc(layer, x + P(8), cy + P(10), P(12), 270, 180, P(5), color);
        dot(layer, x - P(8), cy - P(10), P(4), color);
        break;
    case 6:  // Manik' (deer): a raised hand, long fingers up, thumb out to the side
        frame(layer, x - P(18), cy + P(4), x + P(12), cy + P(24), P(7), P(4), color, LV_OPA_TRANSP);
        for (int i = 0; i < 4; i++) {
            float fx = x - P(13) + i * P(7);
            line(layer, fx, cy - P(24) + (i == 0 || i == 3 ? P(5) : 0), fx, cy + P(6), P(4.5f), color);
        }
        line(layer, x + P(12), cy + P(14), x + P(22), cy + P(2), P(4.5f), color);
        break;
    case 7:  // Lamat (star, Venus): four rings round a center
        for (int i = -1; i <= 1; i += 2) {
            for (int j = -1; j <= 1; j += 2) {
                arc(layer, x + i * P(13), cy + j * P(13), P(6), 0, 360, P(3.5f), color);
            }
        }
        dot(layer, x, cy, P(3.5f), color);
        break;
    case 8:  // Muluk (water, jade): a jade disc in a ring of drops
        arc(layer, x, cy, P(15), 0, 360, P(4), color);
        dot(layer, x, cy, P(6), color);
        for (int i = 0; i < 4; i++) {
            float a = (float)M_PI / 4 + i * (float)M_PI / 2;
            dot(layer, x + cosf(a) * P(25), cy + sinf(a) * P(25), P(3), color);
        }
        break;
    case 9:  // Ok (dog): a head with a hanging ear
        arc(layer, x + P(4), cy + P(2), P(20), 180, 90, P(4), color);
        line(layer, x - P(16), cy - P(14), x - P(24), cy + P(12), P(5), color);
        line(layer, x - P(16), cy - P(14), x - P(8), cy + P(8), P(5), color);
        dot(layer, x + P(8), cy - P(4), P(4), color);
        break;
    case 10:  // Chuwen (monkey): a curl over three strands
        arc(layer, x, cy - P(10), P(14), 180, 90, P(4), color);
        arc(layer, x, cy - P(10), P(5), 0, 360, P(3), color);
        for (int i = -1; i <= 1; i++) {
            line(layer, x + i * P(10), cy + P(10), x + i * P(10), cy + P(24), P(4), color);
        }
        break;
    case 11:  // Eb (tooth, jaw): a jaw with a row of teeth and an eye
        arc(layer, x, cy - P(6), P(24), 0, 180, P(4), color);
        line(layer, x - P(24), cy - P(4), x + P(24), cy - P(4), P(3), color);
        for (int i = -2; i <= 2; i++) {
            line(layer, x + i * P(9), cy - P(4), x + i * P(9), cy + P(6), P(3), color);
        }
        dot(layer, x + P(6), cy - P(18), P(5), color);
        break;
    case 12:  // Ben (reed, maize): two posts under a roof
        line(layer, x - P(12), cy - P(8), x - P(12), cy + P(22), P(6), color);
        line(layer, x + P(12), cy - P(8), x + P(12), cy + P(22), P(6), color);
        line(layer, x - P(24), cy - P(10), x + P(24), cy - P(10), P(5), color);
        line(layer, x - P(16), cy - P(22), x + P(16), cy - P(22), P(4), color);
        break;
    case 13:  // Ix (jaguar): spots
        dot(layer, x, cy - P(14), P(6), color);
        dot(layer, x - P(14), cy + P(10), P(6), color);
        dot(layer, x + P(14), cy + P(10), P(6), color);
        arc(layer, x - P(18), cy - P(16), P(4), 0, 360, P(2.5f), color);
        arc(layer, x + P(18), cy - P(16), P(4), 0, 360, P(2.5f), color);
        arc(layer, x, cy + P(22), P(4), 0, 360, P(2.5f), color);
        break;
    case 14:  // Men (eagle): an eye and a hooked beak
        arc(layer, x - P(6), cy - P(4), P(12), 0, 360, P(4), color);
        dot(layer, x - P(6), cy - P(4), P(4), color);
        arc(layer, x + P(10), cy + P(6), P(14), 270, 90, P(5), color);
        line(layer, x - P(20), cy + P(20), x + P(10), cy + P(20), P(4), color);
        break;
    case 15:  // Kib (wax, vulture): nested shells
        for (int i = 0; i < 3; i++) {
            arc(layer, x, cy + P(18), P(10 + i * 9), 180, 360, P(4), color);
        }
        break;
    case 16:  // Kaban (earth): a curl and a strand
        arc(layer, x - P(4), cy - P(4), P(14), 90, 0, P(5), color);
        arc(layer, x - P(4), cy - P(4), P(5), 0, 360, P(3), color);
        line(layer, x + P(14), cy + P(12), x + P(22), cy + P(22), P(4), color);
        dot(layer, x - P(18), cy + P(18), P(4), color);
        break;
    case 17:  // Etz'nab (flint): crossed flaking lines
        line(layer, x - P(20), cy - P(20), x + P(20), cy + P(20), P(5), color);
        line(layer, x + P(20), cy - P(20), x - P(20), cy + P(20), P(5), color);
        line(layer, x - P(6), cy - P(22), x + P(6), cy - P(22), P(3), color);
        line(layer, x - P(6), cy + P(22), x + P(6), cy + P(22), P(3), color);
        line(layer, x - P(24), cy - P(6), x - P(24), cy + P(6), P(3), color);
        line(layer, x + P(24), cy - P(6), x + P(24), cy + P(6), P(3), color);
        break;
    case 18:  // Kawak (storm): a cloud of rings under a rain curl
        arc(layer, x, cy - P(8), P(18), 200, 340, P(4), color);
        arc(layer, x - P(11), cy + P(10), P(7), 0, 360, P(3.5f), color);
        arc(layer, x + P(11), cy + P(10), P(7), 0, 360, P(3.5f), color);
        arc(layer, x, cy - P(4), P(7), 0, 360, P(3.5f), color);
        break;
    case 19:  // Ajaw (lord): a face with round eyes and mouth
        arc(layer, x, cy, P(25), 0, 360, P(3), color);
        dot(layer, x - P(10), cy - P(8), P(5), color);
        dot(layer, x + P(10), cy - P(8), P(5), color);
        arc(layer, x, cy + P(11), P(6), 0, 360, P(4), color);
        break;
    default:
        break;
    }
#undef P
}

// A month sign: a squarer frame without the pedestal, and the sign inside. Coordinates in
// units of box/100 from the center.
static void month_sign(lv_layer_t *layer, int month, float x, float y, float box, uint32_t color)
{
    float s = box / 100.0f;
#define P(v) ((v) * s)
    frame(layer, x - P(46), y - P(46), x + P(46), y + P(46), P(20), P(3.5f), color, LV_OPA_TRANSP);
    float cy = y;
    switch (month) {
    case 0:  // Pop (mat): a woven lattice
        for (int i = -1; i <= 1; i++) {
            line(layer, x - P(26), cy + i * P(13), x + P(26), cy + i * P(13), P(4), color);
            line(layer, x + i * P(13), cy - P(26), x + i * P(13), cy + P(26), P(4), color);
        }
        break;
    case 1:  // Wo (black): a dark disc in a ring
        arc(layer, x, cy, P(24), 0, 360, P(4), color);
        dot(layer, x, cy, P(13), color);
        break;
    case 2:  // Sip: a band of zigzags
        for (int i = 0; i < 4; i++) {
            float x0 = x - P(28) + i * P(14);
            line(layer, x0, cy + P(8), x0 + P(7), cy - P(8), P(4), color);
            line(layer, x0 + P(7), cy - P(8), x0 + P(14), cy + P(8), P(4), color);
        }
        line(layer, x - P(28), cy - P(20), x + P(28), cy - P(20), P(4), color);
        line(layer, x - P(28), cy + P(20), x + P(28), cy + P(20), P(4), color);
        break;
    case 3:  // Sots' (bat): spread wings
        arc(layer, x - P(14), cy + P(6), P(14), 180, 360, P(5), color);
        arc(layer, x + P(14), cy + P(6), P(14), 180, 360, P(5), color);
        dot(layer, x, cy + P(14), P(5), color);
        break;
    case 4:  // Sek: a comb, sky over earth
        line(layer, x - P(28), cy - P(8), x + P(28), cy - P(8), P(5), color);
        for (int i = -2; i <= 2; i++) {
            line(layer, x + i * P(12), cy - P(8), x + i * P(12), cy + P(20), P(4), color);
        }
        dot(layer, x, cy - P(22), P(4), color);
        break;
    case 5:  // Xul (tail): a curling tail with spots
        arc(layer, x + P(4), cy, P(20), 90, 340, P(5), color);
        dot(layer, x - P(2), cy - P(2), P(4), color);
        dot(layer, x + P(10), cy + P(6), P(4), color);
        break;
    case 6:  // Yaxk'in (new sun): a four-petalled sun
        for (int i = 0; i < 4; i++) {
            lv_point_precise_t c = {x + P(14) * (i == 1 ? 1 : i == 3 ? -1 : 0),
                                    cy + P(14) * (i == 2 ? 1 : i == 0 ? -1 : 0)};
            arc(layer, c.x, c.y, P(10), 0, 360, P(3.5f), color);
        }
        dot(layer, x, cy, P(5), color);
        break;
    case 7:  // Mol (gathering water): a drop over a basin
        arc(layer, x, cy - P(8), P(12), 0, 360, P(4), color);
        dot(layer, x, cy - P(8), P(4), color);
        arc(layer, x, cy + P(4), P(24), 30, 150, P(4), color);
        break;
    case 8:  // Ch'en (cave, well): an opening with dots inside
        arc(layer, x, cy + P(14), P(24), 180, 360, P(5), color);
        line(layer, x - P(26), cy + P(14), x - P(26), cy + P(26), P(5), color);
        line(layer, x + P(26), cy + P(14), x + P(26), cy + P(26), P(5), color);
        dot(layer, x - P(8), cy + P(10), P(4), color);
        dot(layer, x + P(8), cy + P(10), P(4), color);
        break;
    case 9:  // Yax (green, new): stacked arcs on a stem
        for (int i = 0; i < 3; i++) {
            arc(layer, x, cy - P(4) + i * P(10), P(18 - i * 4), 200, 340, P(4), color);
        }
        line(layer, x, cy + P(14), x, cy + P(28), P(4), color);
        break;
    case 10:  // Sak (white): a flower of rings
        arc(layer, x, cy, P(8), 0, 360, P(4), color);
        for (int i = 0; i < 6; i++) {
            float a = i * (float)M_PI / 3;
            arc(layer, x + cosf(a) * P(20), cy + sinf(a) * P(20), P(5), 0, 360, P(3), color);
        }
        break;
    case 11:  // Keh (deer, red): an ear and antler
        line(layer, x - P(16), cy + P(22), x, cy - P(24), P(5), color);
        line(layer, x, cy - P(24), x + P(16), cy + P(22), P(5), color);
        line(layer, x - P(6), cy - P(4), x + P(18), cy - P(16), P(4), color);
        dot(layer, x, cy + P(10), P(4), color);
        break;
    case 12:  // Mak (cover): a lid over a vessel
        line(layer, x - P(26), cy - P(14), x + P(26), cy - P(14), P(6), color);
        frame(layer, x - P(18), cy - P(4), x + P(18), cy + P(24), P(6), P(4), color, LV_OPA_TRANSP);
        line(layer, x, cy - P(26), x, cy - P(14), P(4), color);
        break;
    case 13:  // K'ank'in (yellow sun): the k'an cross with sun rays
        line(layer, x, cy - P(16), x, cy + P(16), P(5), color);
        line(layer, x - P(16), cy, x + P(16), cy, P(5), color);
        for (int i = 0; i < 4; i++) {
            float a = (float)M_PI / 4 + i * (float)M_PI / 2;
            dot(layer, x + cosf(a) * P(24), cy + sinf(a) * P(24), P(4), color);
        }
        break;
    case 14:  // Muwan (owl): two big eyes
        arc(layer, x - P(14), cy - P(4), P(11), 0, 360, P(4), color);
        arc(layer, x + P(14), cy - P(4), P(11), 0, 360, P(4), color);
        dot(layer, x - P(14), cy - P(4), P(4), color);
        dot(layer, x + P(14), cy - P(4), P(4), color);
        line(layer, x - P(5), cy + P(16), x + P(5), cy + P(16), P(4), color);
        break;
    case 15:  // Pax (drum): a drum with a skin and lacing
        frame(layer, x - P(20), cy - P(22), x + P(20), cy + P(24), P(5), P(4), color, LV_OPA_TRANSP);
        line(layer, x - P(26), cy - P(22), x + P(26), cy - P(22), P(5), color);
        line(layer, x - P(8), cy - P(14), x - P(8), cy + P(16), P(3), color);
        line(layer, x + P(8), cy - P(14), x + P(8), cy + P(16), P(3), color);
        break;
    case 16:  // K'ayab (turtle): a shell with plates
        arc(layer, x, cy + P(12), P(26), 180, 360, P(4), color);
        line(layer, x - P(28), cy + P(12), x + P(28), cy + P(12), P(4), color);
        line(layer, x - P(10), cy - P(12), x - P(10), cy + P(12), P(3), color);
        line(layer, x + P(10), cy - P(12), x + P(10), cy + P(12), P(3), color);
        line(layer, x - P(22), cy - P(1), x + P(22), cy - P(1), P(3), color);
        break;
    case 17:  // Kumk'u (granary): stacked domes
        for (int i = 0; i < 3; i++) {
            arc(layer, x, cy + P(26) - i * P(14), P(24 - i * 7), 180, 360, P(4), color);
        }
        break;
    default:  // Wayeb' (the five unlucky days): a crossed band
        frame(layer, x - P(24), cy - P(10), x + P(24), cy + P(10), P(4), P(4), color, LV_OPA_TRANSP);
        line(layer, x - P(20), cy - P(24), x + P(20), cy + P(24), P(4), color);
        line(layer, x + P(20), cy - P(24), x - P(20), cy + P(24), P(4), color);
        break;
    }
#undef P
}

// Simulator only: show every sign with its name, to check the drawings.
static int s_sheet;  // 0: the face; 1: day signs; 2: month signs
void face_maya_show_sheet(int page);
void face_maya_show_sheet(int page)
{
    s_sheet = page;
}

static void draw_sheet(lv_layer_t *layer, const lv_area_t *o)
{
    int n = s_sheet == 1 ? MAYA_DAY_NAMES : MAYA_MONTHS;
    for (int i = 0; i < n; i++) {
        float x = o->x1 + FACE_CX + (i % 5 - 2) * 68, y = o->y1 + FACE_CY - 132 + (i / 5) * 80;
        if (s_sheet == 1) {
            sign(layer, i, x, y, 54, C_STONE);
            text(layer, maya_day_name[i], x, y + 36, &lv_font_montserrat_14, C_DIM);
        } else {
            month_sign(layer, i, x, y - 4, 48, C_OCHRE);
            text(layer, maya_month_name[i], x, y + 36, &lv_font_montserrat_14, C_DIM);
        }
    }
}

// --- The face

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(s_obj, &o);
    float cx = o.x1 + FACE_CX, cy = o.y1 + FACE_CY;
    if (s_sheet) {
        draw_sheet(layer, &o);
        return;
    }

    // Stone band under the signs, and a thin line inside the numbers.
    arc(layer, cx, cy, R_SIGN - 34, 0, 360, 68, C_BAND);
    arc(layer, cx, cy, R_NUM - 30, 0, 360, 2, C_BAND);

    // Fixed rings; today's sign and number lit in Maya blue.
    for (int day = 0; day < MAYA_DAY_NAMES; day++) {
        lv_point_precise_t p = face_polar(&o, day / (float)MAYA_DAY_NAMES, R_SIGN);
        bool today = day == s_m.tz_name;
        if (today) {
            frame(layer, p.x - 31, p.y - 32, p.x + 31, p.y + 31, 14, 3, C_TODAY, LV_OPA_20);
        }
        sign(layer, day, p.x, p.y, SIGN, today ? C_STONE : C_DIM);
    }
    for (int n = 1; n <= 13; n++) {
        lv_point_precise_t p = face_polar(&o, (n - 1) / 13.0f, R_NUM);
        bool today = n == s_m.tz_number;
        if (today) {
            frame(layer, p.x - 22, p.y - 20, p.x + 22, p.y + 20, 12, 3, C_TODAY, LV_OPA_20);
        }
        numeral(layer, p.x, p.y, n, 26, today ? C_STONE : C_DIM);
    }

    // Haab': month sign and day number, then the Calendar Round in words.
    month_sign(layer, s_m.haab_month, cx - 28, cy - 62, 44, C_STONE);
    numeral(layer, cx + 28, cy - 62, s_m.haab_day, 30, C_STONE);
    text(layer, s_haab, cx, cy - 24, &lv_font_montserrat_20, C_STONE);

    // Time: hours and minutes in bar-and-dot, digits below.
    vigesimal(layer, cx - 34, cy + 22, s_tm.tm_hour, 30, C_OCHRE);
    vigesimal(layer, cx + 34, cy + 22, s_tm.tm_min, 30, C_OCHRE);
    dot(layer, cx, cy + 15, 2.5f, C_OCHRE);
    dot(layer, cx, cy + 29, 2.5f, C_OCHRE);
    text(layer, s_time, cx, cy + 62, &lv_font_montserrat_20, C_STONE);

    text(layer, s_lc, cx, cy + 92, &lv_font_montserrat_14, C_DIM);
}

static void create(lv_obj_t *screen)
{
    s_minute = -1;
    lv_obj_set_style_bg_color(screen, lv_color_hex(C_BG), 0);
    s_obj = lv_obj_create(screen);
    lv_obj_remove_style_all(s_obj);
    lv_obj_set_size(s_obj, FACE_SIZE, FACE_SIZE);
    lv_obj_center(s_obj);
    lv_obj_add_event_cb(s_obj, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
}

static void update(const struct tm *now, int millis)
{
    (void)millis;
    if (now->tm_min == s_minute) {
        return;
    }
    s_minute = now->tm_min;
    s_tm = *now;
    maya_from_gregorian(now->tm_year + 1900, now->tm_mon + 1, now->tm_mday, &s_m);
    snprintf(s_haab, sizeof(s_haab), "%d %s  %d %s", s_m.tz_number % 100, maya_day_name[s_m.tz_name],
             s_m.haab_day % 100, maya_month_name[s_m.haab_month]);
    snprintf(s_time, sizeof(s_time), "%02d:%02d", now->tm_hour % 24, now->tm_min % 60);
    snprintf(s_lc, sizeof(s_lc), "%d.%d.%d.%d.%d    G%d", s_m.baktun % 100, s_m.katun % 100,
             s_m.tun % 100, s_m.winal % 100, s_m.kin % 100, s_m.lord % 10);
    lv_obj_invalidate(s_obj);
}

static void destroy(void)
{
    s_obj = NULL;
}

const clock_face_t face_maya = {
    .name = "maya",
    .title = "Maya calendar",
    .period_ms = 1000,
    .create = create,
    .update = update,
    .destroy = destroy,
};
