/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/lib/format.c (differential against the host snprintf
 * for the supported subset) and kernel/lib/units.c.
 */
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include "test.h"
#include <xenon/format.h>
#include <xenon/units.h>

/* These tests deliberately use odd and malformed format strings. */
#pragma GCC diagnostic ignored "-Wformat"
#pragma GCC diagnostic ignored "-Wformat-extra-args"
#pragma GCC diagnostic ignored "-Wformat-overflow"

/* Format with both implementations and compare output and return value. */
#define SAME(...)                                                              \
    do {                                                                       \
        char k_[256], h_[256];                                                 \
        size_t kn_ = ksnprintf(k_, sizeof(k_), __VA_ARGS__);                   \
        int hn_ = snprintf(h_, sizeof(h_), __VA_ARGS__);                       \
        CHECK_STR(k_, h_);                                                     \
        CHECK_U64(kn_, (uint64_t)hn_);                                         \
    } while (0)

TEST(test_basic_conversions)
{
    SAME("plain text");
    SAME("%%");
    SAME("%c%c%c", 'X', 'e', 'n');
    SAME("%s", "XENON");
    SAME("[%s] [%s]", "", "a b c");
    SAME("%d %d %d", 0, 42, -42);
    SAME("%i", -7);
    SAME("%u", 4000000000u);
    SAME("%x %X", 0xdeadbeefu, 0xdeadbeefu);
}

TEST(test_widths_and_flags)
{
    SAME("[%5d]", 42);
    SAME("[%-5d]", 42);
    SAME("[%05d]", 42);
    SAME("[%05d]", -42);
    SAME("[%-05d]", 42);          /* '-' overrides '0' */
    SAME("[%08x]", 0xbeefu);
    SAME("[%10s]", "right");
    SAME("[%-10s]", "left");
    SAME("[%*d]", 6, 7);
    SAME("[%*d]", -6, 7);
    SAME("[%.3s]", "abcdef");
    SAME("[%-8.2s]", "abcdef");
    SAME("[%.*s]", 2, "abcdef");
    SAME("[%2s]", "longer than width");
}

TEST(test_length_modifiers)
{
    SAME("%ld %lu", LONG_MIN, ULONG_MAX);
    SAME("%lld %llu", LLONG_MIN, ULLONG_MAX);
    SAME("%llx", 0xffffffffffffffffull);
    SAME("%zu", (size_t)123456789);
    SAME("%hhu %hhd", 300, 200);  /* truncated to char */
    SAME("%hu %hd", 70000, 40000);
    SAME("%d", INT_MIN);
}

TEST(test_pointer)
{
    char buf[64];
    ksnprintf(buf, sizeof(buf), "%p", (void *)0xffffffff80000000ull);
    CHECK_STR(buf, "0xffffffff80000000");
    ksnprintf(buf, sizeof(buf), "%p", (void *)0x1000);
    CHECK_STR(buf, "0x0000000000001000");
    ksnprintf(buf, sizeof(buf), "%p", (void *)0);
    CHECK_STR(buf, "0x0000000000000000");
}

TEST(test_truncation)
{
    char buf[8];
    size_t n = ksnprintf(buf, sizeof(buf), "%s", "0123456789");
    CHECK_U64(n, 10);
    CHECK_STR(buf, "0123456");
    n = ksnprintf(buf, 1, "abc");
    CHECK_U64(n, 3);
    CHECK_STR(buf, "");
    buf[0] = 'Z';
    n = ksnprintf(buf, 0, "abc");     /* size 0: nothing written */
    CHECK_U64(n, 3);
    CHECK(buf[0] == 'Z');
}

TEST(test_robustness)
{
    char buf[64];
    ksnprintf(buf, sizeof(buf), "%s", (const char *)0);
    CHECK_STR(buf, "(null)");
    /* Unknown conversions are emitted verbatim rather than consuming args. */
    ksnprintf(buf, sizeof(buf), "a%qb");
    CHECK_STR(buf, "a%qb");
    ksnprintf(buf, sizeof(buf), "trailing %");
    CHECK_STR(buf, "trailing %");
}

