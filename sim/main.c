// Desktop simulator for the clock UI.
//
//   porthole_sim [--face N] [--start HH:MM[:SS]] [--speed X]
//
//   --face N        start on face N (default 0)
//   --start HH:MM   pretend the local time starts at HH:MM today
//   --date YYYY-MM-DD   pretend today is this date (with --start, or at the current time)
//   --speed X       run the clock X times faster (e.g. 60 = a minute per second)
//   --screenshot F  render for a moment, save the screen to F (.ppm) and exit
//   --setup         show the Wi-Fi setup panel (as on a fresh clock)
//   --setup-joined  the setup panel once a phone has joined
//   --update        show the "Update available" button (tapping it prints a line)
//   --address IP    show where the settings are, as the device does after connecting
//
// Drag left/right with the mouse to switch faces, as you would swipe on the device.
// Hold the mouse button for 8 s to see the setup panel (it goes away after 10 s).
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <math.h>

#include "clock_ui.h"
#include "lvgl.h"
#include "radar.h"
#include "weather.h"

static double s_speed = 1.0;
static bool s_panel_shown;  // the setup panel is up (screenshots then take the top layer)
static double s_offset_s;    // simulated - real, at program start
static double s_real_start;  // real time at program start

static double real_now(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec + tv.tv_usec / 1e6;
}

static void sim_time(struct timeval *out)
{
    double t = s_real_start + s_offset_s + (real_now() - s_real_start) * s_speed;
    out->tv_sec = (time_t)t;
    out->tv_usec = (suseconds_t)((t - (double)out->tv_sec) * 1e6);
}

static uint32_t tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

// Save the active screen as a binary PPM (RGB). Returns 0 on success.
static int save_screenshot(const char *path)
{
    // The setup panel lives on the top layer, above the screen.
    lv_obj_t *what = s_panel_shown ? lv_layer_top() : lv_screen_active();
    lv_draw_buf_t *snap = lv_snapshot_take(what, LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        return -1;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        lv_draw_buf_destroy(snap);
        return -1;
    }
    // Captions on the top layer (e.g. --address) go over the face.
    lv_draw_buf_t *top = s_panel_shown ? NULL : lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_ARGB8888);
    uint32_t w = snap->header.w, h = snap->header.h;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *row = snap->data + y * snap->header.stride;
        const uint8_t *trow = top ? top->data + y * top->header.stride : NULL;
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t *px = row + x * 3;  // LVGL stores RGB888 as B, G, R
            uint8_t rgb[3] = {px[2], px[1], px[0]};
            if (trow) {
                const uint8_t *t = trow + x * 4;  // B, G, R, A
                for (int c = 0; c < 3; c++) {
                    rgb[c] = (uint8_t)((t[2 - c] * t[3] + rgb[c] * (255 - t[3])) / 255);
                }
            }
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
    if (top) {
        lv_draw_buf_destroy(top);
    }
    lv_draw_buf_destroy(snap);
    return 0;
}

// Synthetic air traffic for the radar face: aircraft on straight lines through the
// area around a made-up home position, pushed every 5 s like the device's fetcher.
#define SIM_LAT 47.0
#define SIM_LON 8.0
#define SIM_AIRCRAFT 22

