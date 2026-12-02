/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — periodic timer tick and calibration arithmetic.
 */
#include <xenon/timer.h>

static volatile uint64_t ticks;
static uint32_t tick_hz;

void timer_set_hz(uint32_t hz)
{
    tick_hz = hz;
}

uint32_t timer_hz(void)
{
    return tick_hz;
}

void timer_tick(void)
{
    /* Single writer (the timer interrupt on one CPU); readers use an
     * aligned 64-bit load, which is atomic on x86_64. */
    __atomic_store_n(&ticks, ticks + 1, __ATOMIC_RELAXED);
}

uint64_t timer_ticks(void)
{
    return __atomic_load_n(&ticks, __ATOMIC_RELAXED);
}

bool timer_rate_from_sample(uint64_t counter_delta, uint64_t ref_delta, uint64_t ref_hz,
                            uint64_t *rate_hz)
{
    if (ref_delta == 0 || ref_hz == 0)
        return false;
    /*
     * counter_delta * ref_hz / ref_delta
     *   = counter_delta * q + counter_delta * r / ref_delta,
     * with q = ref_hz / ref_delta and r = ref_hz % ref_delta < ref_delta.
     */
    uint64_t q = ref_hz / ref_delta, r = ref_hz % ref_delta;
    uint64_t whole, part;
    if (__builtin_mul_overflow(counter_delta, q, &whole) ||
        __builtin_mul_overflow(counter_delta, r, &part))
        return false;
    uint64_t sum;
    if (__builtin_add_overflow(whole, part / ref_delta, &sum))
        return false;
    *rate_hz = sum;
    return true;
}

bool timer_period_count(uint64_t rate_hz, uint32_t hz, uint32_t *count)
{
    if (hz == 0)
        return false;
    uint64_t c = rate_hz / hz;
    if (rate_hz % hz >= (hz + 1) / 2)
        c++;
    if (c == 0 || c > UINT32_MAX)
        return false;
    *count = (uint32_t)c;
    return true;
}

uint64_t timer_median(uint64_t *v, size_t n)
{
    if (n == 0)
        return 0;
    for (size_t i = 1; i < n; i++) {        /* insertion sort: n is tiny */
        uint64_t x = v[i];
        size_t j = i;
        while (j > 0 && v[j - 1] > x) {
            v[j] = v[j - 1];
            j--;
        }
        v[j] = x;
    }
    return n % 2 ? v[n / 2] : v[n / 2 - 1] + (v[n / 2] - v[n / 2 - 1]) / 2;
}
