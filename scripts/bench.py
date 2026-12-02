#!/usr/bin/env python3
"""XENON OS — boot-time and size baseline.

Boots the ISO N times under QEMU and collects, per boot:
  * kernel init time          (kernel: TSC from first instruction to "booted")
  * per-phase init breakdown  (kernel: "Init phases (us): ...")
  * bootloader time           (Limine performance response: init -> exec)
  * host wall time to prompt  (host: QEMU process start -> shell prompt;
                               includes QEMU startup, firmware and Limine)
and reports median / p90 / min / max. Also reports kernel image size from
the ELF program headers.

All numbers are QEMU measurements on the host they were taken on; they do
not predict physical-hardware behaviour.
"""
import argparse
import json
import os
import platform
import re
import struct
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from xenon_qemu import QemuVM  # noqa: E402


def percentile(values, pct):
    """Nearest-rank percentile."""
    s = sorted(values)
    k = max(0, min(len(s) - 1, int(round(pct / 100.0 * len(s) + 0.5)) - 1))
    return s[k]


def stats(values):
    s = sorted(values)
    n = len(s)
    median = s[n // 2] if n % 2 else (s[n // 2 - 1] + s[n // 2]) / 2
    return {"n": n, "median": median, "p90": percentile(s, 90), "min": s[0], "max": s[-1]}


def elf_load_sizes(path):
    """Sum p_filesz / p_memsz over PT_LOAD segments of an ELF64 file."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x7fELF" or data[4] != 2:
        raise ValueError("not an ELF64 file")
    phoff, = struct.unpack_from("<Q", data, 0x20)
    phentsize, phnum = struct.unpack_from("<HH", data, 0x36)
    filesz = memsz = 0
    for i in range(phnum):
        p_type, _flags, _off, _va, _pa, p_filesz, p_memsz, _align = \
            struct.unpack_from("<IIQQQQQQ", data, phoff + i * phentsize)
        if p_type == 1:
            filesz += p_filesz
            memsz += p_memsz
    return filesz, memsz


def one_boot(iso, accel):
    vm = QemuVM(iso, accel=accel)
    try:
        vm.start()
        vm.wait_for(r"xenon> $", timeout=60)
        wall_ms = (time.monotonic() - vm.start_time) * 1000.0
        log = vm.output()
    finally:
        vm.stop()
    init = int(re.search(r"Kernel initialization complete in (\d+) us", log).group(1))
    loader = re.search(r"Bootloader: (\d+) us", log)
    phases = {}
    m = re.search(r"Init phases \(us\):([^\r\n]*)", log)
    if m:
        for name, value in re.findall(r"([a-z-]+) (\d+)", m.group(1)):
            phases[name] = int(value)
    return {"init_us": init, "loader_us": int(loader.group(1)) if loader else None,
            "wall_ms": wall_ms, "phases": phases}


def idle_and_irq(iso, accel, seconds):
    """Host CPU use while the shell is idle, plus the kernel's irqbench."""
    vm = QemuVM(iso, accel=accel)
    try:
        vm.start()
        vm.wait_for(r"xenon> $", timeout=60)
        time.sleep(0.5)     # let boot-time activity settle
        idle = vm.idle_cpu_fraction(seconds)
        result = {"idle_cpu": idle}
        out = vm.command("irqbench", timeout=30)
        for key, label in (("int_round_trip", r"INT round trip \(dispatch\)"),
                           ("eoi", r"LAPIC EOI write")):
            m = re.search(label + r"\s+(\d+) TSC ticks \((\d+) ns\)", out)
            if m:
                result[key + "_ticks"] = int(m.group(1))
                result[key + "_ns"] = int(m.group(2))
        return result
    finally:
        vm.stop()


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--iso", required=True)
    p.add_argument("--kernel", required=True, help="kernel ELF (for size)")
    p.add_argument("--accel", default="kvm", choices=["kvm", "tcg"])
    p.add_argument("--boots", type=int, default=20)
    p.add_argument("--out", default="build/bench")
    p.add_argument("--idle-boots", type=int, default=5,
                   help="boots used for the idle-CPU and irqbench measurements")
    p.add_argument("--idle-seconds", type=float, default=3.0)
    args = p.parse_args()
    os.makedirs(args.out, exist_ok=True)

    runs = []
    for i in range(args.boots):
        r = one_boot(args.iso, args.accel)
        runs.append(r)
        print(f"  boot {i + 1:2d}: init {r['init_us']:6d} us  loader {r['loader_us']} us  "
              f"wall {r['wall_ms']:7.1f} ms  phases {r['phases']}")

    idle_runs = []
    for i in range(args.idle_boots):
        r = idle_and_irq(args.iso, args.accel, args.idle_seconds)
        idle_runs.append(r)
        print(f"  idle {i + 1}: host CPU {r['idle_cpu'] * 100:5.1f} % of a core, "
              f"INT {r.get('int_round_trip_ns')} ns, EOI {r.get('eoi_ns')} ns")

    filesz, memsz = elf_load_sizes(args.kernel)
    qemu_version = subprocess.run(["qemu-system-x86_64", "--version"], capture_output=True,
                                  text=True).stdout.splitlines()[0]
    result = {
        "host": {"machine": platform.machine(), "kernel": platform.release(),
                 "cpu": _cpu_model(), "qemu": qemu_version, "accel": args.accel},
        "vm": "q35, 2 vCPU, 512 MiB, BIOS (SeaBIOS), Limine 12.11.3",
        "kernel_elf_bytes": os.path.getsize(args.kernel),
        "kernel_load_filesz": filesz,
        "kernel_load_memsz": memsz,
        "iso_bytes": os.path.getsize(args.iso),
        "init_us": stats([r["init_us"] for r in runs]),
        "loader_us": stats([r["loader_us"] for r in runs if r["loader_us"] is not None]),
        "wall_ms": stats([r["wall_ms"] for r in runs]),
        "phases_us": {name: stats([r["phases"][name] for r in runs if name in r["phases"]])
                      for name in runs[0]["phases"]},
        "runs": runs,
        "idle_runs": idle_runs,
    }
    if idle_runs:
        result["idle_cpu"] = stats([r["idle_cpu"] for r in idle_runs])
        for key in ("int_round_trip_ns", "eoi_ns"):
            values = [r[key] for r in idle_runs if key in r]
            if values:
                result[key] = stats(values)
    with open(os.path.join(args.out, "bench.json"), "w") as f:
        json.dump(result, f, indent=2)

    print(f"\nHost: {result['host']['cpu']} | {qemu_version} | accel={args.accel}")
    print(f"Kernel ELF {result['kernel_elf_bytes']} B; loaded file {filesz} B, "
          f"memory {memsz} B; ISO {result['iso_bytes']} B")
    print(f"{'metric':<22}{'median':>12}{'p90':>12}{'min':>12}{'max':>12}")
    for label, key in (("kernel init (us)", "init_us"), ("bootloader (us)", "loader_us"),
                       ("wall to prompt (ms)", "wall_ms")):
        s = result[key]
        print(f"{label:<22}{s['median']:>12.1f}{s['p90']:>12.1f}{s['min']:>12.1f}{s['max']:>12.1f}")
    for name, s in result["phases_us"].items():
        print(f"{'  phase ' + name:<22}{s['median']:>12.1f}{s['p90']:>12.1f}"
              f"{s['min']:>12.1f}{s['max']:>12.1f}")
    if "idle_cpu" in result:
        s = result["idle_cpu"]
        print(f"{'idle host CPU (%)':<22}{s['median'] * 100:>12.1f}{s['p90'] * 100:>12.1f}"
              f"{s['min'] * 100:>12.1f}{s['max'] * 100:>12.1f}")
    for label, key in (("INT round trip (ns)", "int_round_trip_ns"),
                       ("LAPIC EOI write (ns)", "eoi_ns")):
        if key in result:
            s = result[key]
            print(f"{label:<22}{s['median']:>12.1f}{s['p90']:>12.1f}"
                  f"{s['min']:>12.1f}{s['max']:>12.1f}")


def _cpu_model():
    try:
        with open("/proc/cpuinfo") as f:
            for line in f:
                if line.startswith("model name"):
                    return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or "unknown"


if __name__ == "__main__":
    main()
