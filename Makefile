# XENON OS — top-level build.
#
#   make                 build the debug ISO           (build/debug/xenon.iso)
#   make BUILD=release   build the release ISO         (build/release/xenon.iso)
#   make run             boot the ISO in QEMU (BIOS), serial on this terminal
#   make run-uefi        boot the ISO in QEMU with OVMF (UEFI)
#   make run-headless    boot with no display window (serial only)
#   make debug           boot paused with a GDB stub on :1234 (TCG)
#   make gdb             attach GDB to a `make debug` session
#   make test            host unit tests + QEMU integration tests
#   make bench           boot-time baseline (N boots, see scripts/bench.py)
#   make clean           remove build/ ;  make distclean also removes Limine
#
# All paths are relative to this directory (the repository path may contain
# spaces); use `make -C <repo>` from elsewhere.

BUILD ?= debug
ifeq ($(filter $(BUILD),debug release),)
  $(error BUILD must be 'debug' or 'release', got '$(BUILD)')
endif

# ---- toolchain ---------------------------------------------------------------

TOOLCHAIN_DIR ?= $(HOME)/opt/xenon-cross
ifneq ($(wildcard $(TOOLCHAIN_DIR)/bin/x86_64-elf-gcc),)
  CROSS ?= $(TOOLCHAIN_DIR)/bin/x86_64-elf-
else
  CROSS ?= x86_64-elf-
endif
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
SIZE    := $(CROSS)size
HOSTCC  ?= gcc
PYTHON  ?= python3
QEMU    ?= qemu-system-x86_64
GDB     ?= gdb
XORRISO ?= xorriso

# ---- layout ------------------------------------------------------------------

BUILD_DIR  := build/$(BUILD)
OBJ_DIR    := $(BUILD_DIR)/obj
KERNEL     := $(BUILD_DIR)/xenon.elf
ISO        := $(BUILD_DIR)/xenon.iso
ISO_ROOT   := $(BUILD_DIR)/iso_root
LIMINE_DIR := boot/limine
LIMINE_VERSION := 12.11.3
LIMINE_STAMP   := $(LIMINE_DIR)/.xenon-limine-version

