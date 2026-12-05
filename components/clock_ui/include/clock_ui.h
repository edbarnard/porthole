// Clock UI: a set of switchable faces. Pure LVGL, no ESP-IDF dependencies,
// so the same code runs on the device and in the desktop simulator.
//
// All functions must be called from the LVGL thread / with the LVGL lock held.
#pragma once

#include <sys/time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*clock_ui_face_changed_cb_t)(int index);
typedef void (*clock_ui_time_source_t)(struct timeval *now);

// Build the UI on the default display, showing face `initial_face`.
// `on_change` (may be NULL) is called when the user swipes to another face.
void clock_ui_start(int initial_face, clock_ui_face_changed_cb_t on_change);

int clock_ui_face_count(void);
const char *clock_ui_face_name(int index);
void clock_ui_set_face(int index);  // wraps around

// Override where "now" comes from (default: gettimeofday). The simulator uses
// this to fast-forward or start at a fixed time.
void clock_ui_set_time_source(clock_ui_time_source_t src);

#ifdef __cplusplus
}
#endif
