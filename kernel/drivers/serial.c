/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — 16550-compatible UART driver (polled, COM1).
 *
 * Hardware assumptions: a PC-compatible UART at I/O port 0x3F8 with a
 * 1.8432 MHz reference clock (divisor 1 = 115200 baud). Interrupts are not
 * used in V0.1; transmission busy-waits on the Transmitter Holding Register
 * with a bounded spin so a wedged UART cannot hang the kernel.
 */
#include <stdint.h>
#include <arch/cpu.h>
#include <arch/io.h>
#include <xenon/drivers/serial.h>

#define COM1 0x3F8

/* Register offsets (DLAB = 0 unless noted). */
#define UART_DATA        0  /* RBR (read) / THR (write); DLL when DLAB=1 */
#define UART_IER         1  /* interrupt enable; DLM when DLAB=1 */
#define UART_FCR         2  /* FIFO control (write) */
#define UART_LCR         3  /* line control */
#define UART_MCR         4  /* modem control */
#define UART_LSR         5  /* line status */

#define LCR_8N1          0x03
#define LCR_DLAB         0x80
#define FCR_ENABLE_CLEAR 0xC7  /* enable FIFOs, clear RX/TX, 14-byte trigger */
#define MCR_DTR_RTS_OUT2 0x0B
#define MCR_LOOPBACK     0x1E  /* loopback + RTS + OUT1 + OUT2 */
#define LSR_DATA_READY   0x01
#define LSR_THR_EMPTY    0x20

#define TX_SPIN_LIMIT    100000

static bool uart_ok;

bool serial_init(void)
{
    outb(COM1 + UART_IER, 0x00);             /* no interrupts */
    outb(COM1 + UART_LCR, LCR_DLAB);
    outb(COM1 + UART_DATA, 0x01);            /* divisor low: 115200 baud */
    outb(COM1 + UART_IER, 0x00);             /* divisor high */
    outb(COM1 + UART_LCR, LCR_8N1);
    outb(COM1 + UART_FCR, FCR_ENABLE_CLEAR);

    /* Loopback self-test: a missing UART reads back 0xFF or garbage. */
    outb(COM1 + UART_MCR, MCR_LOOPBACK);
    outb(COM1 + UART_DATA, 0xAE);
    bool ok = false;
    for (int i = 0; i < 1000; i++) {
        if (inb(COM1 + UART_LSR) & LSR_DATA_READY) {
            ok = inb(COM1 + UART_DATA) == 0xAE;
            break;
        }
    }
    if (!ok) {
        uart_ok = false;
        return false;
    }

    outb(COM1 + UART_MCR, MCR_DTR_RTS_OUT2); /* normal operation */
    /* Drain anything that arrived before init (e.g. firmware noise). */
    for (int i = 0; i < 64 && (inb(COM1 + UART_LSR) & LSR_DATA_READY); i++)
        (void)inb(COM1 + UART_DATA);
    uart_ok = true;
    return true;
}

bool serial_present(void)
{
    return uart_ok;
}

static void tx_byte(uint8_t b)
{
    for (int i = 0; i < TX_SPIN_LIMIT; i++) {
        if (inb(COM1 + UART_LSR) & LSR_THR_EMPTY) {
            outb(COM1 + UART_DATA, b);
            return;
        }
        arch_cpu_relax();
    }
    /* Transmitter stuck: drop the byte rather than hang the kernel. */
}

void serial_putc(char c)
{
    if (!uart_ok)
        return;
    if (c == '\n')
        tx_byte('\r');
    tx_byte((uint8_t)c);
}

void serial_write(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        serial_putc(s[i]);
}

int serial_try_getc(void)
{
    if (!uart_ok)
        return -1;
    if (inb(COM1 + UART_LSR) & LSR_DATA_READY)
        return inb(COM1 + UART_DATA);
    return -1;
}
