// Christmas face: a snowy night with a decorated tree whose lights twinkle, snow
// falling over everything, the time, and a countdown to Christmas.
//
// The still scene (sky, stars, moon, hills, tree) is drawn once into an RGB565 canvas.
// Lights, the star and snowflakes are drawn on top in an LV_EVENT_DRAW_MAIN callback.
// Each tick invalidates only each flake's old and new spot, plus the tree when the
// lights change, so LVGL redraws small patches instead of the whole frame.
#include "../clock_face.h"

#include <stdbool.h>
#include <stdio.h>

#define TICK_MS 50
#define TWINKLE_TICKS 12  // lights change every 0.6 s
#define FLAKES 24         // keep flakes + tree + labels under LVGL's 32 dirty areas

#define SKY_TOP 0x0A1028
#define SKY_BOTTOM 0x26386E
#define COLOR_TIME 0xFFFFFF
#define COLOR_COUNTDOWN 0xF6D77E
#define COLOR_STAR 0xFFD34D

// The tree's tiers (apex y, base y, half-width at the base), top tier first.
static const struct {
    int apex, base, half;
    uint32_t light, dark;
} TIERS[3] = {
    {206, 288, 50, 0x2E9150, 0x22753F},
    {244, 340, 76, 0x27803F, 0x1C6432},
    {282, 394, 98, 0x1F7038, 0x15552A},
};
#define MOON_X 366
#define MOON_Y 80
#define TREE_X 240
#define STAR_Y 202
// Everything that twinkles: the lights and the star's glow.
static const lv_area_t TREE_AREA = {130, 178, 350, 400};

static const struct {
    int16_t x, y;
} LIGHTS[] = {
    {226, 248}, {252, 256},                                     // top tier
    {206, 274}, {232, 280}, {258, 276}, {280, 270},             //
    {196, 300}, {224, 306}, {252, 308}, {280, 302},             // middle tier
    {178, 326}, {206, 332}, {236, 334}, {266, 332}, {296, 326}, //
    {180, 350}, {212, 356}, {244, 358}, {276, 356}, {304, 350}, // bottom tier
    {158, 378}, {190, 384}, {224, 386}, {258, 386}, {292, 384}, {322, 378},
};
#define LIGHT_COUNT ((int)(sizeof(LIGHTS) / sizeof(LIGHTS[0])))
static const uint32_t LIGHT_COLORS[] = {0xFF4A4A, 0xFFC531, 0x4FB3FF, 0xFF6FD8, 0xFFFFFF};
#define LIGHT_COLOR_COUNT ((int)(sizeof(LIGHT_COLORS) / sizeof(LIGHT_COLORS[0])))

typedef struct {
    float x, y;       // centre (x before the sideways drift)
    float vy;         // pixels per tick
    float amp, phase, dphase;
    int r;            // radius
    lv_opa_t opa;
    lv_area_t drawn;  // where it was last drawn (to erase), if has_drawn
    bool has_drawn;
} flake_t;

static lv_obj_t *s_canvas;
static lv_obj_t *s_overlay;
static lv_obj_t *s_time;
static lv_obj_t *s_countdown;
// Allocated once and kept: an old screen can still be drawn briefly after destroy().
static lv_draw_buf_t *s_buf;
static flake_t s_flakes[FLAKES];
static bool s_lit[LIGHT_COUNT];
static uint8_t s_color[LIGHT_COUNT];
static int s_ticks;
static bool s_star_bright;
static int s_min = -1, s_mday = -1;
static uint32_t s_rng = 1;

static uint32_t rnd(void)
{
    s_rng = s_rng * 1664525u + 1013904223u;
    return s_rng >> 8;
}

static float frand(float lo, float hi)
{
    return lo + (hi - lo) * (float)(rnd() & 0xFFFF) / 65535.0f;
}

// --- The still scene, drawn once into the canvas

static void fill_circle(lv_layer_t *layer, int cx, int cy, int r, uint32_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opa;
    lv_area_t a = {cx - r, cy - r, cx + r, cy + r};
    lv_draw_rect(layer, &d, &a);
}

