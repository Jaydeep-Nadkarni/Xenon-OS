/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/core/timer.c calibration arithmetic and the
 * xenon/ringbuf.h interrupt-to-thread queue.
 */
#include <stdint.h>
#include "test.h"
#include <xenon/ringbuf.h>
#include <xenon/timer.h>

TEST(test_rate_from_sample)
{
    uint64_t rate = 0;
    /* KVM's 1 GHz LAPIC clock / 16, sampled for 2 ms of a 2.5 GHz TSC. */
    CHECK(timer_rate_from_sample(125000, 5000000, 2500000000u, &rate));
    CHECK_U64(rate, 62500000);
    /* The values seen in QEMU: TSC 2497.129 MHz, 2 ms window. */
    CHECK(timer_rate_from_sample(125000, 4994258, 2497129000u, &rate));
    CHECK_U64(rate, (uint64_t)((unsigned __int128)125000 * 2497129000u / 4994258));
    CHECK(!timer_rate_from_sample(1, 0, 100, &rate));
    CHECK(!timer_rate_from_sample(1, 100, 0, &rate));
    CHECK(timer_rate_from_sample(0, 100, 100, &rate));
    CHECK_U64(rate, 0);
    /* Result beyond 64 bits. */
    CHECK(!timer_rate_from_sample(UINT64_MAX, 1, 2, &rate));
}

TEST(test_rate_differential)
{
    /* Compare against exact 128-bit arithmetic over a spread of inputs. A
     * true return must be exact; false is allowed only when the exact
     * result (or an intermediate product) exceeds 64 bits. */
    uint64_t seed = 0x9e3779b97f4a7c15ull;
    int mismatches = 0;
    for (int i = 0; i < 20000; i++) {
        seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
        uint64_t counts = seed >> (seed & 31);
        uint64_t ref = (seed >> 20) % 50000000u + 1;
        uint64_t hz = (seed % ((1ull << 40) - 1000000u)) + 1000000u;
        unsigned __int128 exact = (unsigned __int128)counts * hz / ref;
        uint64_t rate;
        bool ok = timer_rate_from_sample(counts, ref, hz, &rate);
        unsigned __int128 part = (unsigned __int128)counts * (hz % ref);
        if (ok && rate != (uint64_t)exact)
            mismatches++;
        if (!ok && exact <= UINT64_MAX && part <= UINT64_MAX)
            mismatches++;
    }
    CHECK(mismatches == 0);
}

TEST(test_period_count)
{
    uint32_t c = 0;
    CHECK(timer_period_count(62500000, 100, &c));
    CHECK_U64(c, 625000);
    CHECK(timer_period_count(1000, 3, &c));
    CHECK_U64(c, 333);          /* 333.33 rounds down */
    CHECK(timer_period_count(2000, 3, &c));
    CHECK_U64(c, 667);          /* 666.67 rounds up */
    CHECK(timer_period_count(50, 100, &c));
    CHECK_U64(c, 1);            /* 0.5 rounds up to the minimum */
    CHECK(!timer_period_count(49, 100, &c));
    CHECK(!timer_period_count(0, 100, &c));
    CHECK(!timer_period_count(100, 0, &c));
    CHECK(timer_period_count(UINT32_MAX, 1, &c));
    CHECK_U64(c, UINT32_MAX);
    CHECK(!timer_period_count((uint64_t)UINT32_MAX + 1, 1, &c));
}

TEST(test_median)
{
    uint64_t a[] = { 30, 10, 20 };
    CHECK_U64(timer_median(a, 3), 20);
    CHECK(a[0] == 10 && a[1] == 20 && a[2] == 30);   /* sorted in place */
    uint64_t b[] = { 4, 1, 3, 2 };
    CHECK_U64(timer_median(b, 4), 2);                /* (2 + 3) / 2 rounded down */
    uint64_t c[] = { UINT64_MAX, UINT64_MAX - 2 };
    CHECK_U64(timer_median(c, 2), UINT64_MAX - 1);   /* no overflow */
    uint64_t d[] = { 7 };
    CHECK_U64(timer_median(d, 1), 7);
    CHECK_U64(timer_median(d, 0), 0);
}

TEST(test_tick_counter)
{
    timer_set_hz(100);
    CHECK_U64(timer_hz(), 100);
    uint64_t before = timer_ticks();
    timer_tick();
    timer_tick();
    CHECK_U64(timer_ticks(), before + 2);
}

TEST(test_ringbuf_order_and_full)
{
    static struct ringbuf r;
    ringbuf_init(&r);
    CHECK(ringbuf_empty(&r));
    CHECK(ringbuf_pop(&r) == -1);
    for (unsigned i = 0; i < RINGBUF_CAPACITY; i++)
        CHECK(ringbuf_push(&r, (uint8_t)i));
    CHECK(!ringbuf_push(&r, 0xAA));     /* full: dropped and counted */
    CHECK(!ringbuf_push(&r, 0xBB));
    CHECK_U64(ringbuf_dropped(&r), 2);
    for (unsigned i = 0; i < RINGBUF_CAPACITY; i++)
        CHECK(ringbuf_pop(&r) == (int)(uint8_t)i);
    CHECK(ringbuf_empty(&r));
    CHECK(ringbuf_pop(&r) == -1);
}

TEST(test_ringbuf_index_wrap)
{
    /* Indices run freely; start just below 2^32 so they wrap mid-test. */
    static struct ringbuf r;
    ringbuf_init(&r);
    r.head = r.tail = UINT32_MAX - 5;
    for (int round = 0; round < 3; round++) {
        for (int i = 0; i < 100; i++)
            CHECK(ringbuf_push(&r, (uint8_t)(i + round)));
        for (int i = 0; i < 100; i++)
            CHECK(ringbuf_pop(&r) == (uint8_t)(i + round));
    }
    CHECK(ringbuf_empty(&r));
    CHECK_U64(ringbuf_dropped(&r), 0);
    /* Fill completely across the wrap point. */
    for (unsigned i = 0; i < RINGBUF_CAPACITY; i++)
        CHECK(ringbuf_push(&r, 1));
    CHECK(!ringbuf_push(&r, 1));
}

int main(void)
{
    RUN(test_rate_from_sample);
    RUN(test_rate_differential);
    RUN(test_period_count);
    RUN(test_median);
    RUN(test_tick_counter);
    RUN(test_ringbuf_order_and_full);
    RUN(test_ringbuf_index_wrap);
    return test_summary("timer/ringbuf");
}
