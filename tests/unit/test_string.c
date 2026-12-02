/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/lib/string.c.
 *
 * The kernel's functions are compiled under xn_* names (see string_rename.h
 * and tests/unit/Makefile) so they do not replace the host C library's.
 */
#include <stdint.h>
#include "test.h"

void *xn_memcpy(void *restrict dst, const void *restrict src, size_t n);
void *xn_memmove(void *dst, const void *src, size_t n);
void *xn_memset(void *dst, int value, size_t n);
int xn_memcmp(const void *a, const void *b, size_t n);
size_t xn_strlen(const char *s);
size_t xn_strnlen(const char *s, size_t max);
int xn_strcmp(const char *a, const char *b);
int xn_strncmp(const char *a, const char *b, size_t n);

static int sign(int v)
{
    return (v > 0) - (v < 0);
}

TEST(test_memcpy_memset)
{
    uint8_t src[64], dst[64];
    for (int i = 0; i < 64; i++)
        src[i] = (uint8_t)(i * 7);
    memset(dst, 0xAA, sizeof(dst));
    CHECK(xn_memcpy(dst + 1, src, 50) == dst + 1);
    CHECK(memcmp(dst + 1, src, 50) == 0);
    CHECK(dst[0] == 0xAA && dst[51] == 0xAA);

    CHECK(xn_memset(dst, 0x5C, 10) == dst);
    for (int i = 0; i < 10; i++)
        CHECK(dst[i] == 0x5C);
    CHECK(dst[10] == src[9]);
    xn_memset(dst, 0x1FF, 1);          /* value is truncated to a byte */
    CHECK(dst[0] == 0xFF);
    xn_memcpy(dst, src, 0);            /* n = 0 is a no-op */
    CHECK(dst[0] == 0xFF);
}

TEST(test_memmove_overlap)
{
    char a[] = "0123456789";
    xn_memmove(a + 2, a, 5);           /* forward overlap */
    CHECK_STR(a, "0101234789");
    char b[] = "0123456789";
    xn_memmove(b, b + 3, 7);           /* backward overlap */
    CHECK_STR(b, "3456789789");
    char c[] = "same";
    xn_memmove(c, c, 4);
    CHECK_STR(c, "same");
}

TEST(test_memcmp)
{
    CHECK(xn_memcmp("abc", "abc", 3) == 0);
    CHECK(xn_memcmp("abc", "abd", 3) < 0);
    CHECK(xn_memcmp("abd", "abc", 3) > 0);
    CHECK(xn_memcmp("\x80", "\x01", 1) > 0);   /* compared as unsigned */
    CHECK(xn_memcmp("x", "y", 0) == 0);
}

TEST(test_strings)
{
    CHECK_U64(xn_strlen(""), 0);
    CHECK_U64(xn_strlen("XENON"), 5);
    CHECK_U64(xn_strnlen("XENON", 3), 3);
    CHECK_U64(xn_strnlen("XE", 10), 2);

    const char *pairs[][2] = {
        { "", "" }, { "a", "" }, { "", "a" }, { "help", "help" },
        { "help", "hel" }, { "abc", "abd" }, { "\xff", "a" },
    };
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        CHECK(sign(xn_strcmp(pairs[i][0], pairs[i][1])) ==
              sign(strcmp(pairs[i][0], pairs[i][1])));
        for (size_t n = 0; n < 6; n++)
            CHECK(sign(xn_strncmp(pairs[i][0], pairs[i][1], n)) ==
                  sign(strncmp(pairs[i][0], pairs[i][1], n)));
    }
}

int main(void)
{
    RUN(test_memcpy_memset);
    RUN(test_memmove_overlap);
    RUN(test_memcmp);
    RUN(test_strings);
    return test_summary("string");
}
