/*
 * XENON OS — kernel linker script (x86_64, Limine protocol).
 *
 * The kernel is linked at the top 2 GiB of the address space, as the Limine
 * protocol requires for non-relocatable executables and as -mcmodel=kernel
 * assumes. Each output segment gets explicit permissions so Limine maps
 * text R-X, rodata R--, data/bss RW- (W^X; NX is enforced when available).
 */
OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)

PHDRS
{
    limine_requests PT_LOAD FLAGS(4);   /* R   */
    text            PT_LOAD FLAGS(5);   /* R X */
    rodata          PT_LOAD FLAGS(4);   /* R   */
    data            PT_LOAD FLAGS(6);   /* RW  */
}

SECTIONS
{
    . = 0xffffffff80000000;
    __kernel_start = .;

    /* Limine requests: kept together between start/end markers. Read-only
     * for the kernel; the bootloader writes responses before mapping. */
    .limine_requests : {
        KEEP(*(.limine_requests_start))
        KEEP(*(.limine_requests))
        KEEP(*(.limine_requests_end))
    } :limine_requests

    . = ALIGN(CONSTANT(MAXPAGESIZE));
    .text : {
        __text_start = .;
        *(.text .text.*)
        __text_end = .;
    } :text

    . = ALIGN(CONSTANT(MAXPAGESIZE));
    .rodata : {
        __rodata_start = .;
        *(.rodata .rodata.*)
        __rodata_end = .;
    } :rodata

    . = ALIGN(CONSTANT(MAXPAGESIZE));
    .data : {
        __data_start = .;
        *(.data .data.*)
        __data_end = .;
    } :data

    /* NOBITS: zero-filled by the ELF loader, occupies no file space. */
    .bss : {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        __bss_end = .;
    } :data

    __kernel_end = .;

    /DISCARD/ : {
        *(.eh_frame*)
        *(.note .note.*)
        *(.comment)
    }
}
