/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — built-in 8x16 bitmap font (printable ASCII).
 */
#ifndef XENON_FONT_H
#define XENON_FONT_H

#include <stdint.h>

#define FONT_WIDTH        8
#define FONT_HEIGHT       16
#define FONT_FIRST_CHAR   0x20
#define FONT_LAST_CHAR    0x7E
#define FONT_GLYPH_COUNT  (FONT_LAST_CHAR - FONT_FIRST_CHAR + 1)

extern const uint8_t font8x16_glyphs[FONT_GLYPH_COUNT][FONT_HEIGHT];

/* Glyph rows for `c`; non-printable characters map to '?'. */
static inline const uint8_t *font_glyph(unsigned char c)
{
    if (c < FONT_FIRST_CHAR || c > FONT_LAST_CHAR)
        c = '?';
    return font8x16_glyphs[c - FONT_FIRST_CHAR];
}

#endif /* XENON_FONT_H */
