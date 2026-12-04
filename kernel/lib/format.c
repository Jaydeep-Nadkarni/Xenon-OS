/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — printf-style formatter (see xenon/format.h for the contract).
 *
 * The formatter streams characters through a callback so callers never need
 * a temporary buffer and output is never silently truncated.
 */
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <xenon/format.h>

/* Upper bound for field widths (a literal width stops growing past it). */
#define MAX_WIDTH 100000

enum length_mod { LEN_DEFAULT, LEN_HH, LEN_H, LEN_L, LEN_LL, LEN_Z };

struct spec {
    bool left;          /* '-' flag */
    bool zero;          /* '0' flag */
    int width;          /* minimum field width, 0 = none */
    int precision;      /* -1 = none */
    enum length_mod len;
};

struct out {
    format_emit_fn emit;
    void *ctx;
    size_t count;
};

static void put(struct out *o, char c)
{
    o->emit(c, o->ctx);
    o->count++;
}

static void pad(struct out *o, char c, int n)
{
    while (n-- > 0)
        put(o, c);
}

/* Emit `len` characters of `s` honouring width and justification. */
static void emit_str(struct out *o, const struct spec *sp, const char *s, size_t len)
{
    int padding = sp->width > (int)len ? sp->width - (int)len : 0;
    if (!sp->left)
        pad(o, ' ', padding);
    for (size_t i = 0; i < len; i++)
        put(o, s[i]);
    if (sp->left)
        pad(o, ' ', padding);
}

static void emit_uint(struct out *o, const struct spec *sp, uint64_t value,
                      unsigned base, bool upper, bool negative, const char *prefix)
{
    static const char lower_digits[] = "0123456789abcdef";
    static const char upper_digits[] = "0123456789ABCDEF";
    const char *digits = upper ? upper_digits : lower_digits;

    char tmp[24]; /* 2^64 in base 8 needs 22 digits; base 10/16 fewer. */
    int n = 0;
    do {
        tmp[n++] = digits[value % base];
        value /= base;
    } while (value != 0);

    int prefix_len = 0;
    while (prefix && prefix[prefix_len])
        prefix_len++;
    int sign_len = negative ? 1 : 0;
    int body = n + prefix_len + sign_len;
    int padding = sp->width > body ? sp->width - body : 0;

    if (!sp->left && !sp->zero)
        pad(o, ' ', padding);
    if (negative)
        put(o, '-');
    for (int i = 0; i < prefix_len; i++)
        put(o, prefix[i]);
    if (!sp->left && sp->zero)
        pad(o, '0', padding);
    while (n > 0)
        put(o, tmp[--n]);
    if (sp->left)
        pad(o, ' ', padding);
}

static uint64_t fetch_unsigned(enum length_mod len, va_list *ap)
{
    switch (len) {
    case LEN_HH: return (unsigned char)va_arg(*ap, unsigned int);
    case LEN_H:  return (unsigned short)va_arg(*ap, unsigned int);
    case LEN_L:  return va_arg(*ap, unsigned long);
    case LEN_LL: return va_arg(*ap, unsigned long long);
    case LEN_Z:  return va_arg(*ap, size_t);
    default:     return va_arg(*ap, unsigned int);
    }
}

static int64_t fetch_signed(enum length_mod len, va_list *ap)
{
    switch (len) {
    case LEN_HH: return (signed char)va_arg(*ap, int);
    case LEN_H:  return (short)va_arg(*ap, int);
    case LEN_L:  return va_arg(*ap, long);
    case LEN_LL: return va_arg(*ap, long long);
    /* Signed counterpart of size_t; ptrdiff_t has the same width on LP64. */
    case LEN_Z:  return (int64_t)va_arg(*ap, long);
    default:     return va_arg(*ap, int);
    }
}