KERNEL_SRCS := $(sort $(wildcard kernel/arch/x86_64/*.c kernel/core/*.c \
                                 kernel/drivers/*.c kernel/lib/*.c kernel/mm/*.c))
KERNEL_ASM  := $(sort $(wildcard kernel/arch/x86_64/*.S))
KERNEL_OBJS := $(KERNEL_SRCS:%.c=$(OBJ_DIR)/%.o) $(KERNEL_ASM:%.S=$(OBJ_DIR)/%.o)
KERNEL_DEPS := $(KERNEL_OBJS:.o=.d)

# ---- flags -------------------------------------------------------------------

# Target/ABI: freestanding, no FP/SIMD (Limine does not enable SSE and the
# kernel must not clobber user FP state later), no red zone (interrupts will
# run on the kernel stack), kernel code model (linked in the top 2 GiB).
ARCH_FLAGS := -m64 -march=x86-64 -mabi=sysv -mno-80387 -mno-mmx -mno-sse \
              -mno-sse2 -mno-red-zone -mcmodel=kernel

WARN_FLAGS := -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes \
              -Wmissing-prototypes -Wpointer-arith -Wwrite-strings -Wundef \
              -Wcast-align -Wvla -Wimplicit-fallthrough

KERNEL_CFLAGS := -std=c11 -ffreestanding -fno-stack-protector -fno-stack-check \
                 -fno-PIC -fno-pie -fno-lto -fno-common -ffunction-sections \
                 -fdata-sections -fno-omit-frame-pointer \
                 $(ARCH_FLAGS) $(WARN_FLAGS) \
                 -Ikernel/include -Ikernel/arch/x86_64/include -MMD -MP

ifeq ($(BUILD),debug)
  KERNEL_CFLAGS += -Og -g -DXENON_DEBUG=1
else
  KERNEL_CFLAGS += -O2 -DXENON_DEBUG=0
endif

# -mno-red-zone at link time selects the no-red-zone libgcc multilib.
KERNEL_LDFLAGS := -nostdlib -static -mno-red-zone -Wl,--build-id=none \
                  -Wl,-z,max-page-size=0x1000 -Wl,--gc-sections \
                  -Wl,-T,linker.ld -Wl,-Map=$(BUILD_DIR)/xenon.map

# string.c implements memset/memcpy as loops; stop GCC from "optimising"
# them into calls to themselves.
$(OBJ_DIR)/kernel/lib/string.o: KERNEL_CFLAGS += -fno-tree-loop-distribute-patterns

# ---- QEMU --------------------------------------------------------------------

QEMU_ACCEL ?= $(if $(wildcard /dev/kvm),kvm,tcg)
QEMU_CPU   ?= $(if $(filter kvm,$(QEMU_ACCEL)),host,max)
QEMU_FLAGS := -machine q35 -accel $(QEMU_ACCEL) -cpu $(QEMU_CPU) -smp 2 -m 512M \
              -serial stdio $(QEMU_EXTRA)
OVMF_CODE  ?= /usr/share/OVMF/OVMF_CODE_4M.fd
OVMF_VARS  ?= /usr/share/OVMF/OVMF_VARS_4M.fd

# ---- top-level targets -------------------------------------------------------

.PHONY: all kernel iso run run-uefi run-headless debug gdb test test-unit \
        test-integration bench size clean distclean toolchain limine check-toolchain

all: iso

kernel: $(KERNEL)
iso: $(ISO)

check-toolchain:
	@command -v $(CC) >/dev/null 2>&1 || { \
	    echo "error: cross compiler '$(CC)' not found." >&2; \
	    echo "       run scripts/build-toolchain.sh or set CROSS=<prefix>" >&2; \
	    exit 1; }

toolchain:
	bash scripts/build-toolchain.sh $(TOOLCHAIN_DIR)

limine: $(LIMINE_STAMP)

$(LIMINE_STAMP): scripts/fetch-limine.sh
	@if [ -f $@ ] && [ "$$(cat $@)" = "$(LIMINE_VERSION)" ]; then touch $@; \
	 else bash scripts/fetch-limine.sh $(LIMINE_DIR); fi

# ---- kernel ------------------------------------------------------------------

$(OBJ_DIR)/%.o: %.c Makefile | check-toolchain
	@mkdir -p $(dir $@)
	@echo "  CC      $<"
	@$(CC) $(KERNEL_CFLAGS) -c $< -o $@

# Assembly goes through the C preprocessor (.S) with the same flags.
$(OBJ_DIR)/%.o: %.S Makefile | check-toolchain
	@mkdir -p $(dir $@)
	@echo "  AS      $<"
	@$(CC) $(KERNEL_CFLAGS) -c $< -o $@

$(KERNEL): $(KERNEL_OBJS) linker.ld
	@echo "  LD      $@"
	@$(CC) $(KERNEL_LDFLAGS) $(KERNEL_OBJS) -lgcc -o $@
	@$(SIZE) $@

-include $(KERNEL_DEPS)

# ---- bootable ISO (BIOS + UEFI hybrid) ----------------------------------------

$(ISO): $(KERNEL) boot/limine.conf $(LIMINE_STAMP)
	@echo "  ISO     $@"
	@rm -rf $(ISO_ROOT)
	@mkdir -p $(ISO_ROOT)/boot/limine $(ISO_ROOT)/EFI/BOOT
	@$(OBJCOPY) --strip-debug $(KERNEL) $(ISO_ROOT)/boot/xenon.elf
	@cp boot/limine.conf $(ISO_ROOT)/boot/limine/limine.conf
	@cp $(LIMINE_DIR)/limine-bios.sys $(LIMINE_DIR)/limine-bios-cd.bin \
	    $(LIMINE_DIR)/limine-uefi-cd.bin $(ISO_ROOT)/boot/limine/
	@cp $(LIMINE_DIR)/BOOTX64.EFI $(LIMINE_DIR)/BOOTIA32.EFI $(ISO_ROOT)/EFI/BOOT/
	@$(XORRISO) -as mkisofs -R -r -J -b boot/limine/limine-bios-cd.bin \
	    -no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
	    -apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
	    -efi-boot-part --efi-boot-image --protective-msdos-label \
	    $(ISO_ROOT) -o $@ 2>$(BUILD_DIR)/xorriso.log \
	    || { cat $(BUILD_DIR)/xorriso.log >&2; exit 1; }
	@$(LIMINE_DIR)/limine bios-install $@ >$(BUILD_DIR)/limine-install.log 2>&1 \
	    || { cat $(BUILD_DIR)/limine-install.log >&2; exit 1; }
	@echo "  OK      $@ ($$(du -k $@ | cut -f1) KiB)"

# ---- run / debug -------------------------------------------------------------

run: $(ISO)
	$(QEMU) $(QEMU_FLAGS) -cdrom $(ISO)

run-uefi: $(ISO)
	@[ -f $(OVMF_CODE) ] || { echo "error: OVMF not found at $(OVMF_CODE)" >&2; exit 1; }
	@cp $(OVMF_VARS) $(BUILD_DIR)/ovmf-vars.fd
	$(QEMU) $(QEMU_FLAGS) \
	    -drive if=pflash,format=raw,unit=0,file=$(OVMF_CODE),readonly=on \
	    -drive if=pflash,format=raw,unit=1,file=$(BUILD_DIR)/ovmf-vars.fd \
	    -cdrom $(ISO)

run-headless: $(ISO)
	$(QEMU) $(QEMU_FLAGS) -display none -cdrom $(ISO)

# TCG is used for debugging: software breakpoints are reliable there.
debug: $(ISO)
	@echo "QEMU paused with GDB stub on localhost:1234 -- run 'make gdb' in another terminal."
	$(QEMU) -machine q35 -accel tcg -cpu max -smp 2 -m 512M -serial stdio \
	    -no-reboot -no-shutdown -s -S -cdrom $(ISO)

gdb: $(KERNEL)
	$(GDB) -q $(KERNEL) -ex 'target remote localhost:1234' -ex 'break kernel_main'

# ---- tests and measurements --------------------------------------------------

test: test-unit test-integration

test-unit:
	@$(MAKE) --no-print-directory -C tests/unit HOSTCC=$(HOSTCC)

test-integration: $(ISO)
	$(PYTHON) scripts/qemu_test.py --iso $(ISO) --accel $(QEMU_ACCEL) \
	    --ovmf-code $(OVMF_CODE) --ovmf-vars $(OVMF_VARS) --out $(BUILD_DIR)/test

bench: $(ISO)
	$(PYTHON) scripts/bench.py --iso $(ISO) --accel $(QEMU_ACCEL) \
	    --kernel $(KERNEL) --out $(BUILD_DIR)/bench

size: $(KERNEL)
	@$(SIZE) -A $(KERNEL)

# ---- housekeeping ------------------------------------------------------------

clean:
	rm -rf build
	@$(MAKE) --no-print-directory -C tests/unit clean

distclean: clean
	rm -rf $(LIMINE_DIR)