static void fill_triangle(lv_layer_t *layer, int x0, int y0, int x1, int y1, int x2, int y2, uint32_t color)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.p[0] = (lv_point_precise_t){x0, y0};
    d.p[1] = (lv_point_precise_t){x1, y1};
    d.p[2] = (lv_point_precise_t){x2, y2};
    lv_draw_triangle(layer, &d);
}

static void fill_rect(lv_layer_t *layer, int x1, int y1, int x2, int y2, int radius, uint32_t color, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = radius;
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opa;
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_rect(layer, &d, &a);
}

static uint32_t sky_at(int y)
{
    lv_color_t c = lv_color_mix(lv_color_hex(SKY_BOTTOM), lv_color_hex(SKY_TOP), (uint8_t)(y * 255 / FACE_SIZE));
    return lv_color_to_u32(c) & 0xFFFFFF;
}

// Night sky straight into the buffer, dithered: a plain RGB565 gradient this dark
// shows wide bands.
static void draw_sky(void)
{
    static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const float r0 = (SKY_TOP >> 16) & 0xFF, g0 = (SKY_TOP >> 8) & 0xFF, b0 = SKY_TOP & 0xFF;
    const float r1 = (SKY_BOTTOM >> 16) & 0xFF, g1 = (SKY_BOTTOM >> 8) & 0xFF, b1 = SKY_BOTTOM & 0xFF;
    for (int y = 0; y < FACE_SIZE; y++) {
        float t = (float)y / (FACE_SIZE - 1);
        float r = r0 + (r1 - r0) * t, g = g0 + (g1 - g0) * t, b = b0 + (b1 - b0) * t;
        uint16_t *row = (uint16_t *)(s_buf->data + y * s_buf->header.stride);
        for (int x = 0; x < FACE_SIZE; x++) {
            float d = (BAYER[y & 3][x & 3] + 0.5f) / 16.0f;  // 0..1 threshold
            int R = (int)(r / 8.0f + d), G = (int)(g / 4.0f + d), B = (int)(b / 8.0f + d);
            row[x] = (uint16_t)((LV_MIN(R, 31) << 11) | (LV_MIN(G, 63) << 5) | LV_MIN(B, 31));
        }
    }
}

static void draw_scene(void)
{
    draw_sky();
    lv_layer_t layer;
    lv_canvas_init_layer(s_canvas, &layer);

    // Stars: the same sky every time
    uint32_t keep = s_rng;
    s_rng = 12345;
    for (int i = 0; i < 70; i++) {
        int x = 20 + (int)(rnd() % 440), y = 20 + (int)(rnd() % 330);
        bool big = rnd() % 6 == 0;
        fill_circle(&layer, x, y, big ? 2 : 1, 0xFFFFFF, (lv_opa_t)(90 + rnd() % 140));
    }
    s_rng = keep;

    // Crescent moon: a pale disc with a sky-coloured one over part of it
    fill_circle(&layer, MOON_X, MOON_Y, 20, 0xF4EFD6, LV_OPA_COVER);
    fill_circle(&layer, MOON_X + 9, MOON_Y - 7, 17, sky_at(MOON_Y - 7), LV_OPA_COVER);
    fill_circle(&layer, MOON_X, MOON_Y, 32, 0xF4EFD6, 18);  // glow, over both

    // Snowy hills, far to near
    fill_circle(&layer, 60, 790, 400, 0x8FA6CF, LV_OPA_COVER);
    fill_circle(&layer, 430, 800, 410, 0xB4C5E3, LV_OPA_COVER);
    fill_circle(&layer, 240, 1010, 600, 0xE4EDF8, LV_OPA_COVER);
    fill_rect(&layer, 172, 408, 308, 424, LV_RADIUS_CIRCLE, 0xC3D1E6, LV_OPA_COVER);  // tree's shadow

    // Tree: trunk, then tiers from the bottom up, each with a darker right half and
    // snow along its lower edge
    fill_rect(&layer, 228, 388, 252, 418, 3, 0x5A3A22, LV_OPA_COVER);
    for (int t = 2; t >= 0; t--) {
        int a = TIERS[t].apex, b = TIERS[t].base, h = TIERS[t].half;
        fill_triangle(&layer, TREE_X, a, TREE_X - h, b, TREE_X, b, TIERS[t].light);
        fill_triangle(&layer, TREE_X, a, TREE_X, b, TREE_X + h, b, TIERS[t].dark);
        fill_rect(&layer, TREE_X - h + 4, b - 5, TREE_X + h - 4, b + 3, LV_RADIUS_CIRCLE, 0xEAF2FA, 235);
    }

    lv_canvas_finish_layer(s_canvas, &layer);
}

