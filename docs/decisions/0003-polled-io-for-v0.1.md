# 0003 — Polled input and output in V0.1

**Status:** superseded by [0004](0004-interrupt-architecture.md) in V0.2 (input is now interrupt-driven and the idle loop uses HLT)

## Context
V0.1 includes an interactive shell, but interrupts (IDT, APIC) are a V0.2
item. Without them, the CPU cannot sleep waiting for a key: `HLT` with
IF = 0 never wakes up.

## Decision

- **The shell polls.** It reads the UART line-status register and the i8042
  status register in a loop, with `PAUSE` between polls.
- **Serial transmit busy-waits on THRE,** with a bounded spin; a wedged UART
  drops bytes instead of hanging the kernel. When the 16550A FIFO is detected,
  up to 16 bytes are written per status poll.
- **The i8042 is used as the firmware left it,** with scancode set 1 through
  controller translation. There is no controller reset or reconfiguration.
  Mouse (AUX) bytes are discarded.

## Consequences

- **The idle shell keeps one host CPU core busy under QEMU,** and spins a
  core on hardware. This is acceptable for a bring-up shell, and it is listed
  as a known limitation.
- **The i8042 must already be initialised by firmware.** This holds in QEMU
  with both SeaBIOS and OVMF. It is not guaranteed on all hardware; machines
  with no legacy i8042, or with USB-only keyboards and no emulation, have no
  keyboard input. The serial shell still works there.
- **V0.2 replaces polling** with IRQ-driven input, then makes the idle loop
  use `HLT`.
