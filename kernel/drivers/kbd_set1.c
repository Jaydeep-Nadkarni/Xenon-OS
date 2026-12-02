/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — PS/2 scancode set 1 -> ASCII translation (US QWERTY layout).
 *
 * Pure logic, no hardware access. Set 1 is what the i8042 delivers when the
 * firmware leaves controller translation enabled, which PC firmware does.
 */
#include <xenon/drivers/keyboard.h>

#define SC_RELEASE   0x80
#define SC_EXTENDED  0xE0
#define SC_PAUSE     0xE1

#define SC_LCTRL     0x1D
#define SC_LSHIFT    0x2A
#define SC_RSHIFT    0x36
#define SC_CAPS      0x3A
#define SC_KP_STAR   0x37
#define SC_KP_MINUS  0x4A
#define SC_KP_PLUS   0x4E
#define SC_ENTER     0x1C
#define SC_SLASH     0x35

/* Index = make code. 0 = no character. */
static const char normal_map[0x3A] = {
    [0x01] = 0x1B,
    [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4', [0x06] = '5',
    [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9', [0x0B] = '0',
    [0x0C] = '-', [0x0D] = '=', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l',
    [0x27] = ';', [0x28] = '\'', [0x29] = '`', [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x39] = ' ',
};

static const char shift_map[0x3A] = {
    [0x01] = 0x1B,
    [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$', [0x06] = '%',
    [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(', [0x0B] = ')',
    [0x0C] = '_', [0x0D] = '+', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
    [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P',
    [0x1A] = '{', [0x1B] = '}', [0x1C] = '\n',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
    [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L',
    [0x27] = ':', [0x28] = '"', [0x29] = '~', [0x2B] = '|',
    [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V', [0x30] = 'B',
    [0x31] = 'N', [0x32] = 'M', [0x33] = '<', [0x34] = '>', [0x35] = '?',
    [0x39] = ' ',
};

void kbd_set1_reset(struct kbd_state *st)
{
    *st = (struct kbd_state){ 0 };
}

static bool is_letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

int kbd_set1_feed(struct kbd_state *st, uint8_t sc)
{
    if (st->skip) {
        st->skip--;
        return KBD_NONE;
    }
    if (sc == SC_PAUSE) {
        st->skip = 5;   /* Pause: E1 1D 45 E1 9D C5 */
        return KBD_NONE;
    }
    if (sc == SC_EXTENDED) {
        st->extended = true;
        return KBD_NONE;
    }

    bool released = sc & SC_RELEASE;
    uint8_t code = sc & (uint8_t)~SC_RELEASE;

    if (st->extended) {
        st->extended = false;
        switch (code) {
        case SC_LCTRL:  st->rctrl = !released; return KBD_NONE;   /* right Ctrl */
        case SC_ENTER:  return released ? KBD_NONE : '\n';        /* keypad Enter */
        case SC_SLASH:  return released ? KBD_NONE : '/';         /* keypad / */
        default:        return KBD_NONE;  /* arrows, fake shifts (E0 2A), etc. */
        }
    }

    switch (code) {
    case SC_LSHIFT: st->lshift = !released; return KBD_NONE;
    case SC_RSHIFT: st->rshift = !released; return KBD_NONE;
    case SC_LCTRL:  st->lctrl = !released;  return KBD_NONE;
    case SC_CAPS:
        if (!released)
            st->caps_lock = !st->caps_lock;
        return KBD_NONE;
    default:
        break;
    }
    if (released)
        return KBD_NONE;

    switch (code) {
    case SC_KP_STAR:  return '*';
    case SC_KP_MINUS: return '-';
    case SC_KP_PLUS:  return '+';
    default:          break;
    }
    if (code >= sizeof(normal_map))
        return KBD_NONE;

    bool shift = st->lshift || st->rshift;
    char c = shift ? shift_map[code] : normal_map[code];
    if (c == 0)
        return KBD_NONE;
    if (st->caps_lock && is_letter(c)) {
        /* Caps Lock inverts the case of letters only. */
        c = shift ? (char)(c - 'A' + 'a') : (char)(c - 'a' + 'A');
    }
    if ((st->lctrl || st->rctrl) && is_letter(c))
        return (c | 0x20) - 'a' + 1;
    return (unsigned char)c;
}
