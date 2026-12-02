/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — i8042 PS/2 keyboard, polled.
 *
 * Hardware assumptions (documented, verified in QEMU):
 *  - The firmware has initialised the i8042 and keyboard and left scancode
 *    translation enabled, so port 0x60 yields scancode set 1.
 *  - No controller reconfiguration is done in V0.1. Proper initialisation
 *    (self-test, port enable, ACPI "8042 present" check) belongs with
 *    IRQ-driven input in V0.2/V0.5.
 *  - Reading status 0xFF means no controller is decoded at 0x64.
 */
#include <arch/io.h>
#include <xenon/drivers/keyboard.h>

#define I8042_DATA          0x60
#define I8042_STATUS        0x64
#define STATUS_OUTPUT_FULL  0x01
#define STATUS_AUX_DATA     0x20  /* byte came from the mouse port */

static struct kbd_state state;
static bool present;

bool ps2kbd_init(void)
{
    kbd_set1_reset(&state);
    uint8_t status = inb(I8042_STATUS);
    if (status == 0xFF) {
        present = false;
        return false;
    }
    /* Flush bytes buffered before we took over (bounded). */
    for (int i = 0; i < 32 && (inb(I8042_STATUS) & STATUS_OUTPUT_FULL); i++)
        (void)inb(I8042_DATA);
    present = true;
    return true;
}

bool ps2kbd_present(void)
{
    return present;
}

int ps2kbd_poll(void)
{
    if (!present)
        return KBD_NONE;
    uint8_t status = inb(I8042_STATUS);
    if (!(status & STATUS_OUTPUT_FULL))
        return KBD_NONE;
    uint8_t byte = inb(I8042_DATA);
    if (status & STATUS_AUX_DATA)
        return KBD_NONE;    /* mouse data: not handled yet */
    return kbd_set1_feed(&state, byte);
}
