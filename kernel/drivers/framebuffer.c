/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — linear framebuffer driver.
 *
 * Framebuffer memory is mapped write-combining by Limine. The driver only
 * ever writes to it (never reads back), which keeps WC memory fast.
 */
#include <xenon/drivers/framebuffer.h>
#include <xenon/font.h>

/* Largest framebuffer accepted (16K x 16K); guards size arithmetic. */
#define FB_MAX_DIMENSION 16384u

const char *fb_status_str(enum fb_status status)
{
    switch (status) {
    case FB_OK:           return "ok";
    case FB_ERR_NULL:     return "null framebuffer address";
    case FB_ERR_GEOMETRY: return "invalid framebuffer geometry";
    case FB_ERR_FORMAT:   return "unsupported pixel format (need 32 bpp RGB)";
    }
    return "unknown framebuffer error";
}

static bool channel_ok(uint8_t size, uint8_t shift)
{
    return size >= 1 && size <= 8 && (uint32_t)shift + size <= 32;
}

enum fb_status fb_init(struct framebuffer *fb, const struct fb_desc *d)
{
    if (d->address == 0)
        return FB_ERR_NULL;
    if (d->width == 0 || d->height == 0 ||
        d->width > FB_MAX_DIMENSION || d->height > FB_MAX_DIMENSION)
        return FB_ERR_GEOMETRY;
    if (!d->rgb_model || d->bpp != 32)
        return FB_ERR_FORMAT;
    /* width <= 16K, so width * 4 cannot overflow. */
    if (d->pitch < d->width * 4 || d->pitch > (uint64_t)FB_MAX_DIMENSION * 4 * 2)
        return FB_ERR_GEOMETRY;
    if (!channel_ok(d->red_size, d->red_shift) ||
        !channel_ok(d->green_size, d->green_shift) ||
        !channel_ok(d->blue_size, d->blue_shift))
        return FB_ERR_FORMAT;

    fb->base = (volatile uint8_t *)d->address;
    fb->width = (uint32_t)d->width;
    fb->height = (uint32_t)d->height;
    fb->pitch = (uint32_t)d->pitch;
    fb->red_size = d->red_size;
    fb->red_shift = d->red_shift;
    fb->green_size = d->green_size;
    fb->green_shift = d->green_shift;
    fb->blue_size = d->blue_size;
    fb->blue_shift = d->blue_shift;
    return FB_OK;
}

static uint32_t scale_channel(uint8_t v, uint8_t size, uint8_t shift)
{
    /* Keep the most significant `size` bits of the 8-bit value. */
    return ((uint32_t)v >> (8 - size)) << shift;
}

uint32_t fb_pack_rgb(const struct framebuffer *fb, uint8_t r, uint8_t g, uint8_t b)
{
    return scale_channel(r, fb->red_size, fb->red_shift) |
           scale_channel(g, fb->green_size, fb->green_shift) |
           scale_channel(b, fb->blue_size, fb->blue_shift);
}

static inline volatile uint32_t *row_ptr(const struct framebuffer *fb, uint32_t y)
{
    return (volatile uint32_t *)(fb->base + (uint64_t)y * fb->pitch);
}

void fb_fill_rect(const struct framebuffer *fb, uint32_t x, uint32_t y,
                  uint32_t w, uint32_t h, uint32_t pixel)
{
    if (x >= fb->width || y >= fb->height)
        return;
    if (w > fb->width - x)
        w = fb->width - x;
    if (h > fb->height - y)
        h = fb->height - y;
    for (uint32_t j = 0; j < h; j++) {
        volatile uint32_t *row = row_ptr(fb, y + j) + x;
        for (uint32_t i = 0; i < w; i++)
            row[i] = pixel;
    }
}

void fb_draw_glyph(const struct framebuffer *fb, uint32_t x, uint32_t y,
                   const uint8_t *rows, uint32_t scale,
                   uint32_t fg, uint32_t bg, bool opaque)
{
    if (scale == 0 || x >= fb->width || y >= fb->height)
        return;
    uint32_t max_w = fb->width - x;
    uint32_t max_h = fb->height - y;

    for (uint32_t gy = 0; gy < FONT_HEIGHT; gy++) {
        uint8_t bits = rows[gy];
        for (uint32_t sy = 0; sy < scale; sy++) {
            uint32_t py = gy * scale + sy;
            if (py >= max_h)
                return;
            volatile uint32_t *row = row_ptr(fb, y + py) + x;
            for (uint32_t gx = 0; gx < FONT_WIDTH; gx++) {
                bool on = (bits >> (7 - gx)) & 1;
                if (!on && !opaque)
                    continue;
                uint32_t pixel = on ? fg : bg;
                for (uint32_t sx = 0; sx < scale; sx++) {
                    uint32_t px = gx * scale + sx;
                    if (px < max_w)
                        row[px] = pixel;
                }
            }
        }
    }
}
