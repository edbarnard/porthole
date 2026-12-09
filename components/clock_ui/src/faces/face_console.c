// Starship-console face in the style of 1980s-90s TV sci-fi computer screens:
// two elbow frames facing each other across the middle, coloured sidebar blocks
// and bar segments that run off the round edge, a stardate, a big time readout,
// a seconds strip and some flickering data columns.
#include "../clock_face.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// Palette
#define C_ORANGE 0xFF9900
#define C_TAN 0xFFCC99
#define C_LAVENDER 0xCC99CC
#define C_PURPLE 0x9999FF
#define C_PEACH 0xFF9966
#define C_BLUE 0x99CCFF
#define C_RED 0xCC6666
#define C_GOLD 0xFFCC66
#define C_DIM 0x3A2E22  // unlit seconds blocks

// Frame geometry (screen pixels). Shapes may run past the round edge; the glass clips them.
#define SB_X0 44   // sidebar left
#define SB_X1 144  // sidebar right
#define BAR_T 22   // horizontal bar thickness
#define R_OUT 56   // elbow outer radius
#define R_IN 24    // elbow inner fillet radius
#define GAP 6      // black gap between pieces
#define UP_Y 196   // bottom edge of the upper elbow
#define LO_Y 206   // top edge of the lower elbow

#define SEC_BLOCKS 15  // one block per 4 seconds
#define SEC_X0 168
#define SEC_X1 428
#define SEC_Y 346
#define SEC_H 12

#define DATA_ROWS 2
#define DATA_COLS 4

typedef struct {
    int16_t x1, y1, x2, y2;
    uint32_t color;
} piece_t;

// Plain rectangles: bar segments and sidebar blocks.
static const piece_t PIECES[] = {
    // upper sidebar blocks (above the elbow)
    {SB_X0, 0, SB_X1, 58, C_PEACH},
    {SB_X0, 64, SB_X1, 124, C_LAVENDER},
    // upper bar segments (right of the elbow)
    {256, UP_Y - BAR_T, 300, UP_Y, C_TAN},
    {306, UP_Y - BAR_T, 338, UP_Y, C_PURPLE},
    {344, UP_Y - BAR_T, 480, UP_Y, C_ORANGE},
    // lower sidebar blocks (below the elbow)
    {SB_X0, 286, SB_X1, 346, C_BLUE},
    {SB_X0, 352, SB_X1, 380, C_RED},
    {SB_X0, 386, SB_X1, 480, C_TAN},
    // lower bar segments
    {236, LO_Y, 262, LO_Y + BAR_T, C_LAVENDER},
    {268, LO_Y, 390, LO_Y + BAR_T, C_GOLD},
    {396, LO_Y, 480, LO_Y + BAR_T, C_PURPLE},
};

// Labels in the sidebar blocks, black text at the bottom right.
enum { TAG_DOY, TAG_UP, TAG_HMS, TAG_WEEK, TAG_COUNT };
static const struct {
    int16_t x2, y2;  // bottom-right corner to align to
} TAG_POS[TAG_COUNT] = {
    {SB_X1 - 8, 122},  // lavender block
    {SB_X1 - 8, 194},  // upper elbow
    {SB_X1 - 8, 344},  // blue block
    {SB_X1 - 8, 432},  // tan block
};

static const uint32_t DATA_COLORS[] = {C_TAN, C_BLUE, C_ORANGE, C_LAVENDER, C_PEACH, C_PURPLE};

static lv_obj_t *s_frame;
static lv_obj_t *s_title, *s_sd_label, *s_stardate;
static lv_obj_t *s_time, *s_date;
static lv_obj_t *s_tags[TAG_COUNT];
static lv_obj_t *s_secs;
static lv_obj_t *s_data[DATA_ROWS][DATA_COLS];
static int s_sec, s_min, s_mday;

static void fill(lv_layer_t *layer, int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                 uint32_t color, int32_t radius)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.radius = radius;
    lv_area_t a = {x1, y1, x2 - 1, y2 - 1};  // x2/y2 exclusive
    lv_draw_rect(layer, &d, &a);
}

static void rect(lv_layer_t *layer, int32_t x1, int32_t ya, int32_t x2, int32_t yb, uint32_t color,
                 int32_t radius)
{
    fill(layer, x1, LV_MIN(ya, yb), x2, LV_MAX(ya, yb), color, radius);
}