static void sim_traffic(lv_timer_t *t)
{
    (void)t;
    static const char *const AIRLINES[] = {"SWR", "DLH", "EZY", "AFR", "UAE", "BAW", "KLM", "RYR"};
    static const char *const TYPES[] = {"A320", "B738", "A21N", "B77W", "A388", "E190", "CRJ9", "C172"};
    radar_aircraft_t ac[SIM_AIRCRAFT];
    double now_s = real_now();
    for (int i = 0; i < SIM_AIRCRAFT; i++) {
        unsigned h = (unsigned)i * 2654435761u;
        float track = (float)(h % 360);
        float gs = (i % 8 == 7) ? 110.0f : 250.0f + (float)((h >> 9) % 230);
        float cross_km = (float)((int)((h >> 3) % 70) - 35);  // passes this far from home
        float period_s = 120.0f / (gs * 1.852f / 3600.0f);  // seconds to cross 120 km
        float along_km = fmodf((float)now_s + (float)((h >> 5) % 1000), period_s) / period_s * 120.0f - 60.0f;
        float th = track * (float)M_PI / 180.0f;
        float x = sinf(th) * along_km + cosf(th) * cross_km;
        float y = cosf(th) * along_km - sinf(th) * cross_km;
        radar_aircraft_t *a = &ac[i];
        memset(a, 0, sizeof(*a));
        snprintf(a->callsign, sizeof(a->callsign), "%s%u", AIRLINES[i % 8], 100 + (h >> 7) % 900);
        snprintf(a->type, sizeof(a->type), "%s", TYPES[i % 8]);
        a->lat = SIM_LAT + y / 110.574;
        a->lon = SIM_LON + x / (111.320 * cos(SIM_LAT * M_PI / 180.0));
        a->track_deg = track;
        a->gs_kt = gs;
        a->alt_ft = (i % 8 == 7) ? 3500 : (int32_t)(1500 + (h >> 11) % 40000);
        a->age_s = 0.5f;
    }
    radar_set_traffic(ac, SIM_AIRCRAFT);
}

// A made-up forecast for the weather face: a mild day with an afternoon shower and
// a mixed week, refreshed every 15 minutes like the device's fetcher.
static void sim_weather(lv_timer_t *t)
{
    (void)t;
    static const uint8_t DAY_CODES[WEATHER_DAYS] = {2, 61, 3, 0, 80, 71};
    static weather_t w;
    struct timeval tv;
    sim_time(&tv);
    time_t now = tv.tv_sec;
    struct tm lt;
    localtime_r(&now, &lt);
    lt.tm_min = lt.tm_sec = 0;
    time_t hour0 = mktime(&lt);
    lt.tm_hour = 0;
    time_t midnight = mktime(&lt);

    memset(&w, 0, sizeof w);
    w.fetched = now;
    w.n_hours = WEATHER_HOURS;
    for (int i = 0; i < WEATHER_HOURS; i++) {
        weather_hour_t *h = &w.hours[i];
        h->t = hour0 + i * 3600;
        struct tm ht;
        localtime_r(&h->t, &ht);
        float hod = (float)ht.tm_hour;
        h->temp_c = 9.0f + 6.0f * sinf((hod - 9.0f) / 24.0f * 2.0f * (float)M_PI) + (i >= 24 ? -2.0f : 0.0f);
        h->is_day = ht.tm_hour >= 7 && ht.tm_hour < 17;
        bool shower = ht.tm_hour >= 14 && ht.tm_hour <= 17 && i < 24;
        h->code = shower ? 61 : (h->is_day ? 2 : 1);
        h->precip_pct = shower ? (uint8_t)(40 + 15 * (ht.tm_hour - 14)) : (uint8_t)(ht.tm_hour % 5 == 0 ? 10 : 0);
    }
    w.temp_c = w.hours[0].temp_c;
    w.feels_c = w.temp_c - 2.0f;
    w.wind_kmh = 12.0f;
    w.code = w.hours[0].code;
    w.is_day = w.hours[0].is_day;
    w.n_days = WEATHER_DAYS;
    for (int i = 0; i < WEATHER_DAYS; i++) {
        weather_day_t *d = &w.days[i];
        struct tm dt;
        localtime_r(&midnight, &dt);
        dt.tm_mday += i;
        dt.tm_isdst = -1;
        d->t = mktime(&dt);
        d->code = DAY_CODES[i];
        d->hi_c = 15.0f - (float)((i * 7) % 5);
        d->lo_c = d->hi_c - 8.0f;
        d->precip_pct = (uint8_t)(i * 15);
    }
    weather_set(&w);
}

