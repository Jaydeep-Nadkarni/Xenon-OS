# XENON OS — host unit tests for portable kernel components.
#
# Kernel sources are compiled with the host compiler under ASan/UBSan.
# Invoked from the top-level Makefile (`make test-unit`), or directly with
# `make -C tests/unit`.

HOSTCC  ?= gcc
ROOT    := ../..
OUT     := ../../build/unit

CFLAGS  := -std=c11 -O1 -g -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes \
           -fno-omit-frame-pointer -fsanitize=address,undefined \
           -fno-sanitize-recover=all -I$(ROOT)/kernel/include \
           -I$(ROOT)/kernel/arch/x86_64/include -DXENON_HOST_TEST=1

FORMAT_SRCS := test_format.c $(ROOT)/kernel/lib/format.c $(ROOT)/kernel/lib/units.c
INPUT_SRCS  := test_input.c $(ROOT)/kernel/drivers/kbd_set1.c \
               $(ROOT)/kernel/core/line_editor.c
MEMMAP_SRCS := test_memmap.c $(ROOT)/kernel/core/memmap.c $(ROOT)/kernel/core/clock.c
ACPI_SRCS   := test_acpi.c $(ROOT)/kernel/core/acpi.c $(ROOT)/kernel/core/madt.c
TIMER_SRCS  := test_timer.c $(ROOT)/kernel/core/timer.c
PMM_SRCS    := test_pmm.c $(ROOT)/kernel/lib/bitmap.c $(ROOT)/kernel/mm/pmm.c \
               $(ROOT)/kernel/core/memmap.c
PAGING_SRCS := test_paging.c $(ROOT)/kernel/arch/x86_64/paging.c
SLAB_SRCS   := test_slab.c $(ROOT)/kernel/mm/slab.c

TEST_BINS := $(OUT)/test_format $(OUT)/test_string $(OUT)/test_input $(OUT)/test_memmap \
             $(OUT)/test_acpi $(OUT)/test_timer $(OUT)/test_pmm \
             $(OUT)/test_paging $(OUT)/test_slab

.PHONY: all run clean
all: run

$(OUT):
	@mkdir -p $@

$(OUT)/test_format: $(FORMAT_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $(FORMAT_SRCS) -o $@

$(OUT)/test_input: $(INPUT_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $(INPUT_SRCS) -o $@

$(OUT)/test_memmap: $(MEMMAP_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $(MEMMAP_SRCS) -o $@

$(OUT)/test_acpi: $(ACPI_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $(ACPI_SRCS) -o $@

$(OUT)/test_timer: $(TIMER_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $(TIMER_SRCS) -o $@

$(OUT)/test_pmm: $(PMM_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $(PMM_SRCS) -o $@

$(OUT)/test_paging: $(PAGING_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $(PAGING_SRCS) -o $@

$(OUT)/test_slab: $(SLAB_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $(SLAB_SRCS) -o $@

# Kernel string functions are renamed to xn_* so they never shadow libc's.
$(OUT)/kstring.o: $(ROOT)/kernel/lib/string.c string_rename.h | $(OUT)
	@$(HOSTCC) $(CFLAGS) -fno-builtin -include string_rename.h -c $< -o $@

$(OUT)/test_string: test_string.c $(OUT)/kstring.o test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) test_string.c $(OUT)/kstring.o -o $@

run: $(TEST_BINS)
	@status=0; for t in $(TEST_BINS); do ./$$t || status=1; done; \
	 if [ $$status -eq 0 ]; then echo "unit tests: PASS"; else echo "unit tests: FAIL" >&2; fi; \
	 exit $$status

clean:
	rm -rf $(OUT)
