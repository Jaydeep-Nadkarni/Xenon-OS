#!/usr/bin/env python3
"""XENON OS — QEMU integration tests.

Boots the ISO under QEMU and verifies, end to end:
  * the boot log on serial (order and content),
  * the framebuffer contents (via QMP screendump),
  * every shell command, over serial and over the emulated PS/2 keyboard,
  * reboot (QEMU runs with -no-reboot, so a reset makes it exit),
  * panic handling (serial + screen, CPU halted afterwards),
  * CPU exceptions (#DE #UD #GP #PF #DF): register dump, IST stack, halt,
  * memory protection: stack guard page, W^X (.rodata write, .data execute),
    each fault naming the region the VMM finds the address in,
  * the memory managers: memtest self-test, no leaks across runs, membench,
  * interrupts: timer rate against the TSC, IRQ counts, idle CPU use,
    serial input echo latency from the halted shell, breakpoint resume,
  * UEFI boot via OVMF,
  * repeated unattended boots.

Exit status is non-zero if any check fails. Screenshots and serial logs are
written to --out.
"""
import argparse
import os
import re
import statistics
import sys
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from xenon_qemu import QemuError, QemuVM  # noqa: E402

# Theme colours (kernel/include/xenon/theme.h).
BG = (0x0b, 0x0e, 0x14)
FG = (0xd4, 0xda, 0xe3)
ACCENT = (0x7a, 0x8c, 0xff)
PANIC_BG = (0x5a, 0x0e, 0x14)

PROMPT = r"xenon> $"
BOOT_SEQUENCE = [
    r"XENON OS\r?\nEngineered for Speed\.",
    r"\[XENON\] Booting kernel\.\.\.",
    r"\[XENON\] Architecture: x86_64",
    r"\[XENON\] Bootloader: Limine 12\.11\.3, Limine base revision 6",
    r"\[XENON\] Initializing kernel\.\.\.",
    r"\[XENON\] GDT and TSS loaded \(IST stacks for #DF, NMI, #MC\)",
    r"\[XENON\] IDT loaded: 256 vectors",
    r"\[XENON\] CPU state verified: long mode",
    r"\[XENON\] Memory map: \d+ entries, [\d.]+ MiB usable",
    r"\[XENON\] Frame allocator: [\d.]+ MiB managed, [\d.]+ MiB free \(bitmap [\d.]+ KiB at "
    r"0x[0-9a-f]+\)",
    r"\[XENON\] Paging: kernel page tables active \(4-level, direct map [\d.]+ MiB, \d+ x 2 MiB "
    r"pages\)",
    r"\[XENON\] Kernel image mapped W\^X: text R-X, rodata R--, data RW-, NX; PAT ",
    r"\[XENON\] Heap: slab allocator ready \(7 size classes, 16-1024 bytes",
    r"\[XENON\] Kernel stack: 64 KiB at 0xffffffffc[0-9a-f]+, guard page below",
    r"\[XENON\] Reclaimed [\d.]+ (KiB|MiB) of bootloader memory \(\d+ frames\)",
    r"\[XENON\] ACPI: revision \d+, (RSDT|XSDT) with \d+ tables",
    r"\[XENON\] MADT: 2 CPUs \(2 enabled\), 1 I/O APIC, \d+ ISA overrides, \d+ NMI",
    r"\[XENON\] Legacy 8259 PIC remapped to 0x20 and masked",
    r"\[XENON\] Local APIC: id 0, version 0x[0-9a-f]+, \d+ LVT entries, xAPIC at 0x0*fee00000",
    r"\[XENON\] I/O APIC: id 0, version 0x[0-9a-f]+, GSI 0-23, at 0x0*fec00000",
    r"\[XENON\] Timer: LAPIC periodic at 100 Hz \(input \d+ kHz after /16, spread \d+ ppm\)",
    r"\[XENON\] Framebuffer initialized: \d+x\d+, 32 bpp",
    r"\[XENON\] IRQ 1 \(keyboard\) -> GSI 1, edge active-high, vector 0x31",
    r"\[XENON\] Keyboard: PS/2 controller detected \(IRQ 1\)",
    r"\[XENON\] IRQ 4 \(COM1\) -> GSI 4, edge active-high, vector 0x34",
    r"\[XENON\] Interrupts enabled",
    r"\[XENON\] Kernel initialization complete in \d+ us\.",
    r"\[XENON\] XENON OS successfully booted\.",
]


