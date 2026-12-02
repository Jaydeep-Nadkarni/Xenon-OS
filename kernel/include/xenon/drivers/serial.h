/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — 16550-compatible UART (COM1) driver.
 */
#ifndef XENON_DRIVERS_SERIAL_H
#define XENON_DRIVERS_SERIAL_H

#include <stdbool.h>
#include <stddef.h>

/*
 * Initialise COM1 at 115200 8N1 with FIFOs enabled. Performs a loopback
 * self-test; returns false (and leaves the port unused) if no working UART
 * responds.
 */
bool serial_init(void);
bool serial_present(void);

void serial_putc(char c);                 /* "\n" is sent as "\r\n" */
void serial_write(const char *s, size_t n);

/* Non-blocking read. Returns the byte, or -1 if none is available. */
int serial_try_getc(void);

#endif /* XENON_DRIVERS_SERIAL_H */
