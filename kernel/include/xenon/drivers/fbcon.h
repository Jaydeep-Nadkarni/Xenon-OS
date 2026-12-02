/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — text console rendered on a linear framebuffer.
 *
 * The console occupies the framebuffer from `top_px` to the bottom edge,
 * leaving the area above it (the startup header) untouched.
 */
#ifndef XENON_DRIVERS_FBCON_H
#define XENON_DRIVERS_FBCON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <xenon/drivers/framebuffer.h>
#include <xenon/theme.h>

/* Initialise on `fb` (which must outlive the console). False if it does not fit. */
bool fbcon_init(const struct framebuffer *fb, uint32_t top_px);
bool fbcon_active(void);

void fbcon_putc(char c);
void fbcon_write(const char *s, size_t n);
void fbcon_set_color(enum theme_color fg, enum theme_color bg);
void fbcon_clear(void);
void fbcon_set_cursor_visible(bool visible);

/* Grid dimensions in character cells (0 if inactive). */
uint32_t fbcon_cols(void);
uint32_t fbcon_rows(void);

#endif /* XENON_DRIVERS_FBCON_H */
