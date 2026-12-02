/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — single-line input editor and tokenizer for the kernel shell.
 *
 * Pure logic (host-testable). The caller renders the returned actions.
 */
#ifndef XENON_LINE_EDITOR_H
#define XENON_LINE_EDITOR_H

#include <stdbool.h>
#include <stddef.h>

#define LINE_EDITOR_CAPACITY 128   /* including the NUL terminator */

enum le_action {
    LE_NONE,        /* nothing to render */
    LE_INSERT,      /* echo the character */
    LE_ERASE,       /* erase one character before the cursor */
    LE_KILL_LINE,   /* erase `count` characters (Ctrl+U) */
    LE_SUBMIT,      /* line complete: buffer holds a NUL-terminated line */
    LE_CANCEL,      /* line discarded (Ctrl+C) */
    LE_REDRAW,      /* clear screen and redraw prompt + line (Ctrl+L) */
    LE_FULL,        /* character rejected: buffer full */
};

struct line_editor {
    char buf[LINE_EDITOR_CAPACITY];
    size_t len;
    bool last_was_cr;   /* swallow the '\n' of a "\r\n" pair */
    int esc_state;      /* 0 none, 1 after ESC, 2 inside CSI/SS3 sequence */
};

void le_reset(struct line_editor *le);

/*
 * Feed one input character. For LE_KILL_LINE, *count receives the number of
 * characters erased. After LE_SUBMIT/LE_CANCEL call le_reset() before
 * feeding more input.
 */
enum le_action le_feed(struct line_editor *le, int ch, size_t *count);

/*
 * Split `line` in place on spaces/tabs. Returns the argument count (at most
 * `max_args`); extra arguments are reported via *truncated.
 */
int le_tokenize(char *line, char **argv, int max_args, bool *truncated);

#endif /* XENON_LINE_EDITOR_H */
