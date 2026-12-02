/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — I/O APIC (82093AA-compatible).
 *
 * Registers are reached indirectly: write the register index to IOREGSEL
 * (offset 0x00), then read or write IOWIN (offset 0x10). Redirection entry
 * n occupies registers 0x10 + 2n (low dword) and 0x11 + 2n (high dword).
 * Updates write the high dword first so the entry is never unmasked with a
 * stale destination.
 *
 * No locking: one CPU, and routing happens only during initialisation with
 * interrupts disabled.
 */
#include <stdint.h>
#include <arch/apic.h>
#include <xenon/panic.h>
#include <xenon/physmap.h>

#define IOREGSEL         0x00
#define IOWIN            0x10
#define REG_ID           0x00
#define REG_VERSION      0x01
#define REG_REDIR_BASE   0x10

#define REDIR_MASKED     (1u << 16)
#define REDIR_LEVEL      (1u << 15)
#define REDIR_ACTIVE_LOW (1u << 13)

struct ioapic {
    struct ioapic_desc desc;
    volatile uint32_t *mmio;
};

static struct ioapic ioapics[MADT_MAX_IOAPICS];
static size_t count;

static uint32_t io_read(const struct ioapic *a, uint32_t reg)
{
    a->mmio[IOREGSEL / 4] = reg;
    return a->mmio[IOWIN / 4];
}

static void io_write(const struct ioapic *a, uint32_t reg, uint32_t value)
{
    a->mmio[IOREGSEL / 4] = reg;
    a->mmio[IOWIN / 4] = value;
}

void ioapic_init(const struct madt_info *madt)
{
    if (madt->ioapic_count == 0)
        panic("MADT lists no I/O APIC; external interrupts cannot be routed");
    for (size_t i = 0; i < madt->ioapic_count; i++) {
        const struct madt_ioapic *m = &madt->ioapics[i];
        struct ioapic *a = &ioapics[count];
        a->mmio = physmap_map(m->address, 0x20, PHYSMAP_MMIO);
        if (!a->mmio)
            panic("cannot map I/O APIC %u registers at 0x%x", m->id, m->address);
        uint32_t version = io_read(a, REG_VERSION);
        a->desc = (struct ioapic_desc){
            .id = m->id,
            .version = (uint8_t)version,
            .gsi_base = m->gsi_base,
            .pins = ((version >> 16) & 0xFF) + 1,
            .address = m->address,
        };
        if (version == 0xFFFFFFFFu)
            panic("I/O APIC %u at 0x%x does not respond", m->id, m->address);
        for (uint32_t pin = 0; pin < a->desc.pins; pin++)
            io_write(a, REG_REDIR_BASE + 2 * pin, REDIR_MASKED);
        count++;
    }
}

size_t ioapic_count(void)
{
    return count;
}

const struct ioapic_desc *ioapic_get(size_t index)
{
    return index < count ? &ioapics[index].desc : 0;
}

bool ioapic_route(uint32_t gsi, uint8_t vector, bool active_low, bool level, uint8_t dest)
{
    for (size_t i = 0; i < count; i++) {
        struct ioapic *a = &ioapics[i];
        if (gsi < a->desc.gsi_base || gsi - a->desc.gsi_base >= a->desc.pins)
            continue;
        uint32_t pin = gsi - a->desc.gsi_base;
        uint32_t low = vector;      /* fixed delivery, physical destination */
        if (active_low)
            low |= REDIR_ACTIVE_LOW;
        if (level)
            low |= REDIR_LEVEL;
        io_write(a, REG_REDIR_BASE + 2 * pin, REDIR_MASKED);
        io_write(a, REG_REDIR_BASE + 2 * pin + 1, (uint32_t)dest << 24);
        io_write(a, REG_REDIR_BASE + 2 * pin, low);
        return true;
    }
    return false;
}
