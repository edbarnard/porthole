// Classic Mac face: a 1-bit desktop in the style of the late-80s Macintosh (dithered
// grey desktop, menu bar, window with a striped title bar) showing a big pixel-font
// clock, with a dogcow wandering along the bottom who now and then says "Moof!".
//
// Everything is drawn at 240x240 "Mac pixels", each shown as 2x2 screen pixels, into an
// 8-bit greyscale canvas, so it stays crisp and blocky. The font and sprites are drawn
// for this face.
#include "../clock_face.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define LW 240  // logical (Mac pixel) width and height
#define PX 2    // screen pixels per Mac pixel
#define WHITE 255
#define BLACK 0

// Layout, in Mac pixels. The screen is round: keep things inside radius 120.
#define MENU_Y 34  // menu bar: white 34..49, black rule at 50
#define WIN_X 26
#define WIN_Y 62
#define WIN_W 189
#define WIN_H 99
#define TITLE_H 19  // title bar including its bottom rule
#define COW_Y 182  // top of the dogcow sprite; its feet stand at y 202
#define COW_MIN_X 34
#define COW_MAX_X 172
#define BALLOON_W 38
#define BALLOON_H 14
#define BALLOON_Y 165

#define TICK_MS 100
#define MOOF_TICKS 25
#define TURN_TICKS 8

static lv_obj_t *s_canvas;
// Allocated once and kept: an old screen can still be drawn briefly after destroy().
static lv_draw_buf_t *s_buf;
static int s_sec = -1, s_min = -1, s_mday = -1;
static struct tm s_now;

// --- Font: bold, in the spirit of the classic system font. Rows are separated by
// spaces; rows 0..7 sit on the baseline, rows 8..9 are descenders.
typedef struct {
    char c;
    const char *rows;
} glyph_t;

static const glyph_t FONT[] = {
    {'0', ".####. ##..## ##..## ##..## ##..## ##..## ##..## .####."},
    {'1', "...##. ..###. .####. ...##. ...##. ...##. ...##. ...##."},
    {'2', ".####. ##..## ....## ...##. ..##.. .##... ##.... ######"},
    {'3', ".####. ##..## ....## ..###. ....## ....## ##..## .####."},
    {'4', "...##. ..###. .####. ##.##. ###### ...##. ...##. ...##."},
    {'5', "###### ##.... #####. ....## ....## ....## ##..## .####."},
    {'6', "..###. .##... ##.... #####. ##..## ##..## ##..## .####."},
    {'7', "###### ....## ...##. ...##. ..##.. ..##.. .##... .##..."},
    {'8', ".####. ##..## ##..## .####. ##..## ##..## ##..## .####."},
    {'9', ".####. ##..## ##..## ##..## .##### ....## ...##. .###.."},
    {':', ".. ## ## .. .. ## ## .."},
    {',', ".. .. .. .. .. .. ## ## .# #."},
    {'!', "## ## ## ## ## ## .. ##"},
    {'A', ".####. ##..## ##..## ##..## ###### ##..## ##..## ##..##"},
    {'C', ".####. ##..## ##.... ##.... ##.... ##.... ##..## .####."},
    {'D', "#####. ##..## ##..## ##..## ##..## ##..## ##..## #####."},
    {'E', "##### ##... ##... ####. ##... ##... ##... #####"},
    {'F', "##### ##... ##... ####. ##... ##... ##... ##..."},
    {'J', "....## ....## ....## ....## ....## ##..## ##..## .####."},
    {'M', "##....## ###..### ######## ##.##.## ##....## ##....## ##....## ##....##"},
    {'N', "##...## ###..## ####.## ##.#### ##..### ##...## ##...## ##...##"},
    {'O', ".####. ##..## ##..## ##..## ##..## ##..## ##..## .####."},
    {'P', "#####. ##..## ##..## ##..## #####. ##.... ##.... ##...."},
    {'S', ".####. ##..## ##.... .####. ....## ....## ##..## .####."},
    {'T', "###### ..##.. ..##.. ..##.. ..##.. ..##.. ..##.. ..##.."},
    {'W', "##....## ##....## ##....## ##....## ##.##.## ######## ###..### ##....##"},
    {'a', "...... ...... .####. ....## .##### ##..## ##..## .#####"},
    {'b', "##.... ##.... #####. ##..## ##..## ##..## ##..## #####."},
    {'c', "...... ...... .####. ##..## ##.... ##.... ##..## .####."},
    {'d', "....## ....## .##### ##..## ##..## ##..## ##..## .#####"},
    {'e', "...... ...... .####. ##..## ###### ##.... ##..## .####."},
    {'f', ".### ##.. ##.. #### ##.. ##.. ##.. ##.."},
    {'g', "...... ...... .##### ##..## ##..## ##..## ##..## .##### ....## .####."},
    {'h', "##.... ##.... #####. ##..## ##..## ##..## ##..## ##..##"},
    {'i', "## .. ## ## ## ## ## ##"},
    {'k', "##.... ##.... ##..## ##.##. ####.. ####.. ##.##. ##..##"},
    {'l', "## ## ## ## ## ## ## ##"},
    {'n', "...... ...... #####. ##..## ##..## ##..## ##..## ##..##"},
    {'o', "...... ...... .####. ##..## ##..## ##..## ##..## .####."},
    {'p', "...... ...... #####. ##..## ##..## ##..## ##..## #####. ##.... ##...."},
    {'r', "..... ..... ##.## ####. ##... ##... ##... ##..."},
    {'s', "...... ...... .##### ##.... .####. ....## ....## #####."},
    {'t', ".##. .##. #### .##. .##. .##. .##. ..##"},
    {'u', "...... ...... ##..## ##..## ##..## ##..## ##..## .#####"},
    {'v', "...... ...... ##..## ##..## ##..## ##..## .####. ..##.."},
    {'w', "........ ........ ##....## ##....## ##.##.## ##.##.## ######## .##..##."},
    {'y', "...... ...... ##..## ##..## ##..## ##..## ##..## .##### ....## .####."},
};
#define SPACE_W 3

