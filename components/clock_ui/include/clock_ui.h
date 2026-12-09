// Clock UI: a set of switchable faces. Pure LVGL, no ESP-IDF dependencies,
// so the same code runs on the device and in the desktop simulator.
//
// All functions must be called from the LVGL thread / with the LVGL lock held.
#pragma once

#include <stdint.h>
#include <sys/time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*clock_ui_face_changed_cb_t)(int index);
typedef void (*clock_ui_time_source_t)(struct timeval *now);
typedef void (*clock_ui_brightness_cb_t)(uint8_t level);  // 0 = dark, 255 = normal

// Build the UI on the default display, showing face `initial_face`.
// `on_change` (may be NULL) is called when the user swipes to another face.
void clock_ui_start(int initial_face, clock_ui_face_changed_cb_t on_change);

int clock_ui_face_count(void);
const char *clock_ui_face_name(int index);
void clock_ui_set_face(int index);  // wraps around

// Switch faces by dimming the screen to black, swapping while it is dark and brightening
// again, instead of cross-fading in LVGL. Costs no drawing, so it can't stutter. `cb` sets
// the backlight relative to its normal level; NULL goes back to the LVGL cross-fade.
void clock_ui_set_brightness_cb(clock_ui_brightness_cb_t cb);

// Override where "now" comes from (default: gettimeofday). The simulator uses
// this to fast-forward or start at a fixed time.
void clock_ui_set_time_source(clock_ui_time_source_t src);

// A full-screen panel over the faces, e.g. Wi-Fi setup instructions: a title, an
// optional QR code (`qr` is the text to encode; NULL for none) and a few lines of text.
// Touches don't reach the face while it is shown. Showing another replaces it.
void clock_ui_show_panel(const char *title, const char *qr, const char *text);
void clock_ui_hide_panel(void);

// Call `cb` once when the screen has been pressed for `ms` without letting go (a hint
// with a countdown appears after 2 s). Not while a panel is shown. NULL turns it off.
typedef void (*clock_ui_hold_cb_t)(void);
void clock_ui_set_hold_cb(uint32_t ms, clock_ui_hold_cb_t cb);

#ifdef __cplusplus
}
#endif