// One elbow: a sidebar piece from y_far that turns into a bar running right to
// x_end. `down`: the bar is at the bottom (upper frame), else at the top. y_bar is
// the bar's outer edge.
static void elbow(lv_layer_t *layer, bool down, int32_t y_far, int32_t y_bar, int32_t x_end,
                  uint32_t color)
{
    int32_t s = down ? 1 : -1;
    int32_t y_inner = y_bar - s * BAR_T;
    // Sidebar, down to the rounded corner's centre line
    rect(layer, SB_X0, y_far, SB_X1, y_bar - s * R_OUT, color, 0);
    // Rounded corner: a box with every corner rounded; the others are covered below
    rect(layer, SB_X0, y_bar - s * 2 * R_OUT, SB_X1, y_bar, color, R_OUT);
    // Fill the box's rounded corner on the bar side
    rect(layer, SB_X0 + R_OUT, y_bar - s * R_OUT, SB_X1, y_bar, color, 0);
    // Bar
    rect(layer, SB_X0 + R_OUT, y_inner, x_end, y_bar, color, 0);
    // Inner fillet: a square of colour with a black disc cut out of it
    rect(layer, SB_X1, y_inner - s * R_IN, SB_X1 + R_IN, y_inner, color, 0);
    int32_t cy = y_inner - s * R_IN;
    fill(layer, SB_X1, cy - R_IN, SB_X1 + 2 * R_IN, cy + R_IN, 0x000000, LV_RADIUS_CIRCLE);
}

static void frame_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);

    elbow(layer, true, 130, UP_Y, 250, C_ORANGE);
    elbow(layer, false, 280, LO_Y, 230, C_ORANGE);
    for (size_t i = 0; i < sizeof(PIECES) / sizeof(PIECES[0]); i++) {
        const piece_t *p = &PIECES[i];
        fill(layer, p->x1, p->y1, p->x2, p->y2, p->color, 0);
    }
}

// Seconds strip: SEC_BLOCKS pills, lit up to the current second.
static void secs_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(obj, &o);

    int lit = s_sec < 0 ? 0 : s_sec / 4 + 1;
    int32_t w = (SEC_X1 - SEC_X0 + GAP / 2) / SEC_BLOCKS;
    for (int i = 0; i < SEC_BLOCKS; i++) {
        uint32_t c = C_DIM;
        if (i < lit) {
            c = i == lit - 1 ? C_TAN : (i % 5 == 4 ? C_PEACH : C_ORANGE);
        }
        int32_t x = o.x1 + i * w;
        fill(layer, x, o.y1, x + w - GAP / 2, o.y2 + 1, c, 2);
    }
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

// Small hash for the data readouts: stable for a given (seed, cell).
static uint32_t hash(uint32_t a, uint32_t b)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

static void set_data(int row, int col, uint32_t seed)
{
    uint32_t h = hash(seed, (uint32_t)(row * DATA_COLS + col));
    char buf[12];
    switch (h % 3) {
    case 0:
        snprintf(buf, sizeof buf, "%02u-%04u", (unsigned)(h >> 8) % 100, (unsigned)(h >> 16) % 10000);
        break;
    case 1:
        snprintf(buf, sizeof buf, "%u", (unsigned)(h >> 4) % 100000);
        break;
    default:
        snprintf(buf, sizeof buf, "%03u.%u", (unsigned)(h >> 6) % 1000, (unsigned)(h >> 20) % 10);
        break;
    }
    lv_label_set_text(s_data[row][col], buf);
    lv_obj_set_style_text_color(s_data[row][col],
                                lv_color_hex(DATA_COLORS[(h >> 24) % (sizeof DATA_COLORS / sizeof DATA_COLORS[0])]), 0);
}

// Right/bottom-align a tag label to its block corner.
static void place_tag(int i)
{
    lv_obj_update_layout(s_tags[i]);
    lv_obj_set_pos(s_tags[i], TAG_POS[i].x2 - lv_obj_get_width(s_tags[i]),
                   TAG_POS[i].y2 - lv_obj_get_height(s_tags[i]));
}

