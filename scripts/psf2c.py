#!/usr/bin/env python3
"""Convert a PSF1 console font (8 px wide) into the XENON OS kernel font table.

Usage: psf2c.py <font.psf[.gz]> <output.c>

Only printable ASCII (0x20..0x7E) is emitted, indexed by code point, using the
font's Unicode table to locate each glyph. Missing glyphs are a hard error.
The generated file is committed; this script exists so it can be regenerated
reproducibly (see kernel/lib/font8x16.c header).
"""
import gzip
import sys

PSF1_MAGIC = b"\x36\x04"
PSF1_MODE512 = 0x01
PSF1_MODEHASTAB = 0x02
PSF1_SEPARATOR = 0xFFFF
PSF1_STARTSEQ = 0xFFFE

FIRST, LAST = 0x20, 0x7E


def load(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] == b"\x1f\x8b":
        data = gzip.decompress(data)
    return data


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: psf2c.py <font.psf[.gz]> <output.c>")
    src, dst = sys.argv[1], sys.argv[2]
    data = load(src)
    if data[:2] != PSF1_MAGIC:
        sys.exit("psf2c: not a PSF1 font")
    mode, height = data[2], data[3]
    if height != 16:
        sys.exit(f"psf2c: expected 16-pixel glyphs, got {height}")
    count = 512 if mode & PSF1_MODE512 else 256
    glyph_base = 4
    table_base = glyph_base + count * height
    if len(data) < table_base:
        sys.exit("psf2c: truncated glyph data")

    # Map Unicode code point -> glyph index.
    cp_to_glyph = {}
    if mode & PSF1_MODEHASTAB:
        pos, glyph = table_base, 0
        in_seq = False
        while glyph < count and pos + 1 < len(data):
            value = data[pos] | (data[pos + 1] << 8)
            pos += 2
            if value == PSF1_SEPARATOR:
                glyph += 1
                in_seq = False
            elif value == PSF1_STARTSEQ:
                in_seq = True
            elif not in_seq:
                cp_to_glyph.setdefault(value, glyph)
    else:
        cp_to_glyph = {i: i for i in range(count)}

    lines = []
    for cp in range(FIRST, LAST + 1):
        if cp not in cp_to_glyph:
            sys.exit(f"psf2c: font has no glyph for U+{cp:04X}")
        g = cp_to_glyph[cp]
        rows = data[glyph_base + g * height: glyph_base + (g + 1) * height]
        hexrows = ", ".join(f"0x{b:02x}" for b in rows)
        ch = chr(cp)
        label = {"\\": "backslash", "'": "quote"}.get(ch, ch)
        lines.append(f"    /* 0x{cp:02x} {label} */ {{ {hexrows} }},")

    with open(dst, "w", newline="\n") as out:
        out.write(
            "/* SPDX-License-Identifier: CC0-1.0 */\n"
            "/*\n"
            " * XENON OS 8x16 bitmap font (printable ASCII only).\n"
            " *\n"
            " * GENERATED FILE - do not edit by hand. Regenerate with:\n"
            " *   scripts/psf2c.py /usr/share/consolefonts/Lat15-Fixed16.psf.gz \\\n"
            " *       kernel/lib/font8x16.c\n"
            " *\n"
            " * Glyphs come from the console-setup 'Fixed' 16-pixel font, derived from\n"
            " * the X11 misc-fixed bitmap fonts, which are in the public domain.\n"
            " * Each glyph is 16 rows of 8 pixels; bit 7 is the leftmost pixel.\n"
            " */\n\n"
            "#include <xenon/font.h>\n\n"
            f"const uint8_t font8x16_glyphs[FONT_GLYPH_COUNT][FONT_HEIGHT] = {{\n"
        )
        out.write("\n".join(lines))
        out.write("\n};\n")


if __name__ == "__main__":
    main()
