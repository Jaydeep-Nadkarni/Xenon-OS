/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — startup screen.
 */
#ifndef XENON_SPLASH_H
#define XENON_SPLASH_H

#include <stdint.h>
#include <xenon/drivers/framebuffer.h>

/*
 * Clear the screen and draw the XENON OS header. Returns the header height
 * in pixels; the console should start at that offset.
 */
uint32_t splash_draw(const struct framebuffer *fb);

#endif /* XENON_SPLASH_H */
