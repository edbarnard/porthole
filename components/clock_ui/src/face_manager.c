#include "clock_ui.h"
#include "clock_face.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

extern const clock_face_t face_analog;
extern const clock_face_t face_segments;
extern const clock_face_t face_dni_earth;
extern const clock_face_t face_dni_time;
extern const clock_face_t face_dni_seconds;
extern const clock_face_t face_radar;
extern const clock_face_t face_mac;
extern const clock_face_t face_xmas;
extern const clock_face_t face_moon;
extern const clock_face_t face_console;
extern const clock_face_t face_weather;
extern const clock_face_t face_solar;
extern const clock_face_t face_solar_dial;
extern const clock_face_t face_maya;

static const clock_face_t *const s_faces[] = {
    &face_analog,
    &face_segments,
    &face_dni_earth,
    &face_dni_time,
    &face_dni_seconds,
    &face_radar,
    &face_mac,
    &face_xmas,
    &face_moon,
    &face_console,
    &face_weather,
    &face_solar,
    &face_solar_dial,
    &face_maya,
};
#define FACE_COUNT ((int)(sizeof(s_faces) / sizeof(s_faces[0])))

// Swipe order: indexes into s_faces. Faces left out are hidden.
static int s_order[FACE_COUNT];
static int s_order_len;

static int s_current = -1;
static lv_timer_t *s_timer;
static clock_ui_face_changed_cb_t s_on_change;
static clock_ui_time_source_t s_time_source;

// Backlight transition (see clock_ui_set_brightness_cb).
#define DIM_MS 130       // normal -> dark
#define BRIGHTEN_MS 200  // dark -> normal
#define SETTLE_MS 40     // dark pause so the new face is drawn before it shows
static clock_ui_brightness_cb_t s_brightness;
static int32_t s_level = 255;  // current brightness; also the animations' variable
static int s_pending = -1;     // face to show once the screen is dark

static void default_time_source(struct timeval *now)
{
    gettimeofday(now, NULL);
}

static void tick(lv_timer_t *t)
{
    (void)t;
    struct timeval tv;
    s_time_source(&tv);
    time_t secs = tv.tv_sec;
    struct tm local;
    localtime_r(&secs, &local);
    s_faces[s_current]->update(&local, (int)(tv.tv_usec / 1000));
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    if (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT) {
        int step = dir == LV_DIR_LEFT ? 1 : -1;
        int pos = -1;
        for (int i = 0; i < s_order_len; i++) {
            if (s_order[i] == s_current) {
                pos = i;
            }
        }
        if (pos < 0) {  // showing a face that has since been hidden
            pos = step > 0 ? -1 : 0;
        }
        clock_ui_set_face(s_order[((pos + step) % s_order_len + s_order_len) % s_order_len]);
    } else if (s_faces[s_current]->gesture) {
        s_faces[s_current]->gesture(dir);
    }
}

// Build face `index` on a new screen and show it. `fade`: cross-fade from the old one.
static void show_face(int index, bool fade)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(scr, gesture_cb, LV_EVENT_GESTURE, NULL);

    bool first = s_current < 0;
    if (!first) {
        s_faces[s_current]->destroy();
    }
    s_current = index;
    s_faces[index]->create(scr);
    lv_timer_set_period(s_timer, s_faces[index]->period_ms);
    tick(NULL);

    if (first) {
        lv_screen_load(scr);
        return;
    }
    if (fade) {
        // The old screen (and its objects) is deleted when the fade finishes.
        lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 300, 0, true);
    } else {
        lv_obj_t *old = lv_screen_active();
        lv_screen_load(scr);
        lv_obj_delete(old);
    }
    if (s_on_change) {
        s_on_change(index);
    }
}

static void brightness_exec(void *var, int32_t v)
{
    *(int32_t *)var = v;
    s_brightness((uint8_t)v);
}

static void animate_brightness(int32_t to, uint32_t full_ms, uint32_t delay_ms, lv_anim_completed_cb_t done)
{
    lv_anim_delete(&s_level, NULL);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_level);
    lv_anim_set_exec_cb(&a, brightness_exec);
    lv_anim_set_values(&a, s_level, to);
    // Scale the time to the distance left, so a reversal midway isn't slow.
    lv_anim_set_duration(&a, LV_MAX(1u, full_ms * (uint32_t)LV_ABS(to - s_level) / 255u));
    lv_anim_set_delay(&a, delay_ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

static void dark_done(lv_anim_t *a)
{
    (void)a;
    int index = s_pending;
    s_pending = -1;
    if (index != s_current) {
        show_face(index, false);
    }
    animate_brightness(255, BRIGHTEN_MS, SETTLE_MS, NULL);
}

void clock_ui_set_face(int index)
{
    index = ((index % FACE_COUNT) + FACE_COUNT) % FACE_COUNT;
    if (s_pending >= 0) {
        s_pending = index;  // already dimming: just change where we're going
        return;
    }
    if (index == s_current) {
        return;
    }
    if (s_current < 0 || !s_brightness) {
        show_face(index, s_current >= 0);
        return;
    }
    s_pending = index;
    animate_brightness(0, DIM_MS, 0, dark_done);
}

void clock_ui_set_brightness_cb(clock_ui_brightness_cb_t cb)
{
    s_brightness = cb;
}

void clock_ui_set_order(const int *faces, int n)
{
    s_order_len = 0;
    for (int i = 0; faces && i < n; i++) {
        bool dup = false;
        for (int j = 0; j < s_order_len; j++) {
            dup |= s_order[j] == faces[i];
        }
        if (faces[i] >= 0 && faces[i] < FACE_COUNT && !dup) {
            s_order[s_order_len++] = faces[i];
        }
    }
    if (s_order_len == 0) {
        for (int i = 0; i < FACE_COUNT; i++) {
            s_order[i] = i;
        }
        s_order_len = FACE_COUNT;
    }
    if (s_current >= 0 && !clock_ui_face_shown(s_current)) {
        clock_ui_set_face(s_order[0]);
    }
}

bool clock_ui_face_shown(int index)
{
    for (int i = 0; i < s_order_len; i++) {
        if (s_order[i] == index) {
            return true;
        }
    }
    return false;
}

int clock_ui_current_face(void)
{
    return s_pending >= 0 ? s_pending : s_current;
}

void clock_ui_start(int initial_face, clock_ui_face_changed_cb_t on_change)
{
    if (s_order_len == 0) {
        clock_ui_set_order(NULL, 0);
    }
    if (!clock_ui_face_shown(initial_face)) {
        initial_face = s_order[0];
    }
    s_on_change = on_change;
    if (!s_time_source) {
        s_time_source = default_time_source;
    }
    s_timer = lv_timer_create(tick, 1000, NULL);
    clock_ui_set_face(initial_face);
}

void clock_ui_set_time_source(clock_ui_time_source_t src)
{
    s_time_source = src ? src : default_time_source;
}

int clock_ui_face_count(void)
{
    return FACE_COUNT;
}

const char *clock_ui_face_name(int index)
{
    return (index >= 0 && index < FACE_COUNT) ? s_faces[index]->name : NULL;
}

const char *clock_ui_face_title(int index)
{
    return (index >= 0 && index < FACE_COUNT) ? s_faces[index]->title : NULL;
}

int clock_ui_face_find(const char *name)
{
    for (int i = 0; name && i < FACE_COUNT; i++) {
        if (strcmp(s_faces[i]->name, name) == 0) {
            return i;
        }
    }
    return -1;
}
