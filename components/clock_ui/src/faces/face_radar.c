// Not a clock: a live aircraft radar centered on home (optionally with a rotating sweep).
// Aircraft arrive through radar.h (fetched from adsb.fi on the device) and are
// dead-reckoned between updates. Swipe up/down to change the range; the time sits at the top.
//
// Drawing is incremental like the other faces: every frame invalidates only the
// sweep wedge, and four times a second each aircraft's old and new boxes.
#include "../clock_face.h"
#include "radar.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- Look ---------------------------------------------------------------------

#define COL_BG 0x03100C
#define COL_RING 0x124434
#define COL_SPOKE 0x0B2A20
#define COL_TEXT 0x4FA584
#define COL_SWEEP 0x6BFFC2

// Rotating sweep with afterglow. Off by default: redrawing the sweep 30 times a
// second keeps the LVGL task so busy that touch gets sluggish, and it's distracting.
#define RADAR_SWEEP 0

#define R_PX 212          // outer range ring radius
#define RIM_PX 225        // where out-of-range aircraft are marked, and N/E/S/W
#define SWEEP_MS 6000     // one revolution
#define SWEEP_TRAIL 0.10f // wedge behind the sweep line, in turns
#define LAYOUT_MS 250     // how often aircraft are re-positioned
#define VEC_PX_PER_KT 0.08f
#define LABEL_MAX 8       // only the nearest aircraft get a callsign tag
#define STALE_MS 60000    // data older than this is reported as missing
#define FLASH_MS 1200     // how long the new range is shown after a swipe

// Range presets (outer ring, km). Three rings each, so every ring is a whole number.
static const int RANGES_KM[] = {15, 30, 60, 120, 240};
#define RANGE_COUNT ((int)(sizeof(RANGES_KM) / sizeof(RANGES_KM[0])))

// --- Feed (radar.h) -------------------------------------------------------------

static struct {
    double lat, lon;
    bool has_location;
    volatile int range_idx;
    volatile uint32_t generation;
    volatile bool wanted;
    radar_aircraft_t ac[RADAR_MAX_AIRCRAFT];
    int count;
    bool received;
    uint32_t recv_tick;
    char status[40];
} s_feed = {.range_idx = 1};

static bool s_dirty;  // traffic or range changed: lay out again now

void radar_configure(double lat, double lon, int range_km)
{
    s_feed.lat = lat;
    s_feed.lon = lon;
    s_feed.has_location = !(lat == 0.0 && lon == 0.0) && fabs(lat) <= 90.0 && fabs(lon) <= 180.0;
    int best = 0;
    for (int i = 1; i < RANGE_COUNT; i++) {
        if (abs(RANGES_KM[i] - range_km) < abs(RANGES_KM[best] - range_km)) {
            best = i;
        }
    }
    s_feed.range_idx = best;
}

void radar_set_traffic(const radar_aircraft_t *aircraft, int count)
{
    if (count > RADAR_MAX_AIRCRAFT) {
        count = RADAR_MAX_AIRCRAFT;
    }
    memcpy(s_feed.ac, aircraft, sizeof(*aircraft) * (size_t)count);
    s_feed.count = count;
    s_feed.received = true;
    s_feed.recv_tick = lv_tick_get();
    s_feed.status[0] = '\0';
    s_dirty = true;
}

void radar_set_status(const char *msg)
{
    snprintf(s_feed.status, sizeof(s_feed.status), "%s", msg ? msg : "");
}

bool radar_wanted(void) { return s_feed.wanted; }
bool radar_has_location(void) { return s_feed.has_location; }
uint32_t radar_generation(void) { return s_feed.generation; }
int radar_range_km(void) { return RANGES_KM[s_feed.range_idx]; }

void radar_location(double *lat, double *lon)
{
    *lat = s_feed.lat;
    *lon = s_feed.lon;
}

float radar_fetch_radius_km(void)
{
    // A bit beyond the outer ring, so aircraft about to enter show up on the rim.
    return RANGES_KM[s_feed.range_idx] * 1.5f;
}

// --- Face -------------------------------------------------------------------------

typedef struct {
    lv_point_t p;            // screen position
    lv_point_t vec;          // end of the speed leader
    float heading;           // radians, 0 = up
    bool has_heading, rim;
    lv_color_t color;
    lv_opa_t opa;            // brightness from the sweep's afterglow
    bool labelled;
    char label[28];
    lv_area_t label_area;
    lv_area_t box;           // everything this blip draws, for invalidation
} blip_t;