// --- Lights, star and snow, drawn over the scene

static void draw_star(lv_layer_t *layer, int cx, int cy)
{
    // Ten triangles from the centre: five points and the notches between them.
    const float R = 15, r = 6.5f;
    for (int i = 0; i < 10; i++) {
        float a0 = (float)M_PI * (i / 5.0f) - (float)M_PI / 2, a1 = (float)M_PI * ((i + 1) / 5.0f) - (float)M_PI / 2;
        float r0 = i % 2 ? r : R, r1 = i % 2 ? R : r;
        lv_draw_triangle_dsc_t d;
        lv_draw_triangle_dsc_init(&d);
        d.color = lv_color_hex(COLOR_STAR);
        d.p[0] = (lv_point_precise_t){cx, cy};
        d.p[1] = (lv_point_precise_t){cx + cosf(a0) * r0, cy + sinf(a0) * r0};
        d.p[2] = (lv_point_precise_t){cx + cosf(a1) * r1, cy + sinf(a1) * r1};
        lv_draw_triangle(layer, &d);
    }
}

static void draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(s_overlay, &o);
    int ox = o.x1, oy = o.y1;

    // Star with a glow that breathes
    fill_circle(layer, ox + TREE_X, oy + STAR_Y, 24, COLOR_STAR, s_star_bright ? 46 : 22);
    fill_circle(layer, ox + TREE_X, oy + STAR_Y, 15, COLOR_STAR, s_star_bright ? 60 : 30);
    draw_star(layer, ox + TREE_X, oy + STAR_Y);

    for (int i = 0; i < LIGHT_COUNT; i++) {
        int x = ox + LIGHTS[i].x, y = oy + LIGHTS[i].y;
        uint32_t c = LIGHT_COLORS[s_color[i]];
        if (s_lit[i]) {
            fill_circle(layer, x, y, 9, c, 60);
            fill_circle(layer, x, y, 4, c, LV_OPA_COVER);
            fill_circle(layer, x - 1, y - 1, 1, 0xFFFFFF, 200);
        } else {
            fill_circle(layer, x, y, 3, c, 90);
        }
    }

    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_color_white();
    for (int i = 0; i < FLAKES; i++) {
        if (s_flakes[i].has_drawn) {
            d.bg_opa = s_flakes[i].opa;
            lv_area_t a = s_flakes[i].drawn;
            lv_area_move(&a, ox, oy);
            lv_draw_rect(layer, &d, &a);
        }
    }
}

static void spawn_flake(flake_t *f, bool anywhere)
{
    f->r = 1 + (int)(rnd() % 3);  // 1..3: small ones look further away
    f->vy = 0.7f + f->r * 0.45f + frand(0, 0.3f);
    f->opa = (lv_opa_t)(120 + f->r * 40);
    f->amp = frand(4, 14);
    f->phase = frand(0, 6.28f);
    f->dphase = frand(0.03f, 0.08f);
    f->x = frand(0, FACE_SIZE);
    f->y = anywhere ? frand(0, FACE_SIZE) : -(float)(f->r * 2);
}

static void move_flakes(void)
{
    for (int i = 0; i < FLAKES; i++) {
        flake_t *f = &s_flakes[i];
        f->y += f->vy;
        f->phase += f->dphase;
        if (f->y - f->r > FACE_SIZE) {
            spawn_flake(f, false);
        }
        int cx = (int)(f->x + sinf(f->phase) * f->amp), cy = (int)f->y;
        lv_area_t now = {cx - f->r, cy - f->r, cx + f->r, cy + f->r};
        lv_area_t dirty = now;
        if (f->has_drawn) {
            const lv_area_t *was = &f->drawn;
            if (was->x1 == now.x1 && was->y1 == now.y1) {
                continue;  // hasn't moved a whole pixel
            }
            dirty.x1 = LV_MIN(now.x1, was->x1);
            dirty.y1 = LV_MIN(now.y1, was->y1);
            dirty.x2 = LV_MAX(now.x2, was->x2);
            dirty.y2 = LV_MAX(now.y2, was->y2);
        }
        f->drawn = now;
        f->has_drawn = true;
        lv_area_increase(&dirty, 1, 1);  // anti-aliased edge
        lv_obj_invalidate_area(s_overlay, &dirty);
    }
}

