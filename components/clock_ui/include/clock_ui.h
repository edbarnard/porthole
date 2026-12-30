// Clock UI: a set of switchable faces. Pure LVGL, no ESP-IDF dependencies,
// so the same code runs on the device and in the desktop simulator.
//
// All functions must be called from the LVGL thread / with the LVGL lock held.
#pragma once

#include <stdbool.h>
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
const char *clock_ui_face_name(int index);   // short id, e.g. "analog"; stable across versions
const char *clock_ui_face_title(int index);  // for people, e.g. "Analog"
int clock_ui_face_find(const char *name);    // index of the face with this id, or -1
void clock_ui_set_face(int index);           // any face, even a hidden one; wraps around
int clock_ui_current_face(void);

// Which faces swiping goes through, and in what order (`n` face indexes). The rest are
// hidden. NULL or n = 0 shows them all in the built-in order. If the face on screen is
// hidden, the first one in the order replaces it. May be called before clock_ui_start.
void clock_ui_set_order(const int *faces, int n);
bool clock_ui_face_shown(int index);

// Solar dial: what its sub-dial shows (default: hands).
typedef enum {
    CLOCK_UI_SOLAR_HANDS,       // hour, minute and second hands
    CLOCK_UI_SOLAR_DIGITAL_24,  // "17:43"
    CLOCK_UI_SOLAR_DIGITAL_12,  // "5:43" with PM above
} clock_ui_solar_center_t;
void clock_ui_set_solar_dial_center(clock_ui_solar_center_t center);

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

// A short caption near the bottom of the screen for `ms`, e.g. the address after connecting.
void clock_ui_show_toast(const char *text, uint32_t ms);

// A small button at the bottom edge, e.g. "Update available". The first tap asks for a
// second ("Tap again to install"); the second hides it and calls `cb` (in the LVGL task).
// NULL text hides it.
typedef void (*clock_ui_tap_cb_t)(void);
void clock_ui_set_update_badge(const char *text, clock_ui_tap_cb_t cb);

// Text shown above the hold countdown, e.g. where the settings page is; "" or NULL for none.
void clock_ui_set_address(const char *text);

// The countdown while the screen (or a button) is held for setup: a caption with the address
// and "Keep holding for setup  N". 0 takes it down. The app detects the hold (on the device,
// hab_board_watch_setup); nothing shows while a panel is up.
void clock_ui_show_hold_hint(uint32_t seconds_left);
bool clock_ui_panel_shown(void);

#ifdef __cplusplus
}
#endif
