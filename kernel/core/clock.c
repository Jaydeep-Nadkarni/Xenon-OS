/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — TSC-based monotonic clock.
 */
#include <arch/cpu.h>
#include <xenon/clock.h>

static uint64_t entry;
static uint64_t frequency;

uint64_t ticks_to_us(uint64_t ticks, uint64_t hz)
{
    if (hz == 0)
        return 0;
    /*
     * Split into whole seconds and remainder so neither product overflows:
     * rem < hz, and hz is bounded (validated < 2^40 Hz) by the caller, so
     * rem * 1e6 < 2^60.
     */
    uint64_t seconds = ticks / hz;
    uint64_t rem = ticks % hz;
    return seconds * 1000000u + (rem * 1000000u) / hz;
}

void clock_init(uint64_t entry_ticks, uint64_t hz)
{
    entry = entry_ticks;
    frequency = hz;
}

bool clock_calibrated(void)
{
    return frequency != 0;
}

uint64_t clock_frequency_hz(void)
{
    return frequency;
}

uint64_t clock_ticks(void)
{
    return arch_read_timestamp();
}

uint64_t clock_entry_ticks(void)
{
    return entry;
}

bool clock_ticks_to_us(uint64_t ticks, uint64_t *us)
{
    if (!frequency)
        return false;
    *us = ticks_to_us(ticks, frequency);
    return true;
}