TEST(test_star_width_bounds)
{
    /*
     * A '*' width of INT_MIN used to be negated (signed overflow, caught by
     * UBSan here), and '*' widths were unbounded. Both now clamp to the
     * literal-width bound of 100000: left-justified for negative values.
     */
    char buf[8];
    size_t n = ksnprintf(buf, sizeof(buf), "%*d", INT_MIN, 5);
    CHECK_U64(n, 100000);
    CHECK_STR(buf, "5      ");
    n = ksnprintf(buf, sizeof(buf), "%*d", INT_MAX, 5);
    CHECK_U64(n, 100000);
    CHECK_STR(buf, "       ");
    /* Widths below the bound are honoured exactly. */
    n = ksnprintf(buf, sizeof(buf), "%*s", -99999, "x");
    CHECK_U64(n, 99999);
    CHECK_STR(buf, "x      ");
    n = ksnprintf(buf, sizeof(buf), "%*s", 99999, "x");
    CHECK_U64(n, 99999);
    CHECK_STR(buf, "       ");
}

static void count_emit(char c, void *ctx)
{
    (void)c;
    (*(size_t *)ctx)++;
}

static size_t stream_count(const char *fmt, ...)
{
    size_t emitted = 0;
    va_list ap;
    va_start(ap, fmt);
    size_t n = kvformat(count_emit, &emitted, fmt, ap);
    va_end(ap);
    CHECK_U64(n, emitted);
    return n;
}

TEST(test_streaming_has_no_length_limit)
{
    char big[1000];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    CHECK_U64(stream_count("%s|%s", big, big), 2 * 999 + 1);
}

TEST(test_format_bytes)
{
    char buf[32];
    format_bytes(buf, sizeof(buf), 0);
    CHECK_STR(buf, "0 B");
    format_bytes(buf, sizeof(buf), 1023);
    CHECK_STR(buf, "1023 B");
    format_bytes(buf, sizeof(buf), 1024);
    CHECK_STR(buf, "1.0 KiB");
    format_bytes(buf, sizeof(buf), 1536);
    CHECK_STR(buf, "1.5 KiB");
    format_bytes(buf, sizeof(buf), 512ull * 1024 * 1024);
    CHECK_STR(buf, "512.0 MiB");
    format_bytes(buf, sizeof(buf), 1024ull * 1024 - 1);   /* rounds up to 1024.0 KiB */
    CHECK_STR(buf, "1024.0 KiB");
    format_bytes(buf, sizeof(buf), UINT64_MAX);
    CHECK_STR(buf, "16.0 EiB");
}

TEST(test_unix_to_utc)
{
    struct utc_time t;
    unix_to_utc(0, &t);
    CHECK(t.year == 1970 && t.month == 1 && t.day == 1 && t.hour == 0);
    unix_to_utc(951782400, &t);                   /* 2000-02-29 00:00:00 */
    CHECK(t.year == 2000 && t.month == 2 && t.day == 29);
    unix_to_utc(1796169600 + 3661, &t);           /* 2026-12-02 01:01:01 */
    CHECK(t.year == 2026 && t.month == 12 && t.day == 2);
    CHECK(t.hour == 1 && t.minute == 1 && t.second == 1);
    unix_to_utc(-1, &t);                          /* 1969-12-31 23:59:59 */
    CHECK(t.year == 1969 && t.month == 12 && t.day == 31);
    CHECK(t.hour == 23 && t.minute == 59 && t.second == 59);
    unix_to_utc(4102444800, &t);                  /* 2100-01-01 (not a leap year) */
    CHECK(t.year == 2100 && t.month == 1 && t.day == 1);
}

int main(void)
{
    RUN(test_basic_conversions);
    RUN(test_widths_and_flags);
    RUN(test_length_modifiers);
    RUN(test_pointer);
    RUN(test_truncation);
    RUN(test_robustness);
    RUN(test_star_width_bounds);
    RUN(test_streaming_has_no_length_limit);
    RUN(test_format_bytes);
    RUN(test_unix_to_utc);
    return test_summary("format/units");
}