class Suite:
    def __init__(self, args):
        self.args = args
        self.passed = 0
        self.failed = []
        os.makedirs(args.out, exist_ok=True)

    def vm(self, firmware="bios"):
        return QemuVM(self.args.iso, accel=self.args.accel, firmware=firmware,
                      ovmf_code=self.args.ovmf_code, ovmf_vars=self.args.ovmf_vars)

    def check(self, name, cond, detail=""):
        if cond:
            self.passed += 1
            print(f"  PASS  {name}")
        else:
            self.failed.append(name)
            print(f"  FAIL  {name}" + (f": {detail}" if detail else ""))

    def save_log(self, vm, name):
        with open(os.path.join(self.args.out, f"{name}-serial.log"), "w") as f:
            f.write(vm.output())

    def boot(self, vm, name):
        vm.start()
        vm.wait_for(PROMPT, timeout=30)
        log = vm.output()
        pos = 0
        ordered = True
        for pattern in BOOT_SEQUENCE:
            m = re.compile(pattern).search(log, pos)
            if not m:
                ordered = False
                self.check(f"{name}: boot log contains /{pattern}/", False)
                break
            pos = m.end()
        if ordered:
            self.check(f"{name}: boot log complete and in order", True)
        self.check(f"{name}: no warnings or errors except known ones",
                   all("TSC is not invariant" in line for line in log.splitlines()
                       if "warning:" in line or "error:" in line),
                   "unexpected warning/error in boot log")
        return log

    # ---- test cases ------------------------------------------------------

    def test_bios_boot_and_commands(self):
        print("[bios] boot, framebuffer, shell commands")
        vm = self.vm("bios")
        try:
            log = self.boot(vm, "bios")
            self.check("bios: firmware reported as BIOS", "firmware BIOS" in log)

            img = vm.screendump(os.path.join(self.args.out, "bios-boot.ppm"))
            img.save_png(os.path.join(self.args.out, "bios-boot.png"))
            self.check_framebuffer(img, "bios")

            out = vm.command("help")
            self.check("help: lists all commands",
                       all(c in out for c in ("help", "clear", "info", "version",
                                              "meminfo", "memtest", "membench", "irqinfo",
                                              "irqbench", "reboot", "panic", "fault")), out)
            out = vm.command("version")
            self.check("version: shows 0.3.0 and compiler",
                       "XENON OS 0.3.0" in out and "GCC 15.3.0" in out, out)
            out = vm.command("info")
            self.check("info: CPU, firmware, framebuffer, TSC, uptime",
                       all(k in out for k in ("CPU", "Firmware", "BIOS", "Framebuffer",
                                              "1280x800", "TSC frequency", "Uptime",
                                              "Limine 12.11.3")), out)
            out = vm.command("meminfo")
            self.check("meminfo: map, totals, kernel image",
                       all(k in out for k in ("Physical memory map", "Usable",
                                              "Totals by type", "Kernel image")), out)
            self.check("meminfo: frame allocator, page tables, stack, heap caches",
                       all(k in out for k in ("Memory manager", "Frame bitmap", "Page tables",
                                              "Kernel virtual", "guard page below",
                                              "W^X kernel image, NX", "kmalloc-16",
                                              "kmalloc-1024", "Large kmalloc")), out)
            self.check_memory(vm, "bios")
            out = vm.command("frobnicate now")
            self.check("unknown command reported", "unknown command: frobnicate" in out, out)
            out = vm.command("   ")
            self.check("blank line is ignored", "unknown" not in out, out)
            out = vm.command("hep\x7f\x7felp")
            self.check("line editing: backspace", "Commands" in out, out)
            out = vm.command("he\x15help")
            self.check("line editing: Ctrl+U kills line", "Commands" in out, out)
            out = vm.command("\x1b[Ahelp")
            self.check("line editing: escape sequences ignored", "Commands" in out, out)

            # Same shell over the emulated PS/2 keyboard (QMP send-key).
            start = vm.mark()
            vm.send_keys("version\n")
            vm.wait_for(r"XENON OS 0\.3\.0[\s\S]*" + PROMPT, timeout=10, since=start)
            self.check("ps/2 keyboard: typed 'version' runs the command", True)
            start = vm.mark()
            vm.send_keys("HeLp\n")
            vm.wait_for(r"unknown command: HeLp", timeout=10, since=start)
            self.check("ps/2 keyboard: shift produces upper case", True)
            out = vm.command("irqinfo")
            kbd = re.search(r"IRQ 1\s+keyboard\s+(\d+)", out)
            # Every key press and release is one scancode byte and one IRQ.
            self.check("irqinfo: keyboard interrupts counted (press + release per key)",
                       kbd is not None and int(kbd.group(1)) >= 2 * len("version\nHeLp\n"), out)
            # One serial interrupt may drain several bytes (QEMU delivers
            # host input in chunks), so check that the count grows rather
            # than expecting one interrupt per byte.
            com = re.search(r"IRQ 4\s+COM1\s+(\d+)", out)
            com_after = re.search(r"IRQ 4\s+COM1\s+(\d+)", vm.command("irqinfo"))
            self.check("irqinfo: serial interrupts counted",
                       com is not None and com_after is not None and int(com.group(1)) > 0
                       and int(com_after.group(1)) > int(com.group(1)), out)

            self.check_interrupts(vm, "bios")

            out = vm.command("clear")
            self.check("clear: ANSI clear sent on serial", "\x1b[2J" in out, repr(out))
            img = vm.screendump(os.path.join(self.args.out, "bios-clear.ppm"))
            img.save_png(os.path.join(self.args.out, "bios-clear.png"))
            # After clear only the header and a prompt remain: the console
            # region (below ~y=130) should be almost entirely background.
            region = (0, 140, img.width, img.height)
            area = img.width * (img.height - 140)
            bg = img.count_color(BG, region)
            self.check("clear: console region is cleared", bg > 0.98 * area,
                       f"{bg}/{area} background pixels")

            start = vm.mark()
            vm.send("reboot\r")
            vm.wait_for(r"Rebooting\.\.\.", timeout=5, since=start)
            code = vm.wait_exit(timeout=15)
            self.check("reboot: machine reset (QEMU exited via -no-reboot)", code == 0,
                       f"exit code {code}")
        finally:
            self.save_log(vm, "bios")
            vm.stop()

    def check_memory(self, vm, name):
        """memtest twice (the second run must not grow metadata), membench."""
        runs = []
        for i in range(2):
            out = vm.command("memtest", timeout=60)
            steps = re.findall(r"^  (\S.*?)\s+(ok|FAILED)\s*$", out, re.M)
            free = re.search(r"free frames (\d+) -> (\d+)", out)
            runs.append(free)
            self.check(f"{name}: memtest run {i + 1} passes all {len(steps)} checks",
                       "memtest: PASS" in out and len(steps) == 7
                       and all(s[1] == "ok" for s in steps), out)
        self.check(f"{name}: memtest leaves free memory unchanged on a warm run",
                   runs[1] is not None and runs[1].group(1) == runs[1].group(2),
                   runs[1].group(0) if runs[1] else "no free-frame line")
        out = vm.command("membench", timeout=120)
        rows = re.findall(r"^  (frame|frames|kmalloc|vmm_alloc)\b.*?\s(\d+\.\d)\s+(\d+\.\d)\s*$",
                          out, re.M)
        self.check(f"{name}: membench reports 8 operations", len(rows) == 8
                   and "membench: done" in out and "incomplete" not in out, out)

    def check_interrupts(self, vm, name):
        """Timer rate against the TSC, idle CPU, irqbench, breakpoint resume."""
        def sample():
            out = vm.command("irqinfo")
            ticks = re.search(r"Timer uptime\s+(\d+) ticks", out)
            tsc = re.search(r"TSC uptime\s+(\d+)\.(\d+) s", out)
            err = re.search(r"LAPIC error\s+(\d+)", out)
            spurious = re.search(r"spurious\s+(\d+)", out)
            if not (ticks and tsc and err and spurious):
                return None
            return (int(ticks.group(1)), int(tsc.group(1)) + int(tsc.group(2)) / 1000.0,
                    int(err.group(1)), int(spurious.group(1)))
        a = sample()
        idle = vm.idle_cpu_fraction(3.0)
        b = sample()
        self.check(f"{name}: irqinfo reports timer, LAPIC error and spurious counts",
                   a is not None and b is not None)
        if a and b:
            tick_s = (b[0] - a[0]) / 100.0
            tsc_s = b[1] - a[1]
            ratio = tick_s / tsc_s if tsc_s else 0
            self.check(f"{name}: timer ticks at 100 Hz (tick/TSC = {ratio:.4f})",
                       0.97 < ratio < 1.03, f"{tick_s:.3f} s of ticks over {tsc_s:.3f} s")
            self.check(f"{name}: no LAPIC errors", b[2] == 0, str(b))
        self.check(f"{name}: idle shell halts the CPU ({idle * 100:.1f}% of a host core)",
                   idle < 0.25, f"{idle:.3f}")
        self.check_echo_latency(vm, name)
        out = vm.command("irqbench", timeout=30)
        self.check(f"{name}: irqbench reports INT and EOI cost",
                   re.search(r"INT round trip \(dispatch\)\s+\d+ TSC ticks", out) is not None
                   and re.search(r"LAPIC EOI write\s+\d+ TSC ticks", out) is not None, out)
        out = vm.command("fault bp")
        self.check(f"{name}: breakpoint exception reported and resumed",
                   "Breakpoint (#BP) at 0xffffffff8" in out
                   and "Resumed after the exception." in out, out)
        out = vm.command("fault nonsense")
        self.check(f"{name}: unknown fault kind rejected",
                   "usage: fault <kind>" in out and "df" in out, out)

    def check_echo_latency(self, vm, name, rounds=50):
        """Serial byte in -> echo out, from the idle (halted) shell.

        The COM1 IRQ must wake the CPU at once. If input were only noticed
        on timer ticks, latency would spread over 0-10 ms (median about
        5 ms). Measured medians under nested KVM are 1.0-1.2 ms through this
        harness, and 0.5-0.7 ms with per-chunk timestamps.
        """
        lat = []
        try:
            for i in range(rounds):
                before = vm.mark()
                t0 = time.perf_counter()
                vm.send("a")
                vm.wait_for(r"a", timeout=2, since=before)
                lat.append((time.perf_counter() - t0) * 1000.0)
                before = vm.mark()
                vm.send("\x7f")                     # erase it again: echoes "\b \b"
                vm.wait_for(r"\x08 \x08", timeout=2, since=before)
                # Vary the arrival phase against the 10 ms timer tick.
                time.sleep(0.002 + (i % 7) * 0.0013)
        except QemuError as e:
            self.check(f"{name}: serial input is echoed", False, str(e))
            return
        med = statistics.median(lat)
        p90 = sorted(lat)[int(0.9 * (len(lat) - 1))]
        self.check(f"{name}: serial echo is prompt (median {med:.2f} ms, p90 {p90:.2f} ms)",
                   med < 3.0, f"{len(lat)} samples: {sorted(lat)}")

    def test_exceptions(self):
        """Each fatal exception kind: name, register dump, IST for #DF, halt."""
        expected = {
            "de": ("#DE", r"CPU exception 0 \(#DE divide error\)", None),
            "ud": ("#UD", r"CPU exception 6 \(#UD invalid opcode\)", None),
            "gp": ("#GP", r"CPU exception 13 \(#GP general protection\), error code 0x0", None),
            "pf": ("#PF", r"CPU exception 14 \(#PF page fault\), error code 0x0",
                   r"CR2 0000000000dead00[\s\S]*page fault: non-present page on read"
                   r" in kernel mode[\s\S]*CR2 address: lower half \(user space; nothing is "
                   r"mapped there\); not mapped"),
            "df": ("#DF", r"CPU exception 8 \(#DF double fault\), error code 0x0",
                   r"RSP 8000000000000000"),
            # Kernel stack overflow: the #PF on the guard page cannot be
            # delivered on the same stack, so it escalates to #DF (IST1).
            "so": ("#DF", r"CPU exception 8 \(#DF double fault\), error code 0x0",
                   r"CR2 address: guard page below 'kernel stack' \(0xffffffffc[0-9a-f]+-"
                   r"0xffffffffc[0-9a-f]+\): overflow of that area; not mapped"),
            # W^X: a write to .rodata and a jump into .data are both refused.
            "wp": ("#PF", r"CPU exception 14 \(#PF page fault\), error code 0x3",
                   r"page fault: protection violation on write in kernel mode[\s\S]*"
                   r"CR2 address: kernel \.rodata \(read-only\); mapped: 4 KiB page -> "
                   r"0x[0-9a-f]+, R- NX, write-back"),
            "nx": ("#PF", r"CPU exception 14 \(#PF page fault\), error code 0x11",
                   r"page fault: protection violation on instruction fetch in kernel mode"
                   r"[\s\S]*CR2 address: kernel \.data \(read/write\); mapped: 4 KiB page -> "
                   r"0x[0-9a-f]+, RW NX, write-back"),
        }
        details = {"pf": "CR2 and decoded error", "df": "IST stack used",
                   "so": "guard page named as the fault address",
                   "wp": "write refused, .rodata named", "nx": "execute refused, .data named"}
        for kind, (label, headline, extra) in expected.items():
            print(f"[exception] fault {kind}")
            vm = self.vm("bios")
            try:
                self.boot(vm, f"fault-{kind}")
                start = vm.mark()
                vm.send(f"fault {kind}\r")
                # Include the line ending; see test_panic.
                vm.wait_for(r"System halted\.\r\n", timeout=10, since=start)
                out = vm.output()[start:]
                self.check(f"fault {kind}: {label} reported with name and error code",
                           re.search(headline, out) is not None, out)
                dump = all(re.search(r, out) for r in
                           (r"RIP ffffffff8[0-9a-f]{7}  CS 0008", r"RSP [0-9a-f]{16}  SS 0010",
                            r"RAX [0-9a-f]{16}", r"R15 [0-9a-f]{16}", r"CR3 [0-9a-f]{16}"))
                self.check(f"fault {kind}: register dump present", dump, out)
                if extra:
                    self.check(f"fault {kind}: {details[kind]}", re.search(extra, out) is not None,
                               out)
                if kind == "pf":
                    img = vm.screendump(os.path.join(self.args.out, "fault-pf.ppm"))
                    img.save_png(os.path.join(self.args.out, "fault-pf.png"))
                    self.check("fault pf: panic banner on screen",
                               img.count_color(PANIC_BG) > 1000)
                before = vm.mark()
                vm.send("help\r")
                time.sleep(1.0)
                self.check(f"fault {kind}: system halted", vm.mark() == before,
                           repr(vm.output()[before:]))
            finally:
                self.save_log(vm, f"fault-{kind}")
                vm.stop()

    def check_framebuffer(self, img, name):
        self.check(f"{name}: framebuffer is 1280x800", (img.width, img.height) == (1280, 800),
                   f"{img.width}x{img.height}")
        header = (0, 0, img.width, 130)
        accent = img.count_color(ACCENT, header)
        self.check(f"{name}: header drawn in accent colour", accent > 2000,
                   f"{accent} accent pixels in header")
        total = img.width * img.height
        bg = img.count_color(BG)
        self.check(f"{name}: background colour dominates", bg > 0.80 * total,
                   f"{bg}/{total}")
        fg = img.count_color(FG, (0, 130, img.width, img.height))
        self.check(f"{name}: console text rendered", fg > 1000, f"{fg} text pixels")

    def test_panic(self):
        print("[panic] shell-triggered kernel panic")
        vm = self.vm("bios")
        try:
            self.boot(vm, "panic")
            start = vm.mark()
            vm.send("panic integration test\r")
            # Wait for the line ending too: the reader can deliver the text
            # and its "\r\n" in separate chunks, and late bytes would look
            # like output after the halt.
            vm.wait_for(r"System halted\.\r\n", timeout=10, since=start)
            out = vm.output()[start:]
            self.check("panic: banner on serial", "*** KERNEL PANIC ***" in out, out)
            self.check("panic: message preserved", "panic: integration test" in out, out)
            self.check("panic: source location reported", "core/shell.c:" in out, out)
            img = vm.screendump(os.path.join(self.args.out, "panic.ppm"))
            img.save_png(os.path.join(self.args.out, "panic.png"))
            self.check("panic: banner on screen", img.count_color(PANIC_BG) > 1000)
            # The CPU is halted: further input must produce nothing.
            before = vm.mark()
            vm.send("help\r")
            time.sleep(1.0)
            self.check("panic: system halted (no response to input)",
                       vm.mark() == before, repr(vm.output()[before:]))
        finally:
            self.save_log(vm, "panic")
            vm.stop()

    def test_uefi(self):
        print("[uefi] OVMF boot")
        if not (os.path.exists(self.args.ovmf_code) and os.path.exists(self.args.ovmf_vars)):
            self.check("uefi: OVMF firmware available", False, self.args.ovmf_code)
            return
        vm = self.vm("uefi")
        try:
            log = self.boot(vm, "uefi")
            self.check("uefi: firmware reported as UEFI (64-bit)",
                       "firmware UEFI (64-bit)" in log)
            img = vm.screendump(os.path.join(self.args.out, "uefi-boot.ppm"))
            img.save_png(os.path.join(self.args.out, "uefi-boot.png"))
            header = img.count_color(ACCENT, (0, 0, img.width, 130))
            self.check("uefi: header drawn", header > 2000, f"{header} accent pixels")
            out = vm.command("info")
            self.check("uefi: info works", "UEFI (64-bit)" in out, out)
            start = vm.mark()
            vm.send_keys("version\n")
            vm.wait_for(r"XENON OS 0\.3\.0[\s\S]*" + PROMPT, timeout=10, since=start)
            self.check("uefi: ps/2 keyboard works (IRQ 1)", True)
            self.check_memory(vm, "uefi")
            self.check_interrupts(vm, "uefi")
        finally:
            self.save_log(vm, "uefi")
            vm.stop()

    def test_repeated_boots(self, count):
        print(f"[repeat] {count} unattended boots")
        ok = 0
        for i in range(count):
            vm = self.vm("bios")
            try:
                vm.start()
                vm.wait_for(r"successfully booted\.[\s\S]*" + PROMPT, timeout=30)
                ok += 1
            except QemuError as e:
                print(f"    boot {i + 1} failed: {e}")
            finally:
                vm.stop()
        self.check(f"repeat: {ok}/{count} boots reached the shell", ok == count)

    def run(self):
        cases = [self.test_bios_boot_and_commands, self.test_panic, self.test_exceptions,
                 self.test_uefi,
                 lambda: self.test_repeated_boots(self.args.repeat)]
        for case in cases:
            try:
                case()
            except Exception as e:  # report and continue with the next case
                self.check(f"{getattr(case, '__name__', 'case')} completed", False, str(e))
                traceback.print_exc()
        total = self.passed + len(self.failed)
        print(f"\nintegration tests: {self.passed}/{total} passed")
        if self.failed:
            print("failed:\n  " + "\n  ".join(self.failed))
            return 1
        return 0


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--iso", required=True)
    p.add_argument("--accel", default="kvm", choices=["kvm", "tcg"])
    p.add_argument("--ovmf-code", default="/usr/share/OVMF/OVMF_CODE_4M.fd")
    p.add_argument("--ovmf-vars", default="/usr/share/OVMF/OVMF_VARS_4M.fd")
    p.add_argument("--repeat", type=int, default=5)
    p.add_argument("--out", default="build/test")
    args = p.parse_args()
    if not os.path.exists(args.iso):
        sys.exit(f"ISO not found: {args.iso}")
    sys.exit(Suite(args).run())


if __name__ == "__main__":
    main()
