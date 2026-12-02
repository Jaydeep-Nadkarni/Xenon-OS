/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86 port I/O.
 *
 * Only legacy PC platform drivers (16550 UART, i8042, reset control) use
 * these; they are inherently x86-specific.
 */
#ifndef XENON_ARCH_IO_H
#define XENON_ARCH_IO_H

#include <stdint.h>

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port) : "memory");
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port) : "memory");
    return value;
}

/*
 * Short delay (~1 us on real hardware) by writing to the POST diagnostic
 * port 0x80, which is unused after firmware hand-off. Used between
 * back-to-back accesses to slow legacy devices.
 */
static inline void io_wait(void)
{
    outb(0x80, 0);
}

#endif /* XENON_ARCH_IO_H */
