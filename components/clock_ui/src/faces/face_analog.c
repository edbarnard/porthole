// Analog face with a smoothly sweeping second hand.
//
// Everything is drawn in one LV_EVENT_DRAW_MAIN callback on a full-screen object
// with LVGL's anti-aliased vector primitives. On each tick only the bounding
// boxes of hands that moved are invalidated, so LVGL redraws just those strips
// instead of the whole 480x480 frame. Future custom faces (e.g. D'Ni numerals)
// can follow the same pattern.
#include "../clock_face.h"

#include <stdbool.h>

#define COLOR_HAND 0xF2EDE4
#define COLOR_ACCENT 0xE8643C
#define COLOR_TICK_MAJOR 0xD8D8D8
#define COLOR_TICK_MINOR 0x4A4A4A
#define COLOR_DATE 0x9A9A9A

enum { HAND_HOUR, HAND_MIN, HAND_SEC, HAND_COUNT };

typedef struct {
    float length;  // centre to tip
    float tail;    // centre to back end
    float width;
    uint32_t color;
} hand_style_t;

static const hand_style_t HANDS[HAND_COUNT] = {
    [HAND_HOUR] = {120, 16, 12, COLOR_HAND},
    [HAND_MIN] = {188, 20, 8, COLOR_HAND},
    [HAND_SEC] = {202, 44, 3, COLOR_ACCENT},
};

static lv_obj_t *s_dial;
static lv_obj_t *s_date;
static float s_turns[HAND_COUNT];  // 0..1 clockwise from 12; <0 = not drawn yet
static lv_area_t s_area[HAND_COUNT];
static int s_mday;

static void hand_points(const lv_area_t *origin, int h, float turns, lv_point_precise_t *tail,
                        lv_point_precise_t *tip)
{
    *tail = face_polar(origin, turns + 0.5f, HANDS[h].tail);
    *tip = face_polar(origin, turns, HANDS[h].length);
}

static void draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(obj, &o);

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);

    // Minute and hour ticks
    for (int i = 0; i < 60; i++) {
        bool major = (i % 5) == 0;
        line.color = lv_color_hex(major ? COLOR_TICK_MAJOR : COLOR_TICK_MINOR);
        line.width = major ? 5 : 2;
        line.p1 = face_polar(&o, i / 60.0f, major ? 202 : 216);
        line.p2 = face_polar(&o, i / 60.0f, 228);
        lv_draw_line(layer, &line);
    }

    // Hands, hour first so the second hand ends up on top
    line.round_start = 1;
    line.round_end = 1;
    for (int h = 0; h < HAND_COUNT; h++) {
        if (s_turns[h] < 0) {
            continue;
        }
        line.color = lv_color_hex(HANDS[h].color);
        line.width = (int32_t)HANDS[h].width;
        hand_points(&o, h, s_turns[h], &line.p1, &line.p2);
        lv_draw_line(layer, &line);
    }

    // Centre cap
    lv_draw_rect_dsc_t cap;
    lv_draw_rect_dsc_init(&cap);
    cap.radius = LV_RADIUS_CIRCLE;
    cap.bg_color = lv_color_hex(COLOR_ACCENT);
    lv_area_t a = {o.x1 + FACE_CX - 7, o.y1 + FACE_CY - 7, o.x1 + FACE_CX + 7, o.y1 + FACE_CY + 7};
    lv_draw_rect(layer, &cap, &a);
    cap.bg_color = lv_color_black();
    lv_area_t b = {o.x1 + FACE_CX - 2, o.y1 + FACE_CY - 2, o.x1 + FACE_CX + 2, o.y1 + FACE_CY + 2};
    lv_draw_rect(layer, &cap, &b);
}

static void create(lv_obj_t *screen)
{
    for (int h = 0; h < HAND_COUNT; h++) {
        s_turns[h] = -1;
    }
    s_mday = -1;

    // Created first so the hands pass over it.
    s_date = lv_label_create(screen);
    lv_obj_set_style_text_font(s_date, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_date, lv_color_hex(COLOR_DATE), 0);
    lv_obj_set_style_text_letter_space(s_date, 3, 0);
    lv_obj_align(s_date, LV_ALIGN_CENTER, 0, 96);

    s_dial = lv_obj_create(screen);
    lv_obj_remove_style_all(s_dial);
    lv_obj_set_size(s_dial, FACE_SIZE, FACE_SIZE);
    lv_obj_center(s_dial);
    lv_obj_add_event_cb(s_dial, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
}

static void update(const struct tm *now, int millis)
{
    static const char *const DAYS[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

    float sec = now->tm_sec + millis / 1000.0f;
    float min = now->tm_min + sec / 60.0f;
    float hour = (now->tm_hour % 12) + min / 60.0f;
    const float turns[HAND_COUNT] = {hour / 12.0f, min / 60.0f, sec / 60.0f};

    lv_area_t o;
    lv_obj_get_coords(s_dial, &o);
    for (int h = 0; h < HAND_COUNT; h++) {
        if (fabsf(turns[h] - s_turns[h]) < 1e-5f) {
            continue;
        }
        if (s_turns[h] >= 0) {
            lv_obj_invalidate_area(s_dial, &s_area[h]);  // erase old position
        }
        lv_point_precise_t tail, tip;
        hand_points(&o, h, turns[h], &tail, &tip);
        s_area[h] = face_line_area(tail, tip, HANDS[h].width);
        lv_obj_invalidate_area(s_dial, &s_area[h]);
        s_turns[h] = turns[h];
    }

    if (now->tm_mday != s_mday) {
        s_mday = now->tm_mday;
        lv_label_set_text_fmt(s_date, "%s %d", DAYS[now->tm_wday], now->tm_mday);
    }
}

static void destroy(void)
{
    s_dial = NULL;
    s_date = NULL;
}

const clock_face_t face_analog = {
    .name = "analog",
    .title = "Analog",
    .period_ms = 33,
    .create = create,
    .update = update,
    .destroy = destroy,
};
