// Interface every clock face implements. To add a face: write faces/face_<name>.c
// exporting a `const clock_face_t face_<name>`, then list it in face_manager.c.
#pragma once

#include <math.h>
#include <stdint.h>
#include <time.h>
#include "lvgl.h"

#define FACE_SIZE 480
#define FACE_CX 240
#define FACE_CY 240

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct clock_face {
    const char *name;   // short id, stored in settings: never rename one
    const char *title;  // shown on the settings page
    // How often update() runs. ~33 ms for smooth motion, 1000 for once a second.
    uint32_t period_ms;
    // Build the face's objects inside `screen` (480x480, black background).
    void (*create)(lv_obj_t *screen);
    // Called every period_ms with local time; also once right after create().
    void (*update)(const struct tm *now, int millis);
    // Forget references to objects; LVGL deletes them with the screen.
    void (*destroy)(void);
    // Optional: a vertical swipe (LV_DIR_TOP or LV_DIR_BOTTOM). Left/right always switch faces.
    void (*gesture)(lv_dir_t dir);
} clock_face_t;

// Helpers for faces that draw their own graphics (see face_analog.c).

// Point at `radius` from the centre at clock angle `turns` (0 = 12 o'clock, 0.25 = 3 o'clock).
static inline lv_point_precise_t face_polar(const lv_area_t *origin, float turns, float radius)
{
    float a = turns * 2.0f * (float)M_PI;
    lv_point_precise_t p = {
        .x = (lv_value_precise_t)(origin->x1 + FACE_CX + sinf(a) * radius),
        .y = (lv_value_precise_t)(origin->y1 + FACE_CY - cosf(a) * radius),
    };
    return p;
}

// Bounding box of a thick line segment, padded for anti-aliasing.
static inline lv_area_t face_line_area(lv_point_precise_t a, lv_point_precise_t b, float width)
{
    int pad = (int)(width / 2.0f) + 3;
    lv_area_t r = {
        .x1 = (int32_t)LV_MIN(a.x, b.x) - pad,
        .y1 = (int32_t)LV_MIN(a.y, b.y) - pad,
        .x2 = (int32_t)LV_MAX(a.x, b.x) + pad,
        .y2 = (int32_t)LV_MAX(a.y, b.y) + pad,
    };
    return r;
}
