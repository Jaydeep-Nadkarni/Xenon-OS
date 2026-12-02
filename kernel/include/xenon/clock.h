/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — monotonic time based on the CPU timestamp counter.
 *
 * V0.1 has no timer interrupts. Time is derived from RDTSC using the
 * frequency reported by the bootloader. Without that frequency, only raw
 * tick counts are available and conversions report failure.
 */
#ifndef XENON_CLOCK_H
#define XENON_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

/* `entry_ticks` is the timestamp taken at kernel entry; `hz` 0 = unknown. */
void clock_init(uint64_t entry_ticks, uint64_t hz);
bool clock_calibrated(void);
uint64_t clock_frequency_hz(void);

uint64_t clock_ticks(void);
uint64_t clock_entry_ticks(void);

/* Convert ticks to microseconds; returns false if the clock is uncalibrated. */
bool clock_ticks_to_us(uint64_t ticks, uint64_t *us);

/* Pure helper (host-testable): ticks * 1e6 / hz without 64-bit overflow. */
uint64_t ticks_to_us(uint64_t ticks, uint64_t hz);

#endif /* XENON_CLOCK_H */
