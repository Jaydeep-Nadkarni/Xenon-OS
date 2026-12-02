#!/usr/bin/env python3
"""XENON OS — QEMU integration tests.

Boots the ISO under QEMU and verifies, end to end:
  * the boot log on serial (order and content),
  * the framebuffer contents (via QMP screendump),
  * every shell command, over serial and over the emulated PS/2 keyboard,
  * reboot (QEMU runs with -no-reboot, so a reset makes it exit),
  * panic handling (serial + screen, CPU halted afterwards),
  * UEFI boot via OVMF,
  * repeated unattended boots.

Exit status is non-zero if any check fails. Screenshots and serial logs are
written to --out.
"""
import argparse
import os
import re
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
    r"\[XENON\] CPU state verified: long mode",
    r"\[XENON\] Memory map: \d+ entries, [\d.]+ MiB usable",
    r"\[XENON\] Framebuffer initialized: \d+x\d+, 32 bpp",
    r"\[XENON\] Keyboard: PS/2 controller detected",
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
                                              "meminfo", "reboot", "panic")), out)
            out = vm.command("version")
            self.check("version: shows 0.1.0 and compiler",
                       "XENON OS 0.1.0" in out and "GCC 15.3.0" in out, out)
            out = vm.command("info")
            self.check("info: CPU, firmware, framebuffer, TSC, uptime",
                       all(k in out for k in ("CPU", "Firmware", "BIOS", "Framebuffer",
                                              "1280x800", "TSC frequency", "Uptime",
                                              "Limine 12.11.3")), out)
            out = vm.command("meminfo")
            self.check("meminfo: map, totals, kernel image",
                       all(k in out for k in ("Physical memory map", "Usable",
                                              "Totals by type", "Kernel image")), out)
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
            vm.wait_for(r"XENON OS 0\.1\.0[\s\S]*" + PROMPT, timeout=10, since=start)
            self.check("ps/2 keyboard: typed 'version' runs the command", True)
            start = vm.mark()
            vm.send_keys("HeLp\n")
            vm.wait_for(r"unknown command: HeLp", timeout=10, since=start)
            self.check("ps/2 keyboard: shift produces upper case", True)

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
            vm.wait_for(r"System halted\.", timeout=10, since=start)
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
        cases = [self.test_bios_boot_and_commands, self.test_panic, self.test_uefi,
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
