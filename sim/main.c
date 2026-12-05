// Desktop simulator for the clock UI.
//
//   clock_sim [--face N] [--start HH:MM[:SS]] [--speed X]
//
//   --face N        start on face N (default 0)
//   --start HH:MM   pretend the local time starts at HH:MM today
//   --speed X       run the clock X times faster (e.g. 60 = a minute per second)
//   --screenshot F  render for a moment, save the screen to F (.ppm) and exit
//
// Drag left/right with the mouse to switch faces, as you would swipe on the device.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "clock_ui.h"
#include "lvgl.h"

static double s_speed = 1.0;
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
    lv_draw_buf_t *snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!snap) {
        return -1;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        lv_draw_buf_destroy(snap);
        return -1;
    }
    uint32_t w = snap->header.w, h = snap->header.h;
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *row = snap->data + y * snap->header.stride;
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t *px = row + x * 3;  // LVGL stores RGB888 as B, G, R
            const uint8_t rgb[3] = {px[2], px[1], px[0]};
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
    lv_draw_buf_destroy(snap);
    return 0;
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

int main(int argc, char **argv)
{
    int face = 0;
    const char *screenshot = NULL;
    s_real_start = real_now();

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--face") && i + 1 < argc) {
            face = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--speed") && i + 1 < argc) {
            s_speed = atof(argv[++i]);
        } else if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) {
            screenshot = argv[++i];
        } else if (!strcmp(argv[i], "--start") && i + 1 < argc) {
            int h = 0, m = 0, s = 0;
            if (sscanf(argv[++i], "%d:%d:%d", &h, &m, &s) < 2) {
                fprintf(stderr, "--start expects HH:MM[:SS]\n");
                return 1;
            }
            time_t now = (time_t)s_real_start;
            struct tm lt;
            localtime_r(&now, &lt);
            lt.tm_hour = h;
            lt.tm_min = m;
            lt.tm_sec = s;
            s_offset_s = (double)mktime(&lt) - s_real_start;
        } else {
            fprintf(stderr, "usage: %s [--face N] [--start HH:MM[:SS]] [--speed X] [--screenshot F.ppm]\n", argv[0]);
            return 1;
        }
    }

    lv_init();
    lv_tick_set_cb(tick_ms);
    lv_display_t *disp = lv_sdl_window_create(480, 480);
    lv_sdl_window_set_title(disp, "clock sim");
    lv_sdl_mouse_create();

    clock_ui_set_time_source(sim_time);
    clock_ui_start(face, NULL);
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