static lv_obj_t *s_canvas, *s_time, *s_info, *s_flash;
static uint32_t s_flash_tick;
static blip_t s_blips[RADAR_MAX_AIRCRAFT];
static int s_nblips;
static uint32_t s_layout_tick;
#if RADAR_SWEEP
static lv_area_t s_sweep_box;
static float s_sweep;  // current sweep angle, turns
#endif
static int s_min = -1;
static char s_info_text[48];

static lv_area_t origin(void)
{
    lv_area_t o;
    lv_obj_get_coords(s_canvas, &o);
    return o;
}

#if RADAR_SWEEP
static float frac(float x) { return x - floorf(x); }
#endif

// Altitude colour: amber near the ground through green to cyan and violet up high.
static lv_color_t alt_color(int32_t ft)
{
    static const struct { int32_t ft; uint32_t rgb; } RAMP[] = {
        {0, 0xFFA040}, {5000, 0xFFE070}, {15000, 0x8CFF7A}, {28000, 0x5CE1FF}, {40000, 0xB79CFF},
    };
    const int n = (int)(sizeof(RAMP) / sizeof(RAMP[0]));
    if (ft == RADAR_ALT_UNKNOWN) {
        return lv_color_hex(0xB0B8B4);
    }
    if (ft <= RAMP[0].ft) {
        return lv_color_hex(RAMP[0].rgb);
    }
    for (int i = 1; i < n; i++) {
        if (ft < RAMP[i].ft) {
            int32_t mix = (int32_t)(255 * (ft - RAMP[i - 1].ft) / (RAMP[i].ft - RAMP[i - 1].ft));
            return lv_color_mix(lv_color_hex(RAMP[i].rgb), lv_color_hex(RAMP[i - 1].rgb), (uint8_t)mix);
        }
    }
    return lv_color_hex(RAMP[n - 1].rgb);
}

static void format_alt(char *buf, size_t len, int32_t ft)
{
    if (ft == RADAR_ALT_UNKNOWN) {
        buf[0] = '\0';
    } else if (ft <= 0) {
        snprintf(buf, len, "GND");
    } else if (ft >= 18000) {
        snprintf(buf, len, "FL%03d", (int)((ft + 50) / 100));
    } else {
        snprintf(buf, len, "%d ft", (int)((ft + 50) / 100 * 100));
    }
}

static void area_union(lv_area_t *a, const lv_area_t *b)
{
    a->x1 = LV_MIN(a->x1, b->x1);
    a->y1 = LV_MIN(a->y1, b->y1);
    a->x2 = LV_MAX(a->x2, b->x2);
    a->y2 = LV_MAX(a->y2, b->y2);
}

static lv_area_t point_box(lv_point_t p, int32_t r)
{
    lv_area_t a = {p.x - r, p.y - r, p.x + r, p.y + r};
    return a;
}

#if RADAR_SWEEP
// Bounding box of the sweep wedge (line plus fading trail) at angle `turns`.
static lv_area_t sweep_box(const lv_area_t *o, float turns)
{
    lv_area_t box = {o->x1 + FACE_CX, o->y1 + FACE_CY, o->x1 + FACE_CX, o->y1 + FACE_CY};
    for (int i = 0; i <= 8; i++) {
        lv_point_precise_t p = face_polar(o, turns - SWEEP_TRAIL * i / 8.0f, R_PX);
        lv_area_t a = point_box((lv_point_t){(int32_t)p.x, (int32_t)p.y}, 4);
        area_union(&box, &a);
    }
    return box;
}
#endif

static bool areas_touch(const lv_area_t *a, const lv_area_t *b)
{
    return a->x1 <= b->x2 && a->x2 >= b->x1 && a->y1 <= b->y2 && a->y2 >= b->y1;
}

// Does `a` cover the time or status text (with a small margin), or a tag already placed
// among the first `count` blips?
static bool overlaps_text(const lv_area_t *a, int count)
{
    for (int i = 0; i < count; i++) {
        if (s_blips[i].label[0]) {
            lv_area_t t = s_blips[i].label_area;
            lv_area_increase(&t, 3, 1);
            if (areas_touch(a, &t)) {
                return true;
            }
        }
    }
    lv_obj_t *const labels[] = {s_time, s_info};
    for (int i = 0; i < 2; i++) {
        lv_area_t t;
        lv_obj_get_coords(labels[i], &t);
        lv_area_increase(&t, 4, 4);
        if (lv_area_get_width(&t) > 8 + 20 && areas_touch(a, &t)) {
            return true;
        }
    }
    return false;
}