// --- Sprites: '#' black, 'o' white, ' ' transparent. Drawn facing right.
#define COW_W 34
#define COW_H 21
#define COW_HEAD_X 26  // where the speech balloon points, from the sprite's left
static const char *const COW_BODY[16] = {
    "                       #####",
    "                      #ooooo#",
    "                     ###ooooo#",
    "                    ####ooo#oo#",
    "                    ####ooo#oo##",
    "                   #####oooooooo#",
    "         ##############ooooooooo##",
    "  #    ##oooooooooooooooooooooooo#",
    "  #  ##oo###oooooooooooooooooooo#",
    "   ##ooo#####ooooooooooooooo####",
    "   #oooo#####oooooooooooo###",
    "   #oo#oo###ooooooooooooo#",
    "   #o###oooooooo###oooooo#",
    "   #o###ooooooo#####ooooo#",
    "    #o#ooooooooo###ooooo#",
    "     #oooooooooooooooooo#",
};
// Legs, two frames: standing, and mid-stride.
static const char *const COW_LEGS[2][5] = {
    {
        "     #oo##oo######oo##oo#",
        "     #oo##oo#    #oo##oo#",
        "     #oo##oo#    #oo##oo#",
        "     #oo##oo#    #oo##oo#",
        "     ########    ########",
    },
    {
        "     #oo##oo######oo##oo#",
        "     #oo##oo#    #oo##oo#",
        "    #oo##oo#      #oo##oo#",
        "   #oo##oo#        #oo##oo#",
        "   ########        ########",
    },
};

#define ICON_W 12
#define ICON_H 8
static const char *const MENU_ICON[ICON_H] = {
    "         ## ",
    " #      #oo#",
    "  #######oo#",
    "  #o##ooooo#",
    "  #oo###o## ",
    "  #######   ",
    "  # #  # #  ",
    "  # #  # #  ",
};

// --- Drawing into the canvas, in Mac pixels

static void fill(int x, int y, int w, int h, uint8_t c)
{
    int x2 = LV_MIN(x + w, LW), y2 = LV_MIN(y + h, LW);
    x = LV_MAX(x, 0);
    y = LV_MAX(y, 0);
    if (x >= x2 || y >= y2) {
        return;
    }
    uint32_t stride = s_buf->header.stride;
    for (int yy = y; yy < y2; yy++) {
        uint8_t *row = s_buf->data + (uint32_t)(yy * PX) * stride + x * PX;
        for (int i = 0; i < PX; i++) {
            memset(row + i * stride, c, (size_t)(x2 - x) * PX);
        }
    }
}

