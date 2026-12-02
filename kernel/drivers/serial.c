/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — 16550-compatible UART driver (polled, COM1).
 *
 * Hardware assumptions: a PC-compatible UART at I/O port 0x3F8 with a
 * 1.8432 MHz reference clock (divisor 1 = 115200 baud). Interrupts are not
 * used in V0.1; transmission busy-waits on the Transmitter Holding Register
 * with a bounded spin so a wedged UART cannot hang the kernel.
 *
 * Performance: every port access is a VM exit under virtualisation (and a
 * slow ISA-bus cycle on hardware). When LSR.THRE is set on a 16550A with
 * FIFOs enabled, the whole 16-byte transmit FIFO is empty, so up to 16 bytes
 * are written per status poll instead of one. Measured effect is recorded
 * in docs/benchmarks.md. UARTs without a working FIFO fall back to 1.
 */
#include <stdint.h>
#include <arch/cpu.h>
#include <arch/io.h>
#include <xenon/drivers/serial.h>
#include <xenon/irq.h>
#include <xenon/ringbuf.h>

#define COM1 0x3F8

/* Register offsets (DLAB = 0 unless noted). */
#define UART_DATA        0  /* RBR (read) / THR (write); DLL when DLAB=1 */
#define UART_IER         1  /* interrupt enable; DLM when DLAB=1 */
#define UART_FCR         2  /* FIFO control (write) */
#define UART_IIR         2  /* interrupt identification (read) */
#define UART_LCR         3  /* line control */
#define UART_MCR         4  /* modem control */
#define UART_LSR         5  /* line status */

#define LCR_8N1          0x03
#define LCR_DLAB         0x80
#define FCR_ENABLE_CLEAR 0x07  /* enable FIFOs, clear RX/TX, 1-byte RX trigger */
#define IER_RX_AVAILABLE 0x01
#define COM1_IRQ         4
#define RX_DRAIN_LIMIT   64     /* bound per interrupt; > the 16-byte FIFO */
#define MCR_DTR_RTS_OUT2 0x0B
#define MCR_LOOPBACK     0x1E  /* loopback + RTS + OUT1 + OUT2 */
#define LSR_DATA_READY   0x01
#define LSR_THR_EMPTY    0x20
#define IIR_FIFO_MASK    0xC0
#define IIR_FIFO_ENABLED 0xC0  /* both bits set: 16550A with working FIFO */
#define FIFO_DEPTH       16

#define TX_SPIN_LIMIT    100000

static bool uart_ok;
static uint8_t tx_burst;    /* bytes writable after observing THRE */
static uint8_t tx_credit;   /* bytes still writable without polling LSR */
static bool rx_irq;
static struct ringbuf rx;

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
    tx_burst = (inb(COM1 + UART_IIR) & IIR_FIFO_MASK) == IIR_FIFO_ENABLED ? FIFO_DEPTH : 1;
    tx_credit = 0;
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
    if (tx_credit == 0) {
        int i = 0;
        while (!(inb(COM1 + UART_LSR) & LSR_THR_EMPTY)) {
            if (++i == TX_SPIN_LIMIT)
                return;     /* transmitter stuck: drop the byte, never hang */
            arch_cpu_relax();
        }
        tx_credit = tx_burst;
    }
    outb(COM1 + UART_DATA, b);
    tx_credit--;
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

/* IRQ 4: move every received byte into the ring. */
static void serial_interrupt(void)
{
    for (int i = 0; i < RX_DRAIN_LIMIT && (inb(COM1 + UART_LSR) & LSR_DATA_READY); i++)
        ringbuf_push(&rx, inb(COM1 + UART_DATA));
}

bool serial_enable_rx_interrupt(void)
{
    if (!uart_ok || rx_irq)
        return false;
    ringbuf_init(&rx);
    if (!irq_install_isa(COM1_IRQ, serial_interrupt, "COM1"))
        return false;
    /* Enabling the interrupt raises the line if data is already waiting,
     * which produces the edge the I/O APIC needs. */
    outb(COM1 + UART_IER, IER_RX_AVAILABLE);
    rx_irq = true;
    return true;
}

bool serial_rx_pending(void)
{
    return rx_irq && !ringbuf_empty(&rx);
}

uint32_t serial_rx_dropped(void)
{
    return rx_irq ? ringbuf_dropped(&rx) : 0;
}

int serial_try_getc(void)
{
    if (!rx_irq)
        return -1;
    return ringbuf_pop(&rx);
}
