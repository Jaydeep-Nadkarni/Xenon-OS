/* SPDX-License-Identifier: MIT */
/*
 * Unit tests: kernel/drivers/kbd_set1.c and kernel/core/line_editor.c.
 */
#include <stdbool.h>
#include "test.h"
#include <xenon/drivers/keyboard.h>
#include <xenon/line_editor.h>

/* Feed a scancode sequence; collect produced characters into out. */
static void feed(struct kbd_state *st, const uint8_t *codes, size_t n, char *out)
{
    size_t len = 0;
    for (size_t i = 0; i < n; i++) {
        int c = kbd_set1_feed(st, codes[i]);
        if (c != KBD_NONE)
            out[len++] = (char)c;
    }
    out[len] = '\0';
}

#define FEED(st, out, ...)                                                    \
    do {                                                                      \
        const uint8_t codes_[] = { __VA_ARGS__ };                             \
        feed(st, codes_, sizeof(codes_), out);                                \
    } while (0)

TEST(test_kbd_plain_and_shift)
{
    struct kbd_state st;
    char out[64];
    kbd_set1_reset(&st);
    /* h e l p (make + break), Enter */
    FEED(&st, out, 0x23, 0xA3, 0x12, 0x92, 0x26, 0xA6, 0x19, 0x99, 0x1C, 0x9C);
    CHECK_STR(out, "help\n");

    /* LShift down, 'x', '1', LShift up, 'x' */
    FEED(&st, out, 0x2A, 0x2D, 0xAD, 0x02, 0x82, 0xAA, 0x2D, 0xAD);
    CHECK_STR(out, "X!x");

    /* RShift held for '/' -> '?' */
    FEED(&st, out, 0x36, 0x35, 0xB5, 0xB6, 0x35);
    CHECK_STR(out, "?/");
}

TEST(test_kbd_caps_lock)
{
    struct kbd_state st;
    char out[64];
    kbd_set1_reset(&st);
    /* Caps on: letters upper, digits unaffected; Shift inverts letters back. */
    FEED(&st, out, 0x3A, 0xBA, 0x1E, 0x02, 0x2A, 0x1E, 0xAA);
    CHECK_STR(out, "A1a");
    FEED(&st, out, 0x3A, 0xBA, 0x1E);      /* caps off again */
    CHECK_STR(out, "a");
}

TEST(test_kbd_extended_and_ctrl)
{
    struct kbd_state st;
    char out[64];
    kbd_set1_reset(&st);
    /* Fake shift (E0 2A) must not act as Shift; arrows produce nothing. */
    FEED(&st, out, 0xE0, 0x2A, 0x1E, 0xE0, 0x48, 0xE0, 0xC8);
    CHECK_STR(out, "a");
    /* Keypad Enter and keypad slash. */
    FEED(&st, out, 0xE0, 0x1C, 0xE0, 0x35);
    CHECK_STR(out, "\n/");
    /* LCtrl+C -> 0x03; RCtrl (E0 1D)+L -> 0x0C */
    FEED(&st, out, 0x1D, 0x2E, 0x9D, 0xE0, 0x1D, 0x26, 0xE0, 0x9D, 0x26);
    CHECK(out[0] == 0x03 && out[1] == 0x0C && out[2] == 'l' && out[3] == '\0');
    /* Pause sequence is swallowed entirely. */
    FEED(&st, out, 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5, 0x1E);
    CHECK_STR(out, "a");
}

static enum le_action feed_str(struct line_editor *le, const char *s)
{
    enum le_action last = LE_NONE;
    for (; *s; s++)
        last = le_feed(le, (unsigned char)*s, NULL);
    return last;
}

TEST(test_line_editor_basic)
{
    struct line_editor le = { 0 };
    le_reset(&le);
    CHECK(feed_str(&le, "hrlp") == LE_INSERT);
    CHECK(le_feed(&le, '\b', NULL) == LE_ERASE);
    CHECK(le_feed(&le, 0x7F, NULL) == LE_ERASE);
    CHECK(le_feed(&le, 0x7F, NULL) == LE_ERASE);
    feed_str(&le, "elp");
    CHECK(le_feed(&le, '\r', NULL) == LE_SUBMIT);
    CHECK_STR(le.buf, "help");
    le_reset(&le);
    /* The '\n' of a "\r\n" pair must not submit an empty line. */
    CHECK(le_feed(&le, '\n', NULL) == LE_NONE);
    CHECK(le_feed(&le, '\n', NULL) == LE_SUBMIT);   /* a bare '\n' does */
    CHECK_STR(le.buf, "");
    le_reset(&le);
    CHECK(le_feed(&le, '\b', NULL) == LE_NONE);    /* nothing to erase */
}

TEST(test_line_editor_control)
{
    struct line_editor le = { 0 };
    size_t count = 0;
    le_reset(&le);
    feed_str(&le, "abc");
    CHECK(le_feed(&le, 0x15, &count) == LE_KILL_LINE && count == 3 && le.len == 0);
    feed_str(&le, "x");
    CHECK(le_feed(&le, 0x03, NULL) == LE_CANCEL && le.len == 0);
    le_reset(&le);
    CHECK(le_feed(&le, 0x0C, NULL) == LE_REDRAW);
    /* Escape sequences (arrow keys) are discarded. */
    feed_str(&le, "a\x1b[A\x1b[1;5Cb\x1bOPc");
    le_feed(&le, '\r', NULL);
    CHECK_STR(le.buf, "abc");
    le_reset(&le);
    /* Non-printable and out-of-range input is ignored. */
    CHECK(le_feed(&le, 0x01, NULL) == LE_NONE);
    CHECK(le_feed(&le, 0x1FF, NULL) == LE_NONE);
    CHECK(le_feed(&le, -1, NULL) == LE_NONE);
    CHECK(le.len == 0);
}

TEST(test_line_editor_capacity)
{
    struct line_editor le = { 0 };
    le_reset(&le);
    int inserted = 0;
    enum le_action a = LE_INSERT;
    while (a == LE_INSERT) {
        a = le_feed(&le, 'x', NULL);
        if (a == LE_INSERT)
            inserted++;
    }
    CHECK(a == LE_FULL);
    CHECK(inserted == LINE_EDITOR_CAPACITY - 1);
    CHECK(le_feed(&le, '\r', NULL) == LE_SUBMIT);
    CHECK(le.buf[LINE_EDITOR_CAPACITY - 1] == '\0');
}

TEST(test_tokenize)
{
    char line[] = "  panic   kernel   test\tnow ";
    char *argv[8];
    bool trunc;
    int argc = le_tokenize(line, argv, 8, &trunc);
    CHECK(argc == 4 && !trunc);
    CHECK_STR(argv[0], "panic");
    CHECK_STR(argv[1], "kernel");
    CHECK_STR(argv[2], "test");
    CHECK_STR(argv[3], "now");

    char empty[] = "   ";
    CHECK(le_tokenize(empty, argv, 8, &trunc) == 0);

    char many[] = "a b c d e";
    argc = le_tokenize(many, argv, 3, &trunc);
    CHECK(argc == 3 && trunc);
}

int main(void)
{
    RUN(test_kbd_plain_and_shift);
    RUN(test_kbd_caps_lock);
    RUN(test_kbd_extended_and_ctrl);
    RUN(test_line_editor_basic);
    RUN(test_line_editor_control);
    RUN(test_line_editor_capacity);
    RUN(test_tokenize);
    return test_summary("input");
}