// The classic 50% grey desktop: a checkerboard of Mac pixels.
static void desktop(int x, int y, int w, int h)
{
    for (int yy = y; yy < y + h; yy++) {
        for (int xx = x; xx < x + w; xx++) {
            fill(xx, yy, 1, 1, ((xx + yy) & 1) ? BLACK : WHITE);
        }
    }
}

// One sprite row, `w` wide (shorter strings are padded with transparency); `flip`
// mirrors it. `halo`: instead of the pixels, paint white around them, so the sprite
// stands out from the desktop pattern.
static void sprite_row(int x, int y, const char *row, int w, bool flip, bool halo)
{
    int len = (int)strlen(row);
    for (int i = 0; i < len; i++) {
        if (row[i] == ' ') {
            continue;
        }
        int px = x + (flip ? w - 1 - i : i);
        if (halo) {
            fill(px - 1, y - 1, 3, 3, WHITE);
        } else {
            fill(px, y, 1, 1, row[i] == '#' ? BLACK : WHITE);
        }
    }
}

static const glyph_t *find_glyph(char c)
{
    for (size_t i = 0; i < sizeof(FONT) / sizeof(FONT[0]); i++) {
        if (FONT[i].c == c) {
            return &FONT[i];
        }
    }
    return NULL;
}

static int glyph_w(const glyph_t *g)
{
    return g ? (int)strcspn(g->rows, " ") : SPACE_W;
}

static int text_w(const char *s, int scale)
{
    int w = 0;
    for (; *s; s++) {
        w += (glyph_w(find_glyph(*s)) + 1) * scale;
    }
    return w > 0 ? w - scale : 0;
}

// Draw `s` with its top-left at (x, y), each font pixel `scale` Mac pixels square.
static void text(int x, int y, const char *s, int scale, uint8_t c)
{
    for (; *s; s++) {
        const glyph_t *g = find_glyph(*s);
        int w = glyph_w(g);
        if (g) {
            int col = 0, row = 0;
            for (const char *p = g->rows; *p; p++) {
                if (*p == ' ') {
                    row++;
                    col = 0;
                    continue;
                }
                if (*p == '#') {
                    fill(x + col * scale, y + row * scale, scale, scale, c);
                }
                col++;
            }
        }
        x += (w + 1) * scale;
    }
}

static void invalidate(int x, int y, int w, int h)
{
    lv_area_t o;
    lv_obj_get_coords(s_canvas, &o);
    lv_area_t a = {
        .x1 = o.x1 + x * PX,
        .y1 = o.y1 + y * PX,
        .x2 = o.x1 + (x + w) * PX - 1,
        .y2 = o.y1 + (y + h) * PX - 1,
    };
    lv_obj_invalidate_area(s_canvas, &a);
}

// --- The scene

static void draw_menu_bar(void)
{
    fill(0, MENU_Y, LW, 16, WHITE);
    fill(0, MENU_Y + 16, LW, 1, BLACK);
    static const char *const ITEMS[] = {"File", "Edit", "Special"};
    const int gap = 10;
    int w = ICON_W;
    for (int i = 0; i < 3; i++) {
        w += gap + text_w(ITEMS[i], 1);
    }
    int x = (LW - w) / 2;
    for (int r = 0; r < ICON_H; r++) {
        sprite_row(x, MENU_Y + 4 + r, MENU_ICON[r], ICON_W, false, false);
    }
    x += ICON_W + gap;
    for (int i = 0; i < 3; i++) {
        text(x, MENU_Y + 4, ITEMS[i], 1, BLACK);
        x += text_w(ITEMS[i], 1) + gap;
    }
}

static void draw_window_frame(void)
{
    // Frame, drop shadow, title bar rule
    fill(WIN_X, WIN_Y, WIN_W, WIN_H, BLACK);
    fill(WIN_X + 1, WIN_Y + 1, WIN_W - 2, WIN_H - 2, WHITE);
    fill(WIN_X + 1, WIN_Y + WIN_H, WIN_W, 1, BLACK);
    fill(WIN_X + WIN_W, WIN_Y + 1, 1, WIN_H, BLACK);
    fill(WIN_X, WIN_Y + TITLE_H, WIN_W, 1, BLACK);

    // Title bar stripes
    for (int r = 0; r < 6; r++) {
        fill(WIN_X + 2, WIN_Y + 4 + 2 * r, WIN_W - 4, 1, BLACK);
    }
    // Close box
    fill(WIN_X + 8, WIN_Y + 4, 13, 11, WHITE);
    fill(WIN_X + 9, WIN_Y + 4, 11, 11, BLACK);
    fill(WIN_X + 10, WIN_Y + 5, 9, 9, WHITE);
    // Title
    const char *title = "Clock";
    int tw = text_w(title, 1);
    int tx = WIN_X + (WIN_W - tw) / 2;
    fill(tx - 6, WIN_Y + 4, tw + 12, 11, WHITE);
    text(tx, WIN_Y + 6, title, 1, BLACK);
}