static void sim_update_tapped(void)
{
    printf("update: install requested\n");
}

// The simulator has no backlight: imitate dimming with a black overlay.
static lv_obj_t *s_dimmer;

static void sim_brightness(uint8_t level)
{
    lv_obj_set_style_bg_opa(s_dimmer, (lv_opa_t)(255 - level), 0);
}

static void add_dimmer(void)
{
    s_dimmer = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_dimmer);
    lv_obj_set_size(s_dimmer, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_dimmer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_dimmer, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_dimmer, LV_OBJ_FLAG_CLICKABLE);
}

// Dark ring outside the 480 px circle, so the window looks like the round panel.
static void add_round_mask(void)
{
    const int pad = 110;
    lv_obj_t *ring = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring, 480 + 2 * pad, 480 + 2 * pad);
    lv_obj_center(ring);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, pad, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(0x202020), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);
    lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
}

static void hide_panel(lv_timer_t *t)
{
    (void)t;
    clock_ui_hide_panel();
    s_panel_shown = false;
}

// What the device shows in setup mode (main/screens.c), with a made-up network name.
static void show_setup(void)
{
    s_panel_shown = true;
    clock_ui_show_panel("Porthole setup", "WIFI:T:nopass;S:Porthole-Setup-SIM0;;",
                        "Scan to join Wi-Fi\nPorthole-Setup-SIM0\nthen open 192.168.4.1");
}

static void show_setup_joined(void)  // as the device shows it once a phone has joined
{
    s_panel_shown = true;
    clock_ui_show_panel("Porthole setup", NULL,
                        "Phone connected\n\nIf the setup page\ndoesn't open, tap\nPorthole-Setup-SIM0\n"
                        "in Wi-Fi settings,\nor open 192.168.4.1");
}

static void on_hold(void)
{
    show_setup();
    lv_timer_set_repeat_count(lv_timer_create(hide_panel, 10000, NULL), 1);
}

// Holding the mouse button down for 8 s opens setup, with the countdown from 2 s in, as
// holding the screen does on the device (there hab_board_watch_setup detects it).
static void hold_tick(lv_timer_t *t)
{
    (void)t;
    static uint32_t since;  // lv_tick when the press started; 0 = not pressed
    static uint32_t shown;  // seconds in the countdown on screen
    static bool fired;
    lv_indev_t *indev = lv_indev_get_next(NULL);
    bool pressed = indev && lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED && !clock_ui_panel_shown();
    uint32_t left = 0;
    if (!pressed) {
        since = 0;
        fired = false;
    } else if (!since) {
        since = lv_tick_get() | 1u;
    } else if (!fired) {
        uint32_t held = lv_tick_elaps(since);
        if (held >= 8000) {
            fired = true;
            clock_ui_show_hold_hint(0);
            shown = 0;
            on_hold();
            return;
        }
        if (held >= 2000) {
            left = (8000 - held + 999) / 1000;
        }
    }
    if (left != shown) {
        clock_ui_show_hold_hint(left);
        shown = left;
    }
}

