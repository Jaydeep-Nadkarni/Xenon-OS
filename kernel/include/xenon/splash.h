/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — startup screen.
 */
#ifndef XENON_SPLASH_H
#define XENON_SPLASH_H

#include <stdint.h>
#include <xenon/drivers/framebuffer.h>

/*
 * Draw the XENON OS header band (background included). Returns its height
 * in pixels, or 0 if the screen is too small for one. The caller owns the
 * area below the header (the console clears it).
 */
uint32_t splash_draw(const struct framebuffer *fb);

#endif /* XENON_SPLASH_H */