#define CONTENT_X (WIN_X + 1)
#define CONTENT_Y (WIN_Y + TITLE_H + 1)
#define CONTENT_W (WIN_W - 2)
#define CONTENT_H (WIN_H - TITLE_H - 2)

static void draw_window_content(void)
{
    static const char *const DAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                       "Thursday", "Friday", "Saturday"};
    static const char *const MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    fill(CONTENT_X, CONTENT_Y, CONTENT_W, CONTENT_H, WHITE);

    int h12 = s_now.tm_hour % 12 ? s_now.tm_hour % 12 : 12;
    char hm[8], sec[4], date[32];
    snprintf(hm, sizeof(hm), "%d:%02d", h12, s_now.tm_min);
    snprintf(sec, sizeof(sec), ":%02d", s_now.tm_sec);
    snprintf(date, sizeof(date), "%s, %s %d", DAYS[s_now.tm_wday % 7], MONTHS[s_now.tm_mon % 12],
             s_now.tm_mday);
    const char *ampm = s_now.tm_hour < 12 ? "AM" : "PM";

    const int big = 3, gap = 4;
    int hm_w = text_w(hm, big);
    int side_w = LV_MAX(text_w(sec, 1), text_w("PM", 1));
    int block_h = 8 * big + 12 + 8;
    int x = CONTENT_X + (CONTENT_W - (hm_w + gap + side_w)) / 2;
    int y = CONTENT_Y + (CONTENT_H - block_h) / 2;
    text(x, y, hm, big, BLACK);
    text(x + hm_w + gap, y, ampm, 1, BLACK);
    text(x + hm_w + gap, y + 8 * big - 8, sec, 1, BLACK);

    text(CONTENT_X + (CONTENT_W - text_w(date, 1)) / 2, y + 8 * big + 12, date, 1, BLACK);
}

// --- The dogcow

typedef enum { COW_WALK, COW_TURN, COW_MOOF } cow_state_t;

static struct {
    int x, dir;  // left edge of the sprite; +1 walking right, -1 left
    cow_state_t state;
    int timer;  // ticks left in COW_TURN / COW_MOOF
    int step;   // walk animation counter
    lv_area_t drawn;  // what was drawn last time, in Mac pixels (x2/y2 exclusive)
    bool has_drawn;
    uint32_t rng;
} s_cow;

static uint32_t rnd(void)
{
    s_cow.rng ^= s_cow.rng << 13;
    s_cow.rng ^= s_cow.rng >> 17;
    s_cow.rng ^= s_cow.rng << 5;
    return s_cow.rng;
}

static void draw_balloon(int x, int head_x)
{
    const int y = BALLOON_Y, w = BALLOON_W, h = BALLOON_H;
    fill(x + 1, y, w - 2, h, BLACK);
    fill(x, y + 1, w, h - 2, BLACK);
    fill(x + 1, y + 1, w - 2, h - 2, WHITE);
    // Tail pointing down at the head: a small outlined triangle opening into the box
    fill(head_x - 1, y + h - 1, 3, 1, WHITE);
    fill(head_x - 1, y + h, 3, 1, BLACK);
    fill(head_x, y + h, 1, 1, WHITE);
    fill(head_x, y + h + 1, 1, 1, BLACK);
    text(x + (w - text_w("Moof!", 1)) / 2, y + 3, "Moof!", 1, BLACK);
}