int main(int argc, char **argv)
{
    int face = 0;
    bool setup = false;
    bool setup_joined = false;
    bool update = false;
    const char *screenshot = NULL;
    const char *address = NULL;
    int sh = -1, sm = 0, ss = 0, dy = 0, dm = 0, dd = 0;
    s_real_start = real_now();

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--face") && i + 1 < argc) {
            face = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--speed") && i + 1 < argc) {
            s_speed = atof(argv[++i]);
        } else if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) {
            screenshot = argv[++i];
        } else if (!strcmp(argv[i], "--address") && i + 1 < argc) {
            address = argv[++i];
        } else if (!strcmp(argv[i], "--setup")) {
            setup = true;
        } else if (!strcmp(argv[i], "--setup-joined")) {
            setup_joined = true;
        } else if (!strcmp(argv[i], "--solar-digital")) {
            clock_ui_set_solar_dial_center(CLOCK_UI_SOLAR_DIGITAL_24);
        } else if (!strcmp(argv[i], "--solar-12h")) {
            clock_ui_set_solar_dial_center(CLOCK_UI_SOLAR_DIGITAL_12);
        } else if (!strcmp(argv[i], "--maya-sheet") && i + 1 < argc) {
            extern void face_maya_show_sheet(int page);
            face_maya_show_sheet(atoi(argv[++i]));  // 1: day signs, 2: month signs
        } else if (!strcmp(argv[i], "--update")) {
            update = true;
        } else if (!strcmp(argv[i], "--start") && i + 1 < argc) {
            if (sscanf(argv[++i], "%d:%d:%d", &sh, &sm, &ss) < 2) {
                fprintf(stderr, "--start expects HH:MM[:SS]\n");
                return 1;
            }
        } else if (!strcmp(argv[i], "--date") && i + 1 < argc) {
            if (sscanf(argv[++i], "%d-%d-%d", &dy, &dm, &dd) != 3) {
                fprintf(stderr, "--date expects YYYY-MM-DD\n");
                return 1;
            }
        } else {
            fprintf(stderr, "usage: %s [--face N] [--start HH:MM[:SS]] [--date YYYY-MM-DD] [--speed X] [--screenshot F.ppm] [--setup] [--setup-joined] [--update] [--solar-digital] [--solar-12h] [--address IP]\n", argv[0]);
            return 1;
        }
    }

    if (sh >= 0 || dy) {
        time_t now = (time_t)s_real_start;
        struct tm lt;
        localtime_r(&now, &lt);
        if (sh >= 0) {
            lt.tm_hour = sh;
            lt.tm_min = sm;
            lt.tm_sec = ss;
        }
        if (dy) {
            lt.tm_year = dy - 1900;
            lt.tm_mon = dm - 1;
            lt.tm_mday = dd;
        }
        lt.tm_isdst = -1;
        s_offset_s = (double)mktime(&lt) - s_real_start;
    }

    lv_init();
    lv_tick_set_cb(tick_ms);
    lv_display_t *disp = lv_sdl_window_create(480, 480);
    lv_sdl_window_set_title(disp, "porthole sim");
    lv_sdl_mouse_create();

    radar_configure(SIM_LAT, SIM_LON, 30);
    sim_traffic(NULL);
    lv_timer_create(sim_traffic, 5000, NULL);
    weather_configure(false, true);
    lv_timer_create(sim_weather, 15 * 60 * 1000, NULL);

    add_dimmer();  // before the round mask, so it sits underneath
    clock_ui_set_brightness_cb(sim_brightness);
    clock_ui_set_time_source(sim_time);
    clock_ui_start(face, NULL);
    sim_weather(NULL);
    lv_timer_create(hold_tick, 100, NULL);
    if (setup) {
        show_setup();
    }
    if (setup_joined) {
        show_setup_joined();
    }
    if (update) {
        clock_ui_set_update_badge("Update available: tap", sim_update_tapped);
    }
    if (address) {  // as the device does when it connects
        char text[96];
        snprintf(text, sizeof(text), "Access settings at:\nhttp://porthole-a53c.local\nhttp://%s", address);
        clock_ui_set_address(text);
        clock_ui_show_toast(text, 10000);
    }
    add_round_mask();

    for (int i = 0; i < clock_ui_face_count(); i++) {
        printf("face %d: %s\n", i, clock_ui_face_name(i));
    }

    uint32_t started = tick_ms();
    while (1) {
        if (screenshot && tick_ms() - started > 1000) {
            int err = save_screenshot(screenshot);
            printf("%s %s\n", err ? "failed to write" : "wrote", screenshot);
            return err ? 1 : 0;
        }
        uint32_t wait = lv_timer_handler();
        usleep((wait > 0 && wait < 50 ? wait : 5) * 1000);
    }
}
