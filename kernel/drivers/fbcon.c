/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — framebuffer text console.
 *
 * Design: the console keeps a character-cell grid in ordinary (write-back)
 * kernel memory that mirrors what is on screen. Scrolling shifts the grid and
 * redraws only cells whose content actually changes, so the slow
 * write-combining framebuffer is never read and sparse text scrolls cheaply.
 *
 * The grid is statically sized (no allocator exists yet). Displays larger
 * than FBCON_MAX_COLS x FBCON_MAX_ROWS cells use the top-left portion only.
 */
#include <xenon/compiler.h>
#include <xenon/drivers/fbcon.h>
#include <xenon/font.h>
#include <xenon/string.h>

#define FBCON_MAX_COLS 240   /* 1920 px / 8 */
#define FBCON_MAX_ROWS 100   /* 1600 px / 16 */
#define FBCON_TAB      4
#define CURSOR_HEIGHT  2

struct cell {
    uint8_t ch;
    uint8_t attr;            /* low nibble fg, high nibble bg (theme_color) */
};
XN_STATIC_ASSERT(THEME_COLOR_COUNT <= 16, "theme colours must fit a nibble");

static struct {
    const struct framebuffer *fb;
    uint32_t pixel[THEME_COLOR_COUNT];
    uint32_t x0, y0;          /* pixel origin of cell (0, 0) */
    uint32_t cols, rows;
    uint32_t cx, cy;          /* cursor cell */
    uint8_t attr;             /* current attribute */
    bool cursor_visible;
    bool cursor_drawn;
    bool active;
} con;

static struct cell grid[FBCON_MAX_ROWS][FBCON_MAX_COLS];

static inline uint8_t make_attr(enum theme_color fg, enum theme_color bg)
{
    return (uint8_t)((fg & 0xf) | ((bg & 0xf) << 4));
}

static inline uint8_t default_attr(void)
{
    return make_attr(THEME_FG, THEME_BG);
}

static void draw_cell(uint32_t col, uint32_t row)
{
    const struct cell *c = &grid[row][col];
    fb_draw_glyph(con.fb, con.x0 + col * FONT_WIDTH, con.y0 + row * FONT_HEIGHT,
                  font_glyph(c->ch), 1,
                  con.pixel[c->attr & 0xf], con.pixel[c->attr >> 4], true);
}

static void cursor_erase(void)
{
    if (con.cursor_drawn) {
        draw_cell(con.cx, con.cy);
        con.cursor_drawn = false;
    }
}

static void cursor_draw(void)
{
    /* cx == cols means "wrap pending"; there is no cell to mark yet. */
    if (!con.cursor_visible || con.cursor_drawn || con.cx >= con.cols)
        return;
    fb_fill_rect(con.fb, con.x0 + con.cx * FONT_WIDTH,
                 con.y0 + con.cy * FONT_HEIGHT + FONT_HEIGHT - CURSOR_HEIGHT,
                 FONT_WIDTH, CURSOR_HEIGHT, con.pixel[con.attr & 0xf]);
    con.cursor_drawn = true;
}

bool fbcon_init(const struct framebuffer *fb, uint32_t top_px)
{
    uint32_t margin = fb->width >= 640 ? 16 : 0;
    if (top_px >= fb->height || fb->width <= 2 * margin)
        return false;

    uint32_t cols = (fb->width - 2 * margin) / FONT_WIDTH;
    uint32_t rows = (fb->height - top_px - margin) / FONT_HEIGHT;
    if (cols == 0 || rows == 0)
        return false;
    if (cols > FBCON_MAX_COLS)
        cols = FBCON_MAX_COLS;
    if (rows > FBCON_MAX_ROWS)
        rows = FBCON_MAX_ROWS;

    con.fb = fb;
    for (int i = 0; i < THEME_COLOR_COUNT; i++)
        con.pixel[i] = fb_pack_rgb(fb, theme_palette[i].r, theme_palette[i].g,
                                   theme_palette[i].b);
    con.x0 = margin;
    con.y0 = top_px;
    con.cols = cols;
    con.rows = rows;
    con.attr = default_attr();
    con.cursor_visible = false;
    con.cursor_drawn = false;
    con.active = true;
    fbcon_clear();
    return true;
}

bool fbcon_active(void)
{
    return con.active;
}

uint32_t fbcon_cols(void) { return con.active ? con.cols : 0; }
uint32_t fbcon_rows(void) { return con.active ? con.rows : 0; }

void fbcon_clear(void)
{
    if (!con.active)
        return;
    con.cursor_drawn = false;
    uint8_t blank_attr = make_attr(THEME_FG, (enum theme_color)(con.attr >> 4));
    for (uint32_t r = 0; r < con.rows; r++)
        for (uint32_t c = 0; c < con.cols; c++)
            grid[r][c] = (struct cell){ ' ', blank_attr };
    /* Clear the whole region below `top_px`, margins included. */
    fb_fill_rect(con.fb, 0, con.y0, con.fb->width, con.fb->height - con.y0,
                 con.pixel[con.attr >> 4]);
    con.cx = con.cy = 0;
    cursor_draw();
}

/* Scroll up one line, redrawing only cells whose content changes. */
static void scroll(void)
{
    for (uint32_t r = 0; r + 1 < con.rows; r++) {
        for (uint32_t c = 0; c < con.cols; c++) {
            struct cell next = grid[r + 1][c];
            struct cell *cur = &grid[r][c];
            if (cur->ch != next.ch || cur->attr != next.attr) {
                *cur = next;
                draw_cell(c, r);
            }
        }
    }
    uint32_t last = con.rows - 1;
    struct cell blank = { ' ', make_attr(THEME_FG, (enum theme_color)(con.attr >> 4)) };
    for (uint32_t c = 0; c < con.cols; c++) {
        struct cell *cur = &grid[last][c];
        if (cur->ch != blank.ch || cur->attr != blank.attr) {
            *cur = blank;
            draw_cell(c, last);
        }
    }
}

static void newline(void)
{
    con.cx = 0;
    if (con.cy + 1 < con.rows)
        con.cy++;
    else
        scroll();
}

static void put_raw(char ch)
{
    switch (ch) {
    case '\n':
        newline();
        return;
    case '\r':
        con.cx = 0;
        return;
    case '\b':
        if (con.cx > 0)
            con.cx--;
        return;
    case '\t': {
        uint32_t next = (con.cx / FBCON_TAB + 1) * FBCON_TAB;
        while (con.cx < next && con.cx < con.cols)
            put_raw(' ');
        return;
    }
    default:
        break;
    }
    if (con.cx >= con.cols)
        newline();
    grid[con.cy][con.cx] = (struct cell){ (uint8_t)ch, con.attr };
    draw_cell(con.cx, con.cy);
    con.cx++;
}

void fbcon_putc(char c)
{
    if (!con.active)
        return;
    cursor_erase();
    put_raw(c);
    cursor_draw();
}

void fbcon_write(const char *s, size_t n)
{
    if (!con.active)
        return;
    cursor_erase();
    for (size_t i = 0; i < n; i++)
        put_raw(s[i]);
    cursor_draw();
}

void fbcon_set_color(enum theme_color fg, enum theme_color bg)
{
    if (fg >= THEME_COLOR_COUNT || bg >= THEME_COLOR_COUNT)
        return;
    con.attr = make_attr(fg, bg);
}

void fbcon_set_cursor_visible(bool visible)
{
    if (!con.active)
        return;
    if (!visible)
        cursor_erase();
    con.cursor_visible = visible;
    cursor_draw();
}
