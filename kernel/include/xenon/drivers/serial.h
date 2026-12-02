/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — 16550-compatible UART (COM1) driver.
 */
#ifndef XENON_DRIVERS_SERIAL_H
#define XENON_DRIVERS_SERIAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Initialise COM1 at 115200 8N1 with FIFOs enabled. Performs a loopback
 * self-test; returns false (and leaves the port unused) if no working UART
 * responds.
 */
bool serial_init(void);
bool serial_present(void);

void serial_putc(char c);                 /* "\n" is sent as "\r\n" */
void serial_write(const char *s, size_t n);

/*
 * Route COM1's receive interrupt (ISA IRQ 4) and start buffering input.
 * Returns false if there is no UART or the IRQ cannot be routed.
 */
bool serial_enable_rx_interrupt(void);

/* Received bytes waiting in the buffer / dropped because it was full. */
bool serial_rx_pending(void);
uint32_t serial_rx_dropped(void);

/* Non-blocking read from the receive buffer. Returns the byte, or -1. */
int serial_try_getc(void);

#endif /* XENON_DRIVERS_SERIAL_H */
