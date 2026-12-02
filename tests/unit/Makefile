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

TESTS := format string input memmap

format_SRCS := test_format.c $(ROOT)/kernel/lib/format.c $(ROOT)/kernel/lib/units.c
input_SRCS  := test_input.c $(ROOT)/kernel/drivers/kbd_set1.c \
               $(ROOT)/kernel/core/line_editor.c
memmap_SRCS := test_memmap.c $(ROOT)/kernel/core/memmap.c $(ROOT)/kernel/core/clock.c

.PHONY: all run clean
all: run

$(OUT):
	@mkdir -p $@

# Kernel string functions renamed to xn_* so they never shadow libc.
$(OUT)/kstring.o: $(ROOT)/kernel/lib/string.c string_rename.h | $(OUT)
	@$(HOSTCC) $(CFLAGS) -fno-builtin -include string_rename.h -c $< -o $@

$(OUT)/test_string: test_string.c $(OUT)/kstring.o test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) test_string.c $(OUT)/kstring.o -o $@

$(OUT)/test_%: $$(%_SRCS) test.h | $(OUT)
	@echo "  HOSTCC  $@"
	@$(HOSTCC) $(CFLAGS) $($*_SRCS) -o $@

.SECONDEXPANSION:
$(OUT)/test_format $(OUT)/test_input $(OUT)/test_memmap: $$($$(patsubst test_%,%,$$(notdir $$@))_SRCS)

run: $(TESTS:%=$(OUT)/test_%)
	@status=0; for t in $^; do ./$$t || status=1; done; \
	 if [ $$status -eq 0 ]; then echo "unit tests: PASS"; else echo "unit tests: FAIL" >&2; fi; \
	 exit $$status

clean:
	rm -rf $(OUT)
