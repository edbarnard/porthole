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

// --- "Update available" button: a small pill at the bottom edge. The first tap asks
// for a second one, so a stray touch doesn't start an install.

#define CONFIRM_MS 5000
#define BADGE_IDLE 0x2B5CA8
#define BADGE_CONFIRM 0xC0602A

static lv_obj_t *s_badge;
static char s_badge_text[48];
static clock_ui_tap_cb_t s_badge_cb;
static lv_timer_t *s_confirm_timer;

static void badge_idle(void)
{
    if (s_confirm_timer) {
        lv_timer_delete(s_confirm_timer);
        s_confirm_timer = NULL;
    }
    if (s_badge) {
        lv_label_set_text(s_badge, s_badge_text);
        lv_obj_set_style_bg_color(s_badge, lv_color_hex(BADGE_IDLE), 0);
    }
}

static void confirm_expired(lv_timer_t *t)
{
    (void)t;
    s_confirm_timer = NULL;  // one-shot, deletes itself
    badge_idle();
}

static void badge_clicked(lv_event_t *e)
{
    (void)e;
    if (!s_confirm_timer) {
        lv_label_set_text(s_badge, "Tap again to install");
        lv_obj_set_style_bg_color(s_badge, lv_color_hex(BADGE_CONFIRM), 0);
        s_confirm_timer = lv_timer_create(confirm_expired, CONFIRM_MS, NULL);
        lv_timer_set_repeat_count(s_confirm_timer, 1);
        lv_timer_set_auto_delete(s_confirm_timer, true);
        return;
    }
    clock_ui_tap_cb_t cb = s_badge_cb;
    clock_ui_set_update_badge(NULL, NULL);
    if (cb) {
        cb();
    }
}

void clock_ui_set_update_badge(const char *text, clock_ui_tap_cb_t cb)
{
    if (!text) {
        badge_idle();
        if (s_badge) {
            lv_obj_delete(s_badge);
            s_badge = NULL;
        }
        s_badge_cb = NULL;
        return;
    }
    strlcpy(s_badge_text, text, sizeof(s_badge_text));
    s_badge_cb = cb;
    if (!s_badge) {
        s_badge = lv_label_create(lv_layer_top());
        lv_obj_set_style_text_font(s_badge, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(s_badge, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(s_badge, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s_badge, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_hor(s_badge, 14, 0);
        lv_obj_set_style_pad_ver(s_badge, 6, 0);
        lv_obj_set_ext_click_area(s_badge, 12);
        lv_obj_add_flag(s_badge, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_badge, badge_clicked, LV_EVENT_CLICKED, NULL);
        lv_obj_align(s_badge, LV_ALIGN_BOTTOM_MID, 0, -14);
    }
    if (!s_confirm_timer) {
        badge_idle();
    }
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

    // Without a QR code, title and text form one column centered on the screen, so any
    // amount of text fits; with one, they sit above and below it.
    lv_obj_t *col = s_panel;
    if (!qr) {
        col = lv_obj_create(s_panel);
        lv_obj_remove_style_all(col);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(col, 18, 0);
        lv_obj_remove_flag(col, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(col);
    }

    lv_obj_t *t = lv_label_create(col);
    lv_label_set_text(t, title ? title : "");
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    if (qr) {
        lv_obj_align(t, LV_ALIGN_CENTER, 0, -165);
    }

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

    lv_obj_t *body = lv_label_create(col);
    lv_label_set_text(body, text ? text : "");
    lv_obj_set_style_text_font(body, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(body, lv_color_hex(0xB8C4CC), 0);
    lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(body, 4, 0);
    if (qr) {
        lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 240 + 92);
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