static void twinkle(void)
{
    for (int i = 0; i < LIGHT_COUNT; i++) {
        if (rnd() % 4 == 0) {
            s_lit[i] = !s_lit[i];
        }
    }
    s_star_bright = !s_star_bright;
    lv_obj_invalidate_area(s_overlay, &TREE_AREA);
}

// --- Countdown

static void countdown_text(const struct tm *now, char *buf, size_t len)
{
    if (now->tm_mon == 11 && now->tm_mday == 24) {
        snprintf(buf, len, "Christmas Eve");
    } else if (now->tm_mon == 11 && now->tm_mday == 25) {
        snprintf(buf, len, "Merry Christmas!");
    } else if (now->tm_mon == 11 && now->tm_mday > 25) {
        snprintf(buf, len, "Happy holidays!");
    } else if (now->tm_mon == 0 && now->tm_mday == 1) {
        snprintf(buf, len, "Happy New Year!");
    } else {
        int y = now->tm_year + 1900;
        bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
        int days = 358 + (leap ? 1 : 0) - now->tm_yday;  // Dec 25 is day 358 (0-based)
        snprintf(buf, len, "%d days until Christmas", days);
    }
}

// --- Face interface

static void create(lv_obj_t *screen)
{
    if (!s_buf) {
        s_buf = lv_draw_buf_create(FACE_SIZE, FACE_SIZE, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
        LV_ASSERT_MALLOC(s_buf);
    }
    s_canvas = lv_canvas_create(screen);
    lv_canvas_set_draw_buf(s_canvas, s_buf);
    lv_obj_center(s_canvas);
    draw_scene();

    s_overlay = lv_obj_create(screen);
    lv_obj_remove_style_all(s_overlay);
    lv_obj_set_size(s_overlay, FACE_SIZE, FACE_SIZE);
    lv_obj_center(s_overlay);
    lv_obj_add_event_cb(s_overlay, draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    s_time = lv_label_create(screen);
    lv_obj_set_style_text_font(s_time, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_time, lv_color_hex(COLOR_TIME), 0);
    lv_obj_align(s_time, LV_ALIGN_TOP_MID, 0, 62);

    s_countdown = lv_label_create(screen);
    lv_obj_set_style_text_font(s_countdown, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_countdown, lv_color_hex(COLOR_COUNTDOWN), 0);
    lv_obj_align(s_countdown, LV_ALIGN_TOP_MID, 0, 124);

    s_rng = lv_tick_get() | 1u;
    for (int i = 0; i < FLAKES; i++) {
        spawn_flake(&s_flakes[i], true);
        s_flakes[i].has_drawn = false;
    }
    for (int i = 0; i < LIGHT_COUNT; i++) {
        s_color[i] = (uint8_t)(i % LIGHT_COLOR_COUNT);
        s_lit[i] = rnd() % 3 != 0;
    }
    s_ticks = 0;
    s_min = s_mday = -1;
}

static void update(const struct tm *now, int millis)
{
    (void)millis;
    if (now->tm_min != s_min) {
        s_min = now->tm_min;
        int h12 = now->tm_hour % 12 ? now->tm_hour % 12 : 12;
        lv_label_set_text_fmt(s_time, "%d:%02d", h12, now->tm_min);
    }
    if (now->tm_mday != s_mday) {
        s_mday = now->tm_mday;
        char buf[40];
        countdown_text(now, buf, sizeof(buf));
        lv_label_set_text(s_countdown, buf);
    }
    move_flakes();
    if (++s_ticks % TWINKLE_TICKS == 0) {
        twinkle();
    }
}

static void destroy(void)
{
    s_canvas = s_overlay = s_time = s_countdown = NULL;
}

const clock_face_t face_xmas = {
    .name = "xmas",
    .title = "Christmas",
    .period_ms = TICK_MS,
    .create = create,
    .update = update,
    .destroy = destroy,
};
