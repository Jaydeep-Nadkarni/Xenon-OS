/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — i8042 PS/2 keyboard, interrupt-driven (ISA IRQ 1).
 *
 * Controller setup (verified in QEMU with SeaBIOS and OVMF):
 *  - A status of 0xFF means no controller decodes port 0x64.
 *  - The second (mouse) port is disabled and its interrupt cleared. With
 *    only IRQ 1 serviced, an unread mouse byte would sit in the shared
 *    output buffer and block every later keystroke. Mouse support is V0.5.
 *  - The configuration byte is rewritten to enable the keyboard port, its
 *    IRQ 1 output and scancode translation (so port 0x60 yields set 1),
 *    keeping the other bits as the firmware set them.
 *  - The controller and keyboard are not reset or self-tested; that, and
 *    the ACPI FADT "8042 present" check, come with full PS/2 support in
 *    V0.5.
 *
 * The IRQ handler only moves raw scancode bytes into a ring; translation
 * to characters happens in normal context (ps2kbd_poll).
 */
#include <arch/io.h>
#include <xenon/drivers/keyboard.h>
#include <xenon/irq.h>
#include <xenon/ringbuf.h>

#define I8042_DATA          0x60
#define I8042_STATUS        0x64
#define I8042_COMMAND       0x64
#define STATUS_OUTPUT_FULL  0x01
#define STATUS_INPUT_FULL   0x02
#define STATUS_AUX_DATA     0x20  /* byte came from the mouse port */

#define CMD_READ_CONFIG     0x20
#define CMD_WRITE_CONFIG    0x60
#define CMD_DISABLE_AUX     0xA7

#define CONFIG_KBD_IRQ      0x01
#define CONFIG_AUX_IRQ      0x02
#define CONFIG_KBD_DISABLED 0x10
#define CONFIG_TRANSLATE    0x40

#define KBD_IRQ             1
#define WAIT_LIMIT          100000
#define DRAIN_LIMIT         32

static struct kbd_state state;
static struct ringbuf scancodes;
static bool present;

static bool wait_input_empty(void)
{
    for (int i = 0; i < WAIT_LIMIT; i++)
        if (!(inb(I8042_STATUS) & STATUS_INPUT_FULL))
            return true;
    return false;
}

static bool wait_output_full(void)
{
    for (int i = 0; i < WAIT_LIMIT; i++)
        if (inb(I8042_STATUS) & STATUS_OUTPUT_FULL)
            return true;
    return false;
}

static void drain_output(void)
{
    for (int i = 0; i < DRAIN_LIMIT && (inb(I8042_STATUS) & STATUS_OUTPUT_FULL); i++)
        (void)inb(I8042_DATA);
}

static bool command(uint8_t cmd)
{
    if (!wait_input_empty())
        return false;
    outb(I8042_COMMAND, cmd);
    return true;
}

static bool configure(void)
{
    if (!command(CMD_DISABLE_AUX))
        return false;
    drain_output();
    if (!command(CMD_READ_CONFIG) || !wait_output_full())
        return false;
    uint8_t config = inb(I8042_DATA);
    config |= CONFIG_KBD_IRQ | CONFIG_TRANSLATE;
    config &= (uint8_t)~(CONFIG_AUX_IRQ | CONFIG_KBD_DISABLED);
    if (!command(CMD_WRITE_CONFIG) || !wait_input_empty())
        return false;
    outb(I8042_DATA, config);
    return wait_input_empty();
}

/* IRQ 1: move every pending keyboard byte into the ring. */
static void keyboard_interrupt(void)
{
    for (int i = 0; i < DRAIN_LIMIT; i++) {
        uint8_t status = inb(I8042_STATUS);
        if (!(status & STATUS_OUTPUT_FULL))
            break;
        uint8_t byte = inb(I8042_DATA);
        if (!(status & STATUS_AUX_DATA))
            ringbuf_push(&scancodes, byte);
    }
}

enum ps2kbd_status ps2kbd_init(void)
{
    kbd_set1_reset(&state);
    ringbuf_init(&scancodes);
    present = false;
    if (inb(I8042_STATUS) == 0xFF)
        return PS2KBD_ABSENT;
    if (!configure())
        return PS2KBD_TIMEOUT;
    if (!irq_install_isa(KBD_IRQ, keyboard_interrupt, "keyboard"))
        return PS2KBD_NO_IRQ;
    /*
     * IRQ 1 is edge-triggered: a byte that arrived before the pin was
     * unmasked already raised the line and will never produce an edge.
     * Discard it now (interrupts are still disabled) so the next byte
     * signals normally.
     */
    drain_output();
    present = true;
    return PS2KBD_OK;
}

const char *ps2kbd_status_str(enum ps2kbd_status st)
{
    switch (st) {
    case PS2KBD_OK:      return "ok";
    case PS2KBD_ABSENT:  return "no controller";
    case PS2KBD_TIMEOUT: return "controller did not respond";
    case PS2KBD_NO_IRQ:  return "IRQ 1 cannot be routed";
    }
    return "unknown";
}

bool ps2kbd_present(void)
{
    return present;
}

bool ps2kbd_pending(void)
{
    return present && !ringbuf_empty(&scancodes);
}

uint32_t ps2kbd_dropped(void)
{
    return ringbuf_dropped(&scancodes);
}

int ps2kbd_poll(void)
{
    if (!present)
        return KBD_NONE;
    int byte;
    while ((byte = ringbuf_pop(&scancodes)) >= 0) {
        int c = kbd_set1_feed(&state, (uint8_t)byte);
        if (c != KBD_NONE)
            return c;
    }
    return KBD_NONE;
}
