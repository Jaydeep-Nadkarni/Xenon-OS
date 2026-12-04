# 0005 — Memory management for V0.3

**Status:** accepted (V0.3). Replaces decision 3 of
[0004](0004-interrupt-architecture.md) (the fixed physical-mapping window).

## Context
V0.3 needs a physical frame allocator, kernel-owned page tables, page
allocation, a kernel heap and a slab allocator. It runs on one CPU with
interrupts that never allocate. V0.4 (threads, SMP) and V0.6 (user address
spaces) come later, so nothing chosen here may block per-CPU caches, locking
or a shared kernel half.

## Decisions

1. **The frame allocator is a bitmap with a "next free" hint, not a free
   list or a buddy allocator.**
   - Cost: 1 bit per 4 KiB frame (16 KiB for 512 MiB, 32 KiB per GiB),
     stored in usable memory found from the memory map.
   - It finds contiguous and aligned runs (2 MiB runs, DMA buffers later)
     without extra structures. A free list cannot do this.
   - A double free is detectable: the bit is already clear. A free list
     would corrupt itself silently.
   - Single-frame allocation scans from the hint. The hint is the lowest
     index that can be free, so the common case is one or two word reads.
     Freeing is O(1).
   - The tracked range ends at the highest usable or reclaimable byte, not
     at the highest map entry. QEMU reports a reserved region at 1 TiB, and
     counting it would have cost a 32 MiB bitmap.
   - A buddy allocator was considered. It gives O(log n) contiguous
     allocation but costs more metadata and code. Revisit it if `membench`
     shows the run search hurting a real workload.
   - Frame 0 is never handed out, so 0 can mean "no frame" in the API.

2. **The kernel builds its own page tables from scratch and leaves the
   bootloader's behind.**
   - The direct map keeps Limine's HHDM offset, so pointers taken before
     the switch (framebuffer, bitmap) stay valid. Usable and
     bootloader-reclaimable RAM is mapped RW, NX, WB. The framebuffer is
     mapped WC. Firmware and MMIO regions are not mapped there.
   - 2 MiB pages are used where a 2 MiB-aligned range lies inside a single
     memory-map entry. This keeps a large page from spanning two MTRR types,
     where the SDM leaves behaviour undefined. 1 GiB pages are not used yet.
   - The kernel image is mapped per section with W^X. Its frames are left
     out of the direct map, so there is no writable alias of kernel code.
   - Before CR3 is loaded, every kernel page and the live stack are checked
     to translate to the same frames under both sets of tables.
   - The PAT is programmed to one fixed layout. Entries 0–3 are kept at
     their power-on values, and WC sits at entry 5 as under Limine.
   - Mappings are not global yet. With one address space they gain nothing.
     V0.6 enables them for the kernel half.

3. **A kernel virtual area replaces the V0.2 fixed window.**
   - It is 256 MiB at 0xffffffffc0000000, one bit per page (8 KiB), first
     fit.
   - `vmm_alloc` gives page-backed memory with an unmapped guard page and a
     name. `physmap_map` maps device and firmware memory with the same API
     V0.2 had.
   - A table of 32 named areas lets a fault on a guard page say which area
     overflowed. Stacks are the main user. 32 is enough until threads exist
     in V0.4, which will need either a bigger table or a different record.

4. **The kernel moves off the bootloader's stack and frees bootloader
   memory.**
   - `mm_run_on_kernel_stack` switches RSP to a 64 KiB `vmm_alloc` stack
     with a guard page. Execution continues in `kernel_main_continue`.
   - Bootloader-reclaimable memory is then returned to the frame allocator.
     That memory holds Limine's page tables, stack and response structures.
   - Only frames that no other memory-map entry covers are freed.
   - Debug builds fill the reclaimed frames with 0xA5, so a stale reference
     shows up instead of reading plausible data.
   - A stack overflow now hits the guard page. The #PF cannot be delivered on
     that stack, so it escalates to #DF on IST1, and the report names the
     guard page of `'kernel stack'`.

5. **The heap is a slab allocator with power-of-two `kmalloc` classes from
   16 to 1024 bytes. Larger requests take whole pages.**
   - **Header on the slab page.** `kfree` finds a slab by rounding the
     pointer down to 4 KiB and checking a magic number. Nothing per frame is
     kept elsewhere. A `struct page`-style array would cost 8–64 bytes per
     frame in all of RAM.
   - **What the header costs** is that one-page slabs waste a slot in the
     larger classes. Payload efficiency is 98.8 % at 16 bytes and 93.8 % at
     256 bytes, but 87.5 % at 512 bytes and 75 % at 1024 bytes. Requests
     above 1024 bytes take whole pages: a 1025-byte request uses 4 KiB. Fix
     these with multi-page slabs, which need an off-page lookup, if
     measurements show the larger classes matter.
   - **Each cache keeps one empty slab** to absorb alloc/free churn at a
     slab boundary. It returns further empty slabs to the frame allocator.
   - **Debug builds trade speed for checking.** They poison freed objects,
     verify the poison on reuse, and find double frees exactly by walking
     the slab's free list. Release builds still reject foreign, misaligned
     and wrong-cache pointers, and double frees into an empty slab.
   - **There are no locks and no per-CPU caches yet.** Handlers never
     allocate, and there is one CPU. V0.4 adds both, guided by `membench`.

6. **Pure logic is kept apart from the hardware.**
   - `bitmap.c`, `pmm.c`, `paging.c` and `slab.c` touch memory only through
     what the caller passes in. That is the bitmap storage, the
     `table_virt`/`alloc_table` callbacks, or a page source. So they are
     unit-tested on the host under ASan and UBSan, including differential
     tests against simple models.
   - `mm.c`, `vmm.c` and `mmu.c` are the only code that touches CR3, the PAT
     or the direct map.

## Consequences

- **Memory protection is enforced and tested in QEMU.** Kernel stack
  overflow, writes to `.rodata` and execution from `.data` each fault with a
  report that names the region. The `fault so`, `fault wp` and `fault nx`
  integration tests check this.
- **The memory phase adds about 12 ms to kernel init** (release, nested
  KVM, measured alternately against V0.2 in one session). Its 520 bytes of
  log output plausibly account for 5–10 ms at the per-byte serial cost seen
  before. The rest is not broken down yet. See
  [benchmarks.md](../benchmarks.md).
- **None of the allocators is interrupt-safe or SMP-safe.** That is
  documented in `mm.h`, `vmm.h` and `slab.h`, and V0.4 must address it
  before a second CPU or a preemptive scheduler runs kernel code.
- **The kernel needs the bootloader to report its physical load address.**
  Without it the VMM cannot map the kernel, and it panics with a specific
  message.
