// Full-screen panels shown over the faces (Wi-Fi setup instructions), and the
// press-and-hold gesture that asks for them.
#include "clock_ui.h"

#include <stdbool.h>
#include <string.h>
#include "lvgl.h"

#define HINT_AFTER_MS 2000  // start the countdown hint once a hold has lasted this long

static lv_obj_t *s_panel;
static lv_obj_t *s_hint;
static lv_timer_t *s_hold_timer;
static clock_ui_hold_cb_t s_hold_cb;
static uint32_t s_hold_ms;
static uint32_t s_pressed_since;  // lv_tick when the current press started; 0 = not pressed
static bool s_fired;              // the callback already ran for this press
static char s_address[96];        // where the settings are, shown in the hint
static lv_obj_t *s_toast;
static lv_timer_t *s_toast_timer;

// A rounded caption near the bottom of the screen, over the face.
static lv_obj_t *make_caption(void)
{
    lv_obj_t *l = lv_label_create(lv_layer_top());
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(l, 4, 0);
    lv_obj_set_style_bg_color(l, lv_color_hex(0x202830), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(l, 20, 0);
    lv_obj_set_style_pad_hor(l, 18, 0);
    lv_obj_set_style_pad_ver(l, 10, 0);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -40);  // grows upwards with more lines
    return l;
}

static void hide_toast(void)
{
    if (s_toast_timer) {
        lv_timer_delete(s_toast_timer);
        s_toast_timer = NULL;
    }
    if (s_toast) {
        lv_obj_delete(s_toast);
        s_toast = NULL;
    }
}

static void toast_expired(lv_timer_t *t)
{
    (void)t;
    s_toast_timer = NULL;  // a one-shot timer deletes itself
    hide_toast();
}

void clock_ui_show_toast(const char *text, uint32_t ms)
{
    hide_toast();
    s_toast = make_caption();
    lv_label_set_text(s_toast, text);
    s_toast_timer = lv_timer_create(toast_expired, ms, NULL);
    lv_timer_set_repeat_count(s_toast_timer, 1);
    lv_timer_set_auto_delete(s_toast_timer, true);
}

void clock_ui_set_address(const char *text)
{
    strlcpy(s_address, text ? text : "", sizeof(s_address));
}

void clock_ui_hide_panel(void)
{
    if (s_panel) {
        lv_obj_delete(s_panel);
        s_panel = NULL;
    }
}

void clock_ui_show_panel(const char *title, const char *qr, const char *text)
{
    clock_ui_hide_panel();
    s_panel = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_panel);
    lv_obj_set_size(s_panel, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_panel, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_CLICKABLE);  // swallow touches meant for the face
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(s_panel);
    lv_label_set_text(t, title ? title : "");
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, qr ? -165 : -70);

    if (qr) {
        // Dark modules on white with a quiet zone, as phone cameras expect.
        lv_obj_t *code = lv_qrcode_create(s_panel);
        lv_qrcode_set_size(code, 176);
        lv_qrcode_set_dark_color(code, lv_color_black());
        lv_qrcode_set_light_color(code, lv_color_white());
        lv_qrcode_update(code, qr, (uint32_t)strlen(qr));
        lv_obj_set_style_border_color(code, lv_color_white(), 0);
        lv_obj_set_style_border_width(code, 10, 0);
        lv_obj_align(code, LV_ALIGN_CENTER, 0, -30);
    }

    lv_obj_t *body = lv_label_create(s_panel);
    lv_label_set_text(body, text ? text : "");
    lv_obj_set_style_text_font(body, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(body, lv_color_hex(0xB8C4CC), 0);
    lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(body, 4, 0);
    if (qr) {
        lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 240 + 92);
    } else {
        lv_obj_align(body, LV_ALIGN_CENTER, 0, 20);
    }
}

static void show_hint(uint32_t seconds_left)
{
    if (!s_hint) {
        hide_toast();
        s_hint = make_caption();
    }
    if (s_address[0]) {
        lv_label_set_text_fmt(s_hint, "%s\nKeep holding for setup  %u", s_address, (unsigned)seconds_left);
    } else {
        lv_label_set_text_fmt(s_hint, "Keep holding for setup  %u", (unsigned)seconds_left);
    }
}

static void hide_hint(void)
{
    if (s_hint) {
        lv_obj_delete(s_hint);
        s_hint = NULL;
    }
}

static void hold_tick(lv_timer_t *t)
{
    (void)t;
    lv_indev_t *indev = lv_indev_get_next(NULL);  // the touch panel (the mouse in the simulator)
    bool pressed = indev && lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED;
    if (!pressed || s_panel) {
        s_pressed_since = 0;
        s_fired = false;
        hide_hint();
        return;
    }
    if (!s_pressed_since) {
        s_pressed_since = lv_tick_get() | 1u;
        return;
    }
    if (s_fired) {
        return;
    }
    uint32_t held = lv_tick_elaps(s_pressed_since);
    if (held >= s_hold_ms) {
        s_fired = true;
        hide_hint();
        s_hold_cb();
    } else if (held >= HINT_AFTER_MS) {
        show_hint((s_hold_ms - held + 999) / 1000);
    }
}

void clock_ui_set_hold_cb(uint32_t ms, clock_ui_hold_cb_t cb)
{
    s_hold_ms = ms;
    s_hold_cb = cb;
    if (cb && !s_hold_timer) {
        s_hold_timer = lv_timer_create(hold_tick, 100, NULL);
    } else if (!cb && s_hold_timer) {
        lv_timer_delete(s_hold_timer);
        s_hold_timer = NULL;
        hide_hint();
    }
}