static void layout(void)
{
    lv_area_t o = origin();
    const float range = (float)RANGES_KM[s_feed.range_idx];
    const float px_per_km = R_PX / range;
    const double coslat = cos(s_feed.lat * M_PI / 180.0);
    const float elapsed_s = lv_tick_elaps(s_feed.recv_tick) / 1000.0f;
    const lv_font_t *font = &lv_font_montserrat_14;

    for (int i = 0; i < s_nblips; i++) {
        lv_obj_invalidate_area(s_canvas, &s_blips[i].box);
    }

    // Project and dead-reckon every aircraft; remember the distances to pick labels.
    float dist[RADAR_MAX_AIRCRAFT];
    int n = s_feed.received ? s_feed.count : 0;
    for (int i = 0; i < n; i++) {
        const radar_aircraft_t *ac = &s_feed.ac[i];
        blip_t *b = &s_blips[i];
        float x = (float)((ac->lon - s_feed.lon) * 111.320 * coslat);
        float y = (float)((ac->lat - s_feed.lat) * 110.574);
        b->has_heading = !isnan(ac->track_deg);
        b->heading = b->has_heading ? ac->track_deg * (float)M_PI / 180.0f : 0.0f;
        float gs = isnan(ac->gs_kt) ? 0.0f : ac->gs_kt;
        if (b->has_heading && gs > 0.0f) {
            float t = LV_MIN(ac->age_s + elapsed_s, 60.0f);
            float d = gs * 1.852f / 3600.0f * t;
            x += sinf(b->heading) * d;
            y += cosf(b->heading) * d;
        }
        dist[i] = sqrtf(x * x + y * y);
        b->rim = dist[i] > range;
        float bearing = atan2f(x, y) / (2.0f * (float)M_PI);
        if (b->rim) {
            lv_point_precise_t p = face_polar(&o, bearing, RIM_PX);
            b->p = (lv_point_t){(int32_t)p.x, (int32_t)p.y};
        } else {
            b->p = (lv_point_t){o.x1 + FACE_CX + (int32_t)lroundf(x * px_per_km),
                                o.y1 + FACE_CY - (int32_t)lroundf(y * px_per_km)};
        }
        float lead = b->has_heading && !b->rim ? gs * VEC_PX_PER_KT : 0.0f;
        b->vec = (lv_point_t){b->p.x + (int32_t)lroundf(sinf(b->heading) * lead),
                              b->p.y - (int32_t)lroundf(cosf(b->heading) * lead)};
        // Afterglow: brightest just after the sweep passes, fading over a revolution.
#if RADAR_SWEEP
        b->opa = (lv_opa_t)(255 - (int)(frac(s_sweep - bearing) * 150.0f));
#else
        (void)bearing;
        b->opa = 255;
#endif
        b->color = alt_color(ac->alt_ft);
        b->labelled = false;
        b->label[0] = '\0';
    }

    // Label the nearest few aircraft inside the range.
    for (int k = 0; k < LABEL_MAX; k++) {
        int best = -1;
        for (int i = 0; i < n; i++) {
            if (!s_blips[i].rim && !s_blips[i].labelled && (best < 0 || dist[i] < dist[best])) {
                best = i;
            }
        }
        if (best < 0) {
            break;
        }
        const radar_aircraft_t *ac = &s_feed.ac[best];
        blip_t *b = &s_blips[best];
        char alt[12];
        format_alt(alt, sizeof(alt), ac->alt_ft);
        const char *name = ac->callsign[0] ? ac->callsign : ac->type;
        char tag[sizeof(b->label)];
        snprintf(tag, sizeof(tag), "%s\n%s%s%s", name, alt, alt[0] && ac->type[0] ? "  " : "",
                 ac->callsign[0] ? ac->type : "");
        lv_point_t size;
        lv_text_get_size(&size, tag, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        // Right of the aircraft if it fits, else left; skip the tag if both would sit
        // under the time or status text or on another tag.
        b->labelled = true;  // also marks it as considered, so the loop moves on
        b->label[0] = '\0';
        const int32_t sides[2] = {b->p.x + 10, b->p.x - 10 - size.x};
        for (int side = 0; side < 2; side++) {
            int32_t lx = sides[side];
            lv_area_t a = {lx, b->p.y - size.y / 2, lx + size.x - 1, b->p.y - size.y / 2 + size.y - 1};
            if (a.x2 > o.x1 + FACE_CX + R_PX || a.x1 < o.x1 + FACE_CX - R_PX || overlaps_text(&a, n)) {
                continue;
            }
            b->label_area = a;
            snprintf(b->label, sizeof(b->label), "%s", tag);
            break;
        }
    }
    for (int i = 0; i < n; i++) {
        s_blips[i].labelled = s_blips[i].labelled && s_blips[i].label[0];
    }

    for (int i = 0; i < n; i++) {
        blip_t *b = &s_blips[i];
        b->box = point_box(b->p, 10);
        lv_area_t v = point_box(b->vec, 3);
        area_union(&b->box, &v);
        if (b->labelled) {
            area_union(&b->box, &b->label_area);
        }
        lv_obj_invalidate_area(s_canvas, &b->box);
    }
    s_nblips = n;
    s_layout_tick = lv_tick_get();
    s_dirty = false;
}

static void draw_scope(lv_layer_t *layer, const lv_area_t *o)
{
    const lv_point_t c = {o->x1 + FACE_CX, o->y1 + FACE_CY};
    const int range = RANGES_KM[s_feed.range_idx];

    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center = c;
    arc.start_angle = 0;
    arc.end_angle = 360;
    arc.width = 1;
    arc.color = lv_color_hex(COL_RING);
    for (int k = 1; k <= 3; k++) {
        arc.radius = (uint16_t)(R_PX * k / 3);
        lv_draw_arc(layer, &arc);
    }

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.width = 1;
    line.color = lv_color_hex(COL_SPOKE);
    for (int k = 0; k < 4; k++) {
        line.p1 = face_polar(o, k / 4.0f, 10);
        line.p2 = face_polar(o, k / 4.0f, R_PX);
        lv_draw_line(layer, &line);
    }
    line.color = lv_color_hex(COL_RING);
    for (int k = 0; k < 36; k++) {
        line.p1 = face_polar(o, k / 36.0f, R_PX - (k % 3 == 0 ? 7 : 4));
        line.p2 = face_polar(o, k / 36.0f, R_PX);
        lv_draw_line(layer, &line);
    }

    lv_draw_label_dsc_t text;
    lv_draw_label_dsc_init(&text);
    text.font = &lv_font_montserrat_14;
    text.color = lv_color_hex(COL_TEXT);
    text.align = LV_TEXT_ALIGN_CENTER;
    static const char *const COMPASS[] = {"N", "E", "S", "W"};
    for (int k = 0; k < 4; k++) {
        lv_point_precise_t p = face_polar(o, k / 4.0f, RIM_PX + 2);
        lv_area_t a = {(int32_t)p.x - 10, (int32_t)p.y - 8, (int32_t)p.x + 10, (int32_t)p.y + 8};
        text.text = COMPASS[k];
        lv_draw_label(layer, &text, &a);
    }

    // Ring distances along the south-east diagonal.
    static char ring_text[3][12];
    text.color = lv_color_hex(COL_RING);
    text.align = LV_TEXT_ALIGN_LEFT;
    for (int k = 1; k <= 3; k++) {
        snprintf(ring_text[k - 1], sizeof(ring_text[0]), "%d", range * k / 3);
        lv_point_precise_t p = face_polar(o, 0.375f, R_PX * k / 3.0f);
        lv_area_t a = {(int32_t)p.x + 3, (int32_t)p.y + 1, (int32_t)p.x + 43, (int32_t)p.y + 17};
        text.text = ring_text[k - 1];
        lv_draw_label(layer, &text, &a);
    }

    // Home.
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.radius = LV_RADIUS_CIRCLE;
    dot.bg_color = lv_color_hex(COL_TEXT);
    lv_area_t home = point_box(c, 2);
    lv_draw_rect(layer, &dot, &home);
}

#if RADAR_SWEEP
static void draw_sweep(lv_layer_t *layer, const lv_area_t *o)
{
    // Fading wedge: three stacked translucent pie slices of decreasing width, then the line.
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center = (lv_point_t){o->x1 + FACE_CX, o->y1 + FACE_CY};
    arc.radius = R_PX;
    arc.width = R_PX;
    arc.color = lv_color_hex(COL_SWEEP);
    arc.opa = 22;
    int32_t end = (int32_t)lroundf(s_sweep * 360.0f) - 90;
    static const float SLICES[] = {1.0f, 0.45f, 0.15f};
    for (int k = 0; k < 3; k++) {
        int32_t span = (int32_t)lroundf(SWEEP_TRAIL * SLICES[k] * 360.0f);
        arc.start_angle = (end - span + 720) % 360;
        arc.end_angle = (end + 720) % 360;
        lv_draw_arc(layer, &arc);
    }

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.width = 2;
    line.color = lv_color_hex(COL_SWEEP);
    line.opa = 200;
    line.p1 = face_polar(o, s_sweep, 0);
    line.p2 = face_polar(o, s_sweep, R_PX);
    lv_draw_line(layer, &line);
}
#endif

static void draw_blip(lv_layer_t *layer, const blip_t *b, lv_color_t bg)
{
    lv_color_t col = lv_color_mix(b->color, bg, b->opa);
    if (b->rim) {
        lv_draw_rect_dsc_t dot;
        lv_draw_rect_dsc_init(&dot);
        dot.radius = LV_RADIUS_CIRCLE;
        dot.bg_color = lv_color_mix(b->color, bg, 150);
        lv_area_t a = point_box(b->p, 2);
        lv_draw_rect(layer, &dot, &a);
        return;
    }

    if (b->vec.x != b->p.x || b->vec.y != b->p.y) {
        lv_draw_line_dsc_t line;
        lv_draw_line_dsc_init(&line);
        line.width = 1;
        line.color = lv_color_mix(b->color, bg, 150);
        line.p1 = (lv_point_precise_t){b->p.x, b->p.y};
        line.p2 = (lv_point_precise_t){b->vec.x, b->vec.y};
        lv_draw_line(layer, &line);
    }

    if (b->has_heading) {
        // Notched chevron pointing along the track (two triangles sharing the spine).
        float s = sinf(b->heading), c = cosf(b->heading);
        static const float SHAPE[2][3][2] = {  // x right, y down, nose up
            {{0, -9}, {6, 7}, {0, 3}},
            {{0, -9}, {0, 3}, {-6, 7}},
        };
        lv_draw_triangle_dsc_t tri;
        lv_draw_triangle_dsc_init(&tri);
        tri.color = col;
        for (int h = 0; h < 2; h++) {
            for (int k = 0; k < 3; k++) {
                float x = SHAPE[h][k][0], y = SHAPE[h][k][1];
                tri.p[k].x = b->p.x + (x * c - y * s);
                tri.p[k].y = b->p.y + (x * s + y * c);
            }
            lv_draw_triangle(layer, &tri);
        }
    } else {
        lv_draw_rect_dsc_t dot;
        lv_draw_rect_dsc_init(&dot);
        dot.radius = LV_RADIUS_CIRCLE;
        dot.bg_color = col;
        lv_area_t a = point_box(b->p, 4);
        lv_draw_rect(layer, &dot, &a);
    }

    if (b->labelled) {
        lv_draw_label_dsc_t text;
        lv_draw_label_dsc_init(&text);
        text.font = &lv_font_montserrat_14;
        text.color = lv_color_mix(b->color, bg, 190);
        text.text = b->label;
        lv_draw_label(layer, &text, &b->label_area);
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    // Not s_canvas: this screen is still drawn during the fade to the next face,
    // after destroy() has cleared it.
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target_obj(e), &o);
    lv_color_t bg = lv_color_hex(COL_BG);

    draw_scope(layer, &o);
#if RADAR_SWEEP
    draw_sweep(layer, &o);
#endif
    for (int i = 0; i < s_nblips; i++) {
        draw_blip(layer, &s_blips[i], bg);
    }
}

// Vertical swipe changes the range: up shows a wider area, down zooms in.
static void gesture(lv_dir_t dir)
{
    int idx = s_feed.range_idx;
    if (dir == LV_DIR_TOP && idx < RANGE_COUNT - 1) {
        idx++;
    } else if (dir == LV_DIR_BOTTOM && idx > 0) {
        idx--;
    }
    if (idx != s_feed.range_idx) {
        s_feed.range_idx = idx;
        s_feed.generation++;
        s_dirty = true;
        lv_obj_invalidate(s_canvas);
    }

    // Immediate feedback, also at either end of the scale: the range, large, for a moment
    // (aircraft for a wider area follow once the next fetch arrives).
    lv_label_set_text_fmt(s_flash, "%d km", RANGES_KM[s_feed.range_idx]);
    lv_obj_remove_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
    s_flash_tick = lv_tick_get();
}

static lv_obj_t *make_label(lv_obj_t *screen, const lv_font_t *font, int32_t y)
{
    lv_obj_t *l = lv_label_create(screen);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(COL_TEXT), 0);
    lv_obj_set_style_text_letter_space(l, 2, 0);
    // Dark pill, so it stays readable when aircraft pass underneath.
    lv_obj_set_style_bg_color(l, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(l, 210, 0);
    lv_obj_set_style_radius(l, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(l, 10, 0);
    lv_obj_set_style_pad_ver(l, 2, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    lv_label_set_text(l, "");
    return l;
}

static void create(lv_obj_t *screen)
{
    lv_obj_set_style_bg_color(screen, lv_color_hex(COL_BG), 0);

    s_canvas = lv_obj_create(screen);
    lv_obj_remove_style_all(s_canvas);
    lv_obj_set_size(s_canvas, FACE_SIZE, FACE_SIZE);
    lv_obj_center(s_canvas);
    lv_obj_add_event_cb(s_canvas, draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    s_time = make_label(screen, &lv_font_montserrat_20, -178);
    s_info = make_label(screen, &lv_font_montserrat_14, 184);
    s_flash = make_label(screen, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_flash, lv_color_hex(COL_SWEEP), 0);
    lv_obj_set_style_pad_hor(s_flash, 24, 0);
    lv_obj_set_style_pad_ver(s_flash, 8, 0);
    lv_obj_set_style_border_color(s_flash, lv_color_hex(COL_RING), 0);
    lv_obj_set_style_border_width(s_flash, 1, 0);
    lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);

    s_nblips = 0;
    s_min = -1;
    s_info_text[0] = '\0';
#if RADAR_SWEEP
    s_sweep_box = (lv_area_t){0, 0, -1, -1};
#endif
    s_dirty = true;
    s_feed.wanted = true;
    s_feed.generation++;  // fetch straight away
}

static void update_info(void)
{
    char buf[sizeof(s_info_text)];
    int range = RANGES_KM[s_feed.range_idx];
    if (!s_feed.has_location) {
        snprintf(buf, sizeof(buf), "Set radar location");
    } else if (s_feed.status[0]) {
        snprintf(buf, sizeof(buf), "%s   %d km", s_feed.status, range);
    } else if (!s_feed.received) {
        snprintf(buf, sizeof(buf), "Scanning   %d km", range);
    } else if (lv_tick_elaps(s_feed.recv_tick) > STALE_MS) {
        snprintf(buf, sizeof(buf), "No recent data   %d km", range);
    } else {
        int inside = 0;
        for (int i = 0; i < s_nblips; i++) {
            inside += !s_blips[i].rim;
        }
        snprintf(buf, sizeof(buf), "%d aircraft   %d km", inside, range);
    }
    if (strcmp(buf, s_info_text) != 0) {
        strcpy(s_info_text, buf);
        lv_label_set_text(s_info, s_info_text);
    }
}

static void update(const struct tm *now, int millis)
{
    (void)millis;
    lv_area_t o = origin();

#if RADAR_SWEEP
    s_sweep = (lv_tick_get() % SWEEP_MS) / (float)SWEEP_MS;
    lv_area_t box = sweep_box(&o, s_sweep);
    if (lv_area_get_width(&s_sweep_box) > 0) {
        lv_obj_invalidate_area(s_canvas, &s_sweep_box);
    }
    lv_obj_invalidate_area(s_canvas, &box);
    s_sweep_box = box;
#else
    (void)o;
#endif

    if (!lv_obj_has_flag(s_flash, LV_OBJ_FLAG_HIDDEN) && lv_tick_elaps(s_flash_tick) > FLASH_MS) {
        lv_obj_add_flag(s_flash, LV_OBJ_FLAG_HIDDEN);
    }

    if (s_dirty || lv_tick_elaps(s_layout_tick) >= LAYOUT_MS) {
        layout();
        update_info();
    }

    if (now->tm_min != s_min) {
        s_min = now->tm_min;
        lv_label_set_text_fmt(s_time, "%02d:%02d", now->tm_hour, now->tm_min);
    }
}

static void destroy(void)
{
    s_feed.wanted = false;
    s_canvas = s_time = s_info = s_flash = NULL;
}

const clock_face_t face_radar = {
    .name = "radar",
    .title = "Flight radar",
    .period_ms = RADAR_SWEEP ? 33 : 100,
    .create = create,
    .update = update,
    .destroy = destroy,
    .gesture = gesture,
};
