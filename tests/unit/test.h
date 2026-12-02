/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — minimal host unit-test harness.
 *
 * Each test binary includes this header once, defines test functions with
 * TEST(name), registers them in main() via RUN(name), and returns
 * test_summary(). A failing CHECK records the failure and continues.
 */
#ifndef XENON_TEST_H
#define XENON_TEST_H

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static int test_failures;
static int test_checks;
static const char *test_current;

#define TEST(name) static void name(void)

#define RUN(name)                      \
    do {                               \
        test_current = #name;          \
        name();                        \
    } while (0)

#define CHECK(cond)                                                              \
    do {                                                                         \
        test_checks++;                                                           \
        if (!(cond)) {                                                           \
            test_failures++;                                                     \
            fprintf(stderr, "FAIL %s:%d [%s]: %s\n", __FILE__, __LINE__,         \
                    test_current, #cond);                                        \
        }                                                                        \
    } while (0)

#define CHECK_STR(actual, expected)                                              \
    do {                                                                         \
        const char *a_ = (actual), *e_ = (expected);                             \
        test_checks++;                                                           \
        if (strcmp(a_, e_) != 0) {                                               \
            test_failures++;                                                     \
            fprintf(stderr, "FAIL %s:%d [%s]: got \"%s\", expected \"%s\"\n",    \
                    __FILE__, __LINE__, test_current, a_, e_);                   \
        }                                                                        \
    } while (0)

#define CHECK_U64(actual, expected)                                              \
    do {                                                                         \
        uint64_t a_ = (uint64_t)(actual), e_ = (uint64_t)(expected);             \
        test_checks++;                                                           \
        if (a_ != e_) {                                                          \
            test_failures++;                                                     \
            fprintf(stderr, "FAIL %s:%d [%s]: got %" PRIu64 ", expected %" PRIu64 \
                    "\n", __FILE__, __LINE__, test_current, a_, e_);             \
        }                                                                        \
    } while (0)

static int test_summary(const char *suite)
{
    printf("%-14s %4d checks, %d failures\n", suite, test_checks, test_failures);
    return test_failures ? 1 : 0;
}

#endif /* XENON_TEST_H */
