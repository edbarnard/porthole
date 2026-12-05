#include "clock_ui.h"
#include "clock_face.h"

#include <stddef.h>

extern const clock_face_t face_analog;
extern const clock_face_t face_segments;
extern const clock_face_t face_dni_earth;
extern const clock_face_t face_dni_time;
extern const clock_face_t face_dni_seconds;
extern const clock_face_t face_radar;

static const clock_face_t *const s_faces[] = {
    &face_analog,
    &face_segments,
    &face_dni_earth,
    &face_dni_time,
    &face_dni_seconds,
    &face_radar,  // new faces go at the end: the saved face is stored by index
};
#define FACE_COUNT ((int)(sizeof(s_faces) / sizeof(s_faces[0])))

static int s_current = -1;
static lv_timer_t *s_timer;
static clock_ui_face_changed_cb_t s_on_change;
static clock_ui_time_source_t s_time_source;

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
    if (dir == LV_DIR_LEFT) {
        clock_ui_set_face(s_current + 1);
    } else if (dir == LV_DIR_RIGHT) {
        clock_ui_set_face(s_current - 1);
    } else if (s_faces[s_current]->gesture) {
        s_faces[s_current]->gesture(dir);
    }
}

void clock_ui_set_face(int index)
{
    index = ((index % FACE_COUNT) + FACE_COUNT) % FACE_COUNT;
    if (index == s_current) {
        return;
    }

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
    } else {
        // The old screen (and its objects) is deleted when the fade finishes.
        lv_screen_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 300, 0, true);
        if (s_on_change) {
            s_on_change(index);
        }
    }
}

void clock_ui_start(int initial_face, clock_ui_face_changed_cb_t on_change)
{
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