static void draw_cow(void)
{
    bool flip = s_cow.dir < 0;
    // Sprite plus its 1-pixel halo
    lv_area_t now = {s_cow.x - 1, COW_Y - 1, s_cow.x + COW_W + 1, COW_Y + COW_H + 1};
    int head_x = s_cow.x + (flip ? COW_W - 1 - COW_HEAD_X : COW_HEAD_X);
    int bx = head_x - BALLOON_W / 2;
    if (s_cow.state == COW_MOOF) {
        now.x1 = LV_MIN(now.x1, bx);
        now.x2 = LV_MAX(now.x2, bx + BALLOON_W);
        now.y1 = BALLOON_Y;
    }

    // Erase the old drawing with desktop, then draw the new one
    lv_area_t dirty = now;
    if (s_cow.has_drawn) {
        const lv_area_t *d = &s_cow.drawn;
        desktop(d->x1, d->y1, d->x2 - d->x1, d->y2 - d->y1);
        dirty.x1 = LV_MIN(dirty.x1, d->x1);
        dirty.y1 = LV_MIN(dirty.y1, d->y1);
        dirty.x2 = LV_MAX(dirty.x2, d->x2);
        dirty.y2 = LV_MAX(dirty.y2, d->y2);
    }

    int legs = (s_cow.state == COW_WALK) ? (s_cow.step / 2) % 2 : 0;
    for (int halo = 1; halo >= 0; halo--) {
        for (int r = 0; r < 16; r++) {
            sprite_row(s_cow.x, COW_Y + r, COW_BODY[r], COW_W, flip, halo);
        }
        for (int r = 0; r < 5; r++) {
            sprite_row(s_cow.x, COW_Y + 16 + r, COW_LEGS[legs][r], COW_W, flip, halo);
        }
    }
    if (s_cow.state == COW_MOOF) {
        draw_balloon(bx, head_x);
    }

    s_cow.drawn = now;
    s_cow.has_drawn = true;
    invalidate(dirty.x1, dirty.y1, dirty.x2 - dirty.x1, dirty.y2 - dirty.y1);
}

static void cow_tick(void)
{
    switch (s_cow.state) {
    case COW_WALK:
        s_cow.x += s_cow.dir;
        s_cow.step++;
        if (s_cow.x <= COW_MIN_X || s_cow.x >= COW_MAX_X) {
            s_cow.state = COW_TURN;
            s_cow.timer = TURN_TICKS;
        } else if (rnd() % 120 == 0) {
            s_cow.state = COW_MOOF;
            s_cow.timer = MOOF_TICKS;
        }
        break;
    case COW_TURN:
        if (--s_cow.timer <= 0) {
            s_cow.dir = -s_cow.dir;
            s_cow.state = COW_WALK;
        }
        break;
    case COW_MOOF:
        if (--s_cow.timer <= 0) {
            s_cow.state = COW_WALK;
        }
        break;
    }
    draw_cow();
}

// --- Face interface

static void create(lv_obj_t *screen)
{
    if (!s_buf) {
        s_buf = lv_draw_buf_create(LW * PX, LW * PX, LV_COLOR_FORMAT_L8, LV_STRIDE_AUTO);
        LV_ASSERT_MALLOC(s_buf);
    }
    s_canvas = lv_canvas_create(screen);
    lv_canvas_set_draw_buf(s_canvas, s_buf);
    lv_obj_center(s_canvas);

    s_sec = s_min = s_mday = -1;
    desktop(0, 0, LW, LW);
    draw_menu_bar();
    draw_window_frame();

    s_cow.rng = (uint32_t)lv_tick_get() | 1u;
    s_cow.x = COW_MIN_X + (int)(rnd() % (COW_MAX_X - COW_MIN_X));
    s_cow.dir = (rnd() & 1) ? 1 : -1;
    s_cow.state = COW_WALK;
    s_cow.step = 0;
    s_cow.has_drawn = false;
    draw_cow();
    lv_obj_invalidate(s_canvas);
}

static void update(const struct tm *now, int millis)
{
    (void)millis;
    if (now->tm_sec != s_sec || now->tm_min != s_min || now->tm_mday != s_mday) {
        s_now = *now;
        s_sec = now->tm_sec;
        s_min = now->tm_min;
        s_mday = now->tm_mday;
        draw_window_content();
        invalidate(CONTENT_X, CONTENT_Y, CONTENT_W, CONTENT_H);
    }
    cow_tick();
}

static void destroy(void)
{
    s_canvas = NULL;
}

const clock_face_t face_mac = {
    .name = "mac",
    .title = "Classic Mac",
    .period_ms = TICK_MS,
    .create = create,
    .update = update,
    .destroy = destroy,
};