size_t kvformat(format_emit_fn emit, void *ctx, const char *fmt, va_list ap_in)
{
    struct out o = { .emit = emit, .ctx = ctx, .count = 0 };
    va_list ap;
    va_copy(ap, ap_in);

    for (const char *p = fmt; *p; p++) {
        if (*p != '%') {
            put(&o, *p);
            continue;
        }
        const char *start = p++;
        struct spec sp = { .precision = -1, .len = LEN_DEFAULT };

        for (;; p++) {
            if (*p == '-')      sp.left = true;
            else if (*p == '0') sp.zero = true;
            else break;
        }
        if (*p == '*') {
            int w = va_arg(ap, int);
            if (w < 0) {
                sp.left = true;
                /* -INT_MIN overflows; it is clamped below anyway. */
                w = w == INT_MIN ? INT_MAX : -w;
            }
            /* Same bound as a literal width: a huge width would pad for minutes. */
            sp.width = w < MAX_WIDTH ? w : MAX_WIDTH;
            p++;
        } else {
            while (*p >= '0' && *p <= '9') {
                if (sp.width < MAX_WIDTH)
                    sp.width = sp.width * 10 + (*p - '0');
                p++;
            }
        }
        if (*p == '.') {
            p++;
            sp.precision = 0;
            if (*p == '*') {
                int prec = va_arg(ap, int);
                sp.precision = prec < 0 ? -1 : prec;
                p++;
            } else {
                while (*p >= '0' && *p <= '9') {
                    if (sp.precision < 100000)
                        sp.precision = sp.precision * 10 + (*p - '0');
                    p++;
                }
            }
        }
        if (*p == 'h') {
            sp.len = LEN_H;
            if (p[1] == 'h') { sp.len = LEN_HH; p++; }
            p++;
        } else if (*p == 'l') {
            sp.len = LEN_L;
            if (p[1] == 'l') { sp.len = LEN_LL; p++; }
            p++;
        } else if (*p == 'z') {
            sp.len = LEN_Z;
            p++;
        }
        if (sp.left)
            sp.zero = false;

        switch (*p) {
        case 'c': {
            char c = (char)va_arg(ap, int);
            emit_str(&o, &sp, &c, 1);
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s)
                s = "(null)";
            size_t len = 0;
            while (s[len] && (sp.precision < 0 || len < (size_t)sp.precision))
                len++;
            emit_str(&o, &sp, s, len);
            break;
        }
        case 'd':
        case 'i': {
            int64_t v = fetch_signed(sp.len, &ap);
            bool neg = v < 0;
            /* Negate in unsigned space so INT64_MIN is well defined. */
            uint64_t mag = neg ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
            emit_uint(&o, &sp, mag, 10, false, neg, NULL);
            break;
        }
        case 'u':
            emit_uint(&o, &sp, fetch_unsigned(sp.len, &ap), 10, false, false, NULL);
            break;
        case 'x':
        case 'X':
            emit_uint(&o, &sp, fetch_unsigned(sp.len, &ap), 16, *p == 'X', false, NULL);
            break;
        case 'p': {
            uintptr_t v = (uintptr_t)va_arg(ap, void *);
            struct spec psp = sp;
            if (psp.width == 0) {
                psp.width = 18; /* "0x" + 16 digits */
                psp.zero = !psp.left;
            }
            emit_uint(&o, &psp, v, 16, false, false, "0x");
            break;
        }
        case '%':
            put(&o, '%');
            break;
        default:
            /* Unknown or truncated conversion: emit it verbatim. */
            for (const char *q = start; q <= p && *q; q++)
                put(&o, *q);
            if (*p == '\0')
                p--; /* let the loop terminate on the NUL */
            break;
        }
    }

    va_end(ap);
    return o.count;
}

struct buf_ctx {
    char *buf;
    size_t size;
    size_t pos;
};

static void buf_emit(char c, void *ctx)
{
    struct buf_ctx *b = ctx;
    if (b->size != 0 && b->pos < b->size - 1)
        b->buf[b->pos] = c;
    b->pos++;
}

size_t kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct buf_ctx b = { .buf = buf, .size = size, .pos = 0 };
    size_t n = kvformat(buf_emit, &b, fmt, ap);
    if (size != 0)
        buf[n < size ? n : size - 1] = '\0';
    return n;
}

size_t ksnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    size_t n = kvsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
