/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — visual identity: the fixed colour palette.
 *
 * Xenon discharge glows blue-violet; the accent follows that. Colours are
 * 8-bit sRGB triples and are packed into the framebuffer format at init.
 */
#ifndef XENON_THEME_H
#define XENON_THEME_H

#include <stdint.h>

enum theme_color {
    THEME_BG = 0,     /* background: near-black blue */
    THEME_FG,         /* primary text */
    THEME_DIM,        /* secondary text */
    THEME_ACCENT,     /* xenon blue-violet */
    THEME_OK,         /* success */
    THEME_WARN,       /* warning */
    THEME_ERROR,      /* error */
    THEME_PANIC_BG,   /* panic banner background */
    THEME_WHITE,
    THEME_COLOR_COUNT
};

struct theme_rgb {
    uint8_t r, g, b;
};

static const struct theme_rgb theme_palette[THEME_COLOR_COUNT] = {
    [THEME_BG]       = { 0x0b, 0x0e, 0x14 },
    [THEME_FG]       = { 0xd4, 0xda, 0xe3 },
    [THEME_DIM]      = { 0x6b, 0x76, 0x88 },
    [THEME_ACCENT]   = { 0x7a, 0x8c, 0xff },
    [THEME_OK]       = { 0x5f, 0xd3, 0x8d },
    [THEME_WARN]     = { 0xf2, 0xc1, 0x4e },
    [THEME_ERROR]    = { 0xff, 0x5c, 0x5c },
    [THEME_PANIC_BG] = { 0x5a, 0x0e, 0x14 },
    [THEME_WHITE]    = { 0xff, 0xff, 0xff },
};

#endif /* XENON_THEME_H */
