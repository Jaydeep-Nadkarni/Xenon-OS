/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — periodic timer tick (generic side).
 *
 * The architecture programs a hardware timer and calls timer_tick() from
 * its interrupt handler. Wall-clock time still comes from the TSC
 * (xenon/clock.h); the tick is the kernel's periodic heartbeat, which the
 * scheduler (V0.4) will build on.
 *
 * The calibration helpers are pure functions, unit-tested on the host.
 */
#ifndef XENON_TIMER_H
#define XENON_TIMER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Ticks per second of the periodic timer. */
#define TIMER_HZ 100

void timer_set_hz(uint32_t hz);
uint32_t timer_hz(void);

/* Interrupt context only. */
void timer_tick(void);

/* Ticks since the timer started. */
uint64_t timer_ticks(void);

/*
 * rate = counter_delta * ref_hz / ref_delta (rounded down), computed without
 * overflow. Returns false for a zero `ref_delta` or `ref_hz`, or if the
 * result or the intermediate product counter_delta * (ref_hz % ref_delta)
 * does not fit in 64 bits (never the case for realistic timer samples).
 */
bool timer_rate_from_sample(uint64_t counter_delta, uint64_t ref_delta, uint64_t ref_hz,
                            uint64_t *rate_hz);

/*
 * Initial count for a periodic timer clocked at `rate_hz` to fire at `hz`,
 * rounded to nearest. Returns false if it falls outside [1, UINT32_MAX].
 */
bool timer_period_count(uint64_t rate_hz, uint32_t hz, uint32_t *count);

/* Median of `n` (1..16) values; sorts `values` in place. */
uint64_t timer_median(uint64_t *values, size_t n);

#endif /* XENON_TIMER_H */