static void create(lv_obj_t *screen)
{
    s_sec = s_min = s_mday = -1;

    s_frame = lv_obj_create(screen);
    lv_obj_remove_style_all(s_frame);
    lv_obj_set_size(s_frame, FACE_SIZE, FACE_SIZE);
    lv_obj_remove_flag(s_frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_frame, frame_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    // Upper panel: title and stardate, right aligned
    s_title = label(screen, &lv_font_montserrat_20, C_ORANGE);
    lv_label_set_text(s_title, "CHRONOMETER");
    lv_obj_set_style_text_letter_space(s_title, 2, 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_RIGHT, -84, 70);

    s_sd_label = label(screen, &lv_font_montserrat_14, C_LAVENDER);
    lv_label_set_text(s_sd_label, "STARDATE");
    lv_obj_set_style_text_letter_space(s_sd_label, 3, 0);
    lv_obj_align(s_sd_label, LV_ALIGN_TOP_RIGHT, -60, 106);

    s_stardate = label(screen, &lv_font_montserrat_28, C_TAN);
    lv_obj_align(s_stardate, LV_ALIGN_TOP_RIGHT, -52, 126);

    // Lower panel: time, date, seconds strip, data
    s_time = label(screen, &lv_font_montserrat_48, C_ORANGE);
    lv_obj_set_style_text_letter_space(s_time, 2, 0);
    lv_obj_set_style_transform_scale_x(s_time, 300, 0);  // 256 = 1x
    lv_obj_set_style_transform_scale_y(s_time, 400, 0);
    lv_obj_set_style_transform_pivot_x(s_time, lv_pct(100), 0);
    lv_obj_set_style_transform_pivot_y(s_time, 0, 0);
    lv_obj_align(s_time, LV_ALIGN_TOP_RIGHT, -48, 240);

    s_date = label(screen, &lv_font_montserrat_20, C_TAN);
    lv_obj_set_style_text_letter_space(s_date, 2, 0);
    lv_obj_align(s_date, LV_ALIGN_TOP_RIGHT, -52, 316);

    s_secs = lv_obj_create(screen);
    lv_obj_remove_style_all(s_secs);
    lv_obj_set_pos(s_secs, SEC_X0, SEC_Y);
    lv_obj_set_size(s_secs, SEC_X1 - SEC_X0, SEC_H);
    lv_obj_add_event_cb(s_secs, secs_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    for (int r = 0; r < DATA_ROWS; r++) {
        for (int c = 0; c < DATA_COLS; c++) {
            s_data[r][c] = label(screen, &lv_font_montserrat_14, C_TAN);
            lv_obj_set_pos(s_data[r][c], 170 + c * 64, 370 + r * 20);
            set_data(r, c, 0);
        }
    }

    for (int i = 0; i < TAG_COUNT; i++) {
        s_tags[i] = label(screen, &lv_font_montserrat_14, 0x000000);
    }
    lv_label_set_text(s_tags[TAG_UP], "02-4719");  // the rest are set in update()
    place_tag(TAG_UP);
}

static bool leap(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

static void update(const struct tm *now, int millis)
{
    static const char *const DAYS[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char *const MONTHS[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    (void)millis;
    if (now->tm_sec == s_sec) {
        return;
    }
    bool new_min = now->tm_min != s_min;
    s_sec = now->tm_sec;
    s_min = now->tm_min;
    int year = now->tm_year + 1900;

    lv_obj_invalidate(s_secs);
    lv_label_set_text_fmt(s_tags[TAG_HMS], "%02d %02d %02d", now->tm_hour, now->tm_min, now->tm_sec);
    place_tag(TAG_HMS);

    // One data row changes each second, alternating
    uint32_t t = (uint32_t)(now->tm_yday * 86400 + now->tm_hour * 3600 + now->tm_min * 60 + now->tm_sec);
    int row = s_sec % DATA_ROWS;
    for (int c = 0; c < DATA_COLS; c++) {
        set_data(row, c, t);
    }

    if (new_min) {
        lv_label_set_text_fmt(s_time, "%02d:%02d", now->tm_hour, now->tm_min);

        // Stardate, the usual fan reckoning for the 24th-century shows:
        // 1000 units a year, counted from 2323.
        float days = leap(year) ? 366.0f : 365.0f;
        float frac = (now->tm_yday + (now->tm_hour + now->tm_min / 60.0f) / 24.0f) / days;
        float sd = 1000.0f * (float)(year - 2323) + 1000.0f * frac;
        char buf[24];
        snprintf(buf, sizeof buf, "%.1f", (double)sd);
        lv_label_set_text(s_stardate, buf);

    }
    if (now->tm_mday != s_mday) {
        s_mday = now->tm_mday;
        lv_label_set_text_fmt(s_date, "%s %02d %s %d", DAYS[now->tm_wday], now->tm_mday,
                              MONTHS[now->tm_mon], year);
        lv_label_set_text_fmt(s_tags[TAG_DOY], "%03d", now->tm_yday + 1);
        place_tag(TAG_DOY);
        // ISO-ish week number is enough for decoration
        lv_label_set_text_fmt(s_tags[TAG_WEEK], "WK %02d", now->tm_yday / 7 + 1);
        place_tag(TAG_WEEK);
    }
}

static void destroy(void)
{
    s_frame = s_title = s_sd_label = s_stardate = s_time = s_date = s_secs = NULL;
    memset(s_tags, 0, sizeof s_tags);
    memset(s_data, 0, sizeof s_data);
}

const clock_face_t face_console = {
    .name = "console",
    .title = "Starship console",
    .period_ms = 200,
    .create = create,
    .update = update,
    .destroy = destroy,
};
