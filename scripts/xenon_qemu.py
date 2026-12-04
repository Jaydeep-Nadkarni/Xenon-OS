"""XENON OS — QEMU automation helpers shared by qemu_test.py and bench.py.

Drives a QEMU instance through:
  * the guest serial port (QEMU stdio)  -> read kernel logs, type commands
  * QMP (JSON machine protocol, UNIX socket) -> PS/2 key injection, screendumps
"""
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import time
import zlib


class QemuError(RuntimeError):
    pass


class QemuVM:
    def __init__(self, iso, accel="kvm", firmware="bios", ovmf_code=None,
                 ovmf_vars=None, memory="512M", smp=2):
        self.iso = iso
        self.accel = accel
        self.firmware = firmware
        self.ovmf_code = ovmf_code
        self.ovmf_vars = ovmf_vars
        self.memory = memory
        self.smp = smp
        # Sockets and scratch files live on the Linux filesystem: AF_UNIX
        # sockets are not supported on WSL's Windows-drive mounts.
        self.tmpdir = tempfile.mkdtemp(prefix="xenon-qemu-")
        self.qmp_path = os.path.join(self.tmpdir, "qmp.sock")
        self.proc = None
        self.qmp_sock = None
        self.qmp_file = None
        self._buf = bytearray()
        self._lock = threading.Lock()
        # Signalled by the reader thread on every chunk and at EOF, so
        # wait_for returns as soon as the output arrives. Polling with a
        # sleep would add up to one poll interval to every measured latency.
        self._cond = threading.Condition(self._lock)
        self._eof = False
        self._reader = None
        self.start_time = None

    # ---- lifecycle -------------------------------------------------------

    def command_line(self):
        cpu = "host" if self.accel == "kvm" else "max"
        cmd = ["qemu-system-x86_64", "-machine", "q35", "-accel", self.accel,
               "-cpu", cpu, "-smp", str(self.smp), "-m", self.memory,
               "-display", "none", "-vga", "std", "-monitor", "none",
               "-serial", "stdio", "-no-reboot",
               "-qmp", f"unix:{self.qmp_path},server=on,wait=off"]
        if self.firmware == "uefi":
            vars_copy = os.path.join(self.tmpdir, "ovmf-vars.fd")
            with open(self.ovmf_vars, "rb") as src, open(vars_copy, "wb") as dst:
                dst.write(src.read())
            cmd += ["-drive", f"if=pflash,format=raw,unit=0,file={self.ovmf_code},readonly=on",
                    "-drive", f"if=pflash,format=raw,unit=1,file={vars_copy}"]
        cmd += ["-cdrom", self.iso]
        return cmd

    def start(self):
        if os.path.exists(self.qmp_path):
            os.unlink(self.qmp_path)
        self.start_time = time.monotonic()
        self.proc = subprocess.Popen(self.command_line(), stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()
        self._connect_qmp()
        return self

    def _read_loop(self):
        while True:
            chunk = self.proc.stdout.read1(4096)
            with self._cond:
                if not chunk:
                    self._eof = True
                    self._cond.notify_all()
                    return
                self._buf += chunk
                self._cond.notify_all()

    def _connect_qmp(self, timeout=10.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.proc.poll() is not None:
                raise QemuError("QEMU exited early: " + self.proc.stderr.read().decode(errors="replace"))
            try:
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                s.connect(self.qmp_path)
                self.qmp_sock = s
                self.qmp_file = s.makefile("rwb")
                greeting = json.loads(self.qmp_file.readline())
                if "QMP" not in greeting:
                    raise QemuError("unexpected QMP greeting")
                self.qmp("qmp_capabilities")
                return
            except (FileNotFoundError, ConnectionRefusedError):
                time.sleep(0.02)
        raise QemuError("could not connect to QMP socket")

    def stop(self):
        if self.qmp_file:
            try:
                self.qmp_file.close()
                self.qmp_sock.close()
            except OSError:
                pass
            self.qmp_file = None
        if self.proc and self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait(timeout=10)
        shutil.rmtree(self.tmpdir, ignore_errors=True)

    def wait_exit(self, timeout):
        try:
            return self.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            return None

    def cpu_seconds(self):
        """User + system CPU time consumed so far by the QEMU process (Linux)."""
        with open(f"/proc/{self.proc.pid}/stat") as f:
            fields = f.read().rsplit(")", 1)[1].split()
        # Fields after the command name: utime and stime are the 12th and
        # 13th (stat fields 14 and 15), in clock ticks.
        ticks = int(fields[11]) + int(fields[12])
        return ticks / os.sysconf("SC_CLK_TCK")

    def idle_cpu_fraction(self, seconds):
        """Average host CPU use (1.0 = one core) over `seconds` of guest idle."""
        c0, t0 = self.cpu_seconds(), time.monotonic()
        time.sleep(seconds)
        c1, t1 = self.cpu_seconds(), time.monotonic()
        return (c1 - c0) / (t1 - t0)

    def __enter__(self):
        return self.start()

    def __exit__(self, *exc):
        self.stop()

    # ---- serial ----------------------------------------------------------

    def output(self):
        with self._lock:
            return self._buf.decode("utf-8", errors="replace")

    def mark(self):
        """Position in the output stream; pass to wait_for(since=...)."""
        with self._lock:
            return len(self._buf)

    def wait_for(self, pattern, timeout=10.0, since=0):
        """Wait until `pattern` (regex) appears after offset `since`."""
        rx = re.compile(pattern)
        deadline = time.monotonic() + timeout
        with self._cond:
            while True:
                text = self._buf[since:].decode("utf-8", errors="replace")
                m = rx.search(text)
                if m:
                    return m
                left = deadline - time.monotonic()
                if left <= 0:
                    raise QemuError(f"timeout waiting for {pattern!r}; output since mark:\n"
                                    f"{text[-2000:]}")
                # EOF means the reader has drained everything QEMU wrote, so
                # output printed just before an exit is still matched.
                if self._eof:
                    raise QemuError(f"QEMU exited while waiting for {pattern!r}:\n{text[-2000:]}")
                self._cond.wait(left)

    def send(self, text):
        self.proc.stdin.write(text.encode())
        self.proc.stdin.flush()

    def command(self, line, timeout=10.0, prompt=r"xenon> $"):
        """Type a command on serial and return its output (up to the next prompt)."""
        start = self.mark()
        self.send(line + "\r")
        self.wait_for(prompt, timeout=timeout, since=start)
        with self._lock:
            return self._buf[start:].decode("utf-8", errors="replace")

    # ---- QMP -------------------------------------------------------------

    def qmp(self, command, **arguments):
        msg = {"execute": command}
        if arguments:
            msg["arguments"] = arguments
        self.qmp_file.write(json.dumps(msg).encode() + b"\n")
        self.qmp_file.flush()
        while True:
            reply = json.loads(self.qmp_file.readline())
            if "event" in reply:
                continue
            if "error" in reply:
                raise QemuError(f"QMP {command} failed: {reply['error']}")
            return reply.get("return")

    def send_keys(self, text):
        """Type ASCII text on the emulated PS/2 keyboard."""
        # Each key is held for `hold-time` ms and released by a QEMU timer;
        # waiting longer than that keeps modifiers from leaking into the
        # next key.
        for ch in text:
            self.qmp("send-key", keys=_qcodes(ch), **{"hold-time": 20})
            time.sleep(0.05)

    def screendump(self, path):
        self.qmp("screendump", filename=path)
        # QEMU writes the file synchronously before replying.
        return read_ppm(path)


_SHIFTED = {'!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6', '&': '7',
            '*': '8', '(': '9', ')': '0', '_': 'minus', '+': 'equal', '?': 'slash',
            ':': 'semicolon', '"': 'apostrophe', '<': 'comma', '>': 'dot'}
_PLAIN = {' ': 'spc', '\n': 'ret', '\r': 'ret', '-': 'minus', '=': 'equal',
          '/': 'slash', '.': 'dot', ',': 'comma', ';': 'semicolon', "'": 'apostrophe'}


def _qcodes(ch):
    def key(name):
        return {"type": "qcode", "data": name}
    if ch.isalpha() and ch.isupper():
        return [key("shift"), key(ch.lower())]
    if ch.isalnum():
        return [key(ch)]
    if ch in _PLAIN:
        return [key(_PLAIN[ch])]
    if ch in _SHIFTED:
        return [key("shift"), key(_SHIFTED[ch])]
    raise ValueError(f"no qcode for {ch!r}")


# ---- images ------------------------------------------------------------------

class Image:
    def __init__(self, width, height, pixels):
        self.width = width
        self.height = height
        self.pixels = pixels  # bytes, RGB888 row-major

    def pixel(self, x, y):
        i = (y * self.width + x) * 3
        return tuple(self.pixels[i:i + 3])

    def count_color(self, rgb, region=None):
        x0, y0, x1, y1 = region or (0, 0, self.width, self.height)
        target = bytes(rgb)
        n = 0
        for y in range(y0, y1):
            row = self.pixels[(y * self.width + x0) * 3:(y * self.width + x1) * 3]
            n += sum(1 for i in range(0, len(row), 3) if row[i:i + 3] == target)
        return n

    def save_png(self, path):
        raw = b"".join(b"\x00" + self.pixels[y * self.width * 3:(y + 1) * self.width * 3]
                       for y in range(self.height))

        def chunk(tag, data):
            body = tag + data
            return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))
        png = b"\x89PNG\r\n\x1a\n"
        png += chunk(b"IHDR", struct.pack(">IIBBBBB", self.width, self.height, 8, 2, 0, 0, 0))
        png += chunk(b"IDAT", zlib.compress(raw, 6))
        png += chunk(b"IEND", b"")
        with open(path, "wb") as f:
            f.write(png)


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    # P6\n<w> <h>\n<maxval>\n<pixels>
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
    if not m:
        raise QemuError("screendump is not a binary PPM")
    w, h, maxval = int(m.group(1)), int(m.group(2)), int(m.group(3))
    if maxval != 255:
        raise QemuError("unexpected PPM maxval")
    pixels = data[m.end():m.end() + w * h * 3]
    if len(pixels) != w * h * 3:
        raise QemuError("truncated PPM")
    return Image(w, h, pixels)
