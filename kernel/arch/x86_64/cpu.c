/* SPDX-License-Identifier: MIT */
/*
 * XENON OS — x86_64 CPU identification and halt.
 */
#include <arch/cpu.h>
#include <xenon/string.h>

static void cpuid(uint32_t leaf, uint32_t subleaf,
                  uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    __asm__ volatile("cpuid"
                     : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
                     : "a"(leaf), "c"(subleaf));
}

/* Copy a 32-bit register's bytes (little-endian) into `dst`. */
static void put_reg(char *dst, uint32_t reg)
{
    for (int i = 0; i < 4; i++)
        dst[i] = (char)((reg >> (8 * i)) & 0xff);
}

void arch_cpu_identify(struct cpu_info *info)
{
    uint32_t a, b, c, d;
    memset(info, 0, sizeof(*info));

    cpuid(0, 0, &a, &b, &c, &d);
    info->max_leaf = a;
    put_reg(&info->vendor[0], b);
    put_reg(&info->vendor[4], d);
    put_reg(&info->vendor[8], c);
    info->vendor[12] = '\0';

    if (info->max_leaf >= 1) {
        cpuid(1, 0, &a, &b, &c, &d);
        uint32_t base_family = (a >> 8) & 0xf;
        uint32_t base_model = (a >> 4) & 0xf;
        info->stepping = a & 0xf;
        info->family = base_family;
        info->model = base_model;
        /* Extended family/model rules from the Intel SDM / AMD APM. */
        if (base_family == 0xf)
            info->family += (a >> 20) & 0xff;
        if (base_family == 0x6 || base_family == 0xf)
            info->model += ((a >> 16) & 0xf) << 4;
        info->has_tsc = (d >> 4) & 1;
        info->hypervisor = (c >> 31) & 1;
        info->has_apic = (d >> 9) & 1;
        info->has_x2apic = (c >> 21) & 1;
        info->initial_apic_id = (uint8_t)(b >> 24);
    }

    cpuid(0x80000000u, 0, &a, &b, &c, &d);
    info->max_ext_leaf = a;

    if (info->max_ext_leaf >= 0x80000001u) {
        cpuid(0x80000001u, 0, &a, &b, &c, &d);
        info->has_nx = (d >> 20) & 1;
    }
    if (info->max_ext_leaf >= 0x80000004u) {
        for (uint32_t i = 0; i < 3; i++) {
            cpuid(0x80000002u + i, 0, &a, &b, &c, &d);
            put_reg(&info->brand[i * 16 + 0], a);
            put_reg(&info->brand[i * 16 + 4], b);
            put_reg(&info->brand[i * 16 + 8], c);
            put_reg(&info->brand[i * 16 + 12], d);
        }
        info->brand[48] = '\0';
        /* Brand strings are often left-padded with spaces; strip them. */
        size_t skip = 0;
        while (info->brand[skip] == ' ')
            skip++;
        if (skip)
            memmove(info->brand, info->brand + skip, 49 - skip);
    }
    if (info->max_ext_leaf >= 0x80000007u) {
        cpuid(0x80000007u, 0, &a, &b, &c, &d);
        info->has_invariant_tsc = (d >> 8) & 1;
    }
    /* Physical address width; 36 bits is the architectural default when
     * the leaf is absent (Intel SDM Vol. 3A, 4.1.4). */
    info->phys_addr_bits = 36;
    if (info->max_ext_leaf >= 0x80000008u) {
        cpuid(0x80000008u, 0, &a, &b, &c, &d);
        if ((a & 0xff) >= 32 && (a & 0xff) <= 52)
            info->phys_addr_bits = a & 0xff;
    }
}

#define MSR_EFER   0xC0000080u
#define EFER_LMA   (1ull << 10)
#define EFER_NXE   (1ull << 11)
#define CR0_WP     (1ull << 16)
#define CR0_PG     (1ull << 31)
#define CR4_PAE    (1ull << 5)
#define CR4_LA57   (1ull << 12)

bool arch_check_boot_state(const struct cpu_info *cpu, struct arch_boot_state *s)
{
    uint64_t cr0 = arch_read_cr0();
    uint64_t cr4 = arch_read_cr4();
    uint64_t efer = arch_rdmsr(MSR_EFER);

    s->long_mode = efer & EFER_LMA;
    s->paging = cr0 & CR0_PG;
    s->write_protect = cr0 & CR0_WP;
    s->pae = cr4 & CR4_PAE;
    s->nx_enabled = efer & EFER_NXE;
    s->paging_levels = (cr4 & CR4_LA57) ? 5 : 4;

    /* Limine enables NX whenever the CPU supports it. */
    bool nx_ok = !cpu->has_nx || s->nx_enabled;
    return s->long_mode && s->paging && s->write_protect && s->pae && nx_ok;
}

void arch_halt_forever(void)
{
    for (;;)
        __asm__ volatile("cli; hlt" ::: "memory");
}
