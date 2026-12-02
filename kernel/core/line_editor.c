/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — shell line editor (pure logic).
 */
#include <xenon/line_editor.h>
#include <xenon/string.h>

#define CH_CTRL_C  0x03
#define CH_BS      0x08
#define CH_CTRL_L  0x0C
#define CH_CTRL_U  0x15
#define CH_ESC     0x1B
#define CH_DEL     0x7F

void le_reset(struct line_editor *le)
{
    bool last_cr = le->last_was_cr;
    memset(le, 0, sizeof(*le));
    le->last_was_cr = last_cr;   /* survives a submit so "\r\n" is one Enter */
}

enum le_action le_feed(struct line_editor *le, int ch, size_t *count)
{
    if (ch < 0 || ch > 0xFF)
        return LE_NONE;

    bool after_cr = le->last_was_cr;
    le->last_was_cr = false;

    /* Discard terminal escape sequences (arrow keys etc.): ESC [ ... final
     * or ESC O final. A lone ESC followed by anything else is dropped too. */
    if (le->esc_state == 1) {
        le->esc_state = (ch == '[' || ch == 'O') ? 2 : 0;
        return LE_NONE;
    }
    if (le->esc_state == 2) {
        if (ch >= 0x40 && ch <= 0x7E)
            le->esc_state = 0;
        return LE_NONE;
    }

    switch (ch) {
    case CH_ESC:
        le->esc_state = 1;
        return LE_NONE;
    case '\r':
        le->last_was_cr = true;
        le->buf[le->len] = '\0';
        return LE_SUBMIT;
    case '\n':
        if (after_cr)
            return LE_NONE;
        le->buf[le->len] = '\0';
        return LE_SUBMIT;
    case CH_BS:
    case CH_DEL:
        if (le->len == 0)
            return LE_NONE;
        le->len--;
        return LE_ERASE;
    case CH_CTRL_U:
        if (count)
            *count = le->len;
        le->len = 0;
        return LE_KILL_LINE;
    case CH_CTRL_C:
        le->len = 0;
        le->buf[0] = '\0';
        return LE_CANCEL;
    case CH_CTRL_L:
        return LE_REDRAW;
    case '\t':
        ch = ' ';
        break;
    default:
        break;
    }

    if (ch < 0x20 || ch > 0x7E)
        return LE_NONE;           /* other control/non-ASCII bytes ignored */
    if (le->len + 1 >= LINE_EDITOR_CAPACITY)
        return LE_FULL;
    le->buf[le->len++] = (char)ch;
    return LE_INSERT;
}

static bool is_space(char c)
{
    return c == ' ' || c == '\t';
}

int le_tokenize(char *line, char **argv, int max_args, bool *truncated)
{
    int argc = 0;
    if (truncated)
        *truncated = false;
    char *p = line;
    for (;;) {
        while (is_space(*p))
            p++;
        if (*p == '\0')
            break;
        if (argc == max_args) {
            if (truncated)
                *truncated = true;
            break;
        }
        argv[argc++] = p;
        while (*p && !is_space(*p))
            p++;
        if (*p == '\0')
            break;
        *p++ = '\0';
    }
    return argc;
}
