/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — linear framebuffer driver.
 *
 * The driver is bootloader-independent: boot code translates whatever the
 * bootloader provides into a `fb_desc`, which fb_init() validates.
 * Only 32 bpp direct-colour (RGB) layouts are supported in V0.1.
 */
#ifndef XENON_DRIVERS_FRAMEBUFFER_H
#define XENON_DRIVERS_FRAMEBUFFER_H

#include <stdbool.h>
#include <stdint.h>

struct fb_desc {
    void *address;      /* virtual address of pixel (0,0) */
    uint64_t width;     /* pixels */
    uint64_t height;    /* pixels */
    uint64_t pitch;     /* bytes per scanline */
    uint16_t bpp;
    bool rgb_model;     /* true if the memory model is direct RGB */
    uint8_t red_size, red_shift;
    uint8_t green_size, green_shift;
    uint8_t blue_size, blue_shift;
};

struct framebuffer {
    volatile uint8_t *base;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint8_t red_size, red_shift;
    uint8_t green_size, green_shift;
    uint8_t blue_size, blue_shift;
};

enum fb_status {
    FB_OK = 0,
    FB_ERR_NULL,            /* no address */
    FB_ERR_GEOMETRY,        /* zero/oversized dimensions, or pitch too small */
    FB_ERR_FORMAT,          /* not 32 bpp direct RGB, or bad channel masks */
};

const char *fb_status_str(enum fb_status status);

/* Validate `desc` and initialise `fb`. `fb` is untouched on failure. */
enum fb_status fb_init(struct framebuffer *fb, const struct fb_desc *desc);

/* Pack an 8-bit-per-channel colour into the framebuffer's pixel format. */
uint32_t fb_pack_rgb(const struct framebuffer *fb, uint8_t r, uint8_t g, uint8_t b);

/* Fill a rectangle (clipped to the framebuffer). */
void fb_fill_rect(const struct framebuffer *fb, uint32_t x, uint32_t y,
                  uint32_t w, uint32_t h, uint32_t pixel);

/*
 * Draw an 8x16 glyph at (x, y) magnified by `scale` (>= 1). Background
 * pixels are written only if `opaque` is true. Clipped to the framebuffer.
 */
void fb_draw_glyph(const struct framebuffer *fb, uint32_t x, uint32_t y,
                   const uint8_t *rows, uint32_t scale,
                   uint32_t fg, uint32_t bg, bool opaque);

#endif /* XENON_DRIVERS_FRAMEBUFFER_H */
