/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — startup screen header.
 *
 * Layout (scale S = 4 on displays >= 640 px wide, else 2):
 *
 *   XENON OS                                   v0.1.0 · x86_64   <- title, 16*S px
 *   Engineered for Speed.                                         <- tagline
 *   ────────────────────────────────────────────────────────────  <- accent rule
 *   [console starts here]
 */
#include <stdbool.h>
#include <xenon/font.h>
#include <xenon/splash.h>
#include <xenon/string.h>
#include <xenon/theme.h>
#include <xenon/version.h>

#define MARGIN       16
#define RULE_HEIGHT  2

static uint32_t pixel(const struct framebuffer *fb, enum theme_color c)
{
    return fb_pack_rgb(fb, theme_palette[c].r, theme_palette[c].g, theme_palette[c].b);
}

/* Draw `s` at (x, y) with transparent background; returns the end x. */
static uint32_t draw_text(const struct framebuffer *fb, uint32_t x, uint32_t y,
                          const char *s, uint32_t scale, enum theme_color color)
{
    uint32_t fg = pixel(fb, color);
    for (; *s; s++) {
        fb_draw_glyph(fb, x, y, font_glyph((unsigned char)*s), scale, fg, 0, false);
        x += FONT_WIDTH * scale;
    }
    return x;
}

uint32_t splash_draw(const struct framebuffer *fb)
{
    fb_fill_rect(fb, 0, 0, fb->width, fb->height, pixel(fb, THEME_BG));

    /* Too small for a header: give the whole screen to the console. */
    if (fb->width < 320 || fb->height < 240)
        return 0;

    uint32_t scale = fb->width >= 640 ? 4 : 2;
    uint32_t y = MARGIN;
    uint32_t x = MARGIN;

    x = draw_text(fb, x, y, "XENON", scale, THEME_ACCENT);
    draw_text(fb, x + FONT_WIDTH * scale / 2, y, "OS", scale, THEME_FG);

    /* Version tag, right-aligned on the title's baseline row. */
    static const char tag[] = "v" XENON_VERSION "  " XENON_ARCH "  " XENON_BUILD_TYPE;
    uint32_t tag_w = (uint32_t)(sizeof(tag) - 1) * FONT_WIDTH;
    if (fb->width > tag_w + 2 * MARGIN)
        draw_text(fb, fb->width - MARGIN - tag_w,
                  y + FONT_HEIGHT * scale - FONT_HEIGHT, tag, 1, THEME_DIM);

    y += FONT_HEIGHT * scale + 4;
    draw_text(fb, MARGIN, y, XENON_TAGLINE, scale / 2, THEME_DIM);
    y += FONT_HEIGHT * (scale / 2) + 12;

    fb_fill_rect(fb, MARGIN, y, fb->width - 2 * MARGIN, RULE_HEIGHT, pixel(fb, THEME_ACCENT));
    y += RULE_HEIGHT + 12;
    return y;
}
