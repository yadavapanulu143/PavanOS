#!/usr/bin/env python3
"""Boot a PavanOS ISO in QEMU and verify the kernel output on VGA and COM1.

Checks performed:
  1. COM1 (serial) log contains the expected banner.
  2. VGA text buffer at 0xB8000 contains the expected banner (pmemsave).
  3. A screen dump of the VGA console is written to build/vga.ppm (+ .png).
  4. The PS/2 keyboard controller (i8042) is present in the machine.

Usage: python3 scripts/verify-boot.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import socket
import struct
import subprocess
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "build")

EXPECTED = [
    "PAVANOS",
    "Operating System successfully started!",
    "Kernel: Running",
    "Architecture: x86_64",
]

VGA_BASE = 0xB8000
VGA_COLS, VGA_ROWS = 80, 25


class Monitor:
    """Tiny QEMU monitor client over a UNIX socket."""

    def __init__(self, path: str, timeout: float = 30.0):
        deadline = time.time() + timeout
        while True:
            try:
                self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self.sock.connect(path)
                break
            except (FileNotFoundError, ConnectionRefusedError):
                if time.time() > deadline:
                    raise RuntimeError(f"monitor socket {path} never appeared")
                time.sleep(0.2)
        self.sock.settimeout(10.0)
        self._buffer = b""
        self._read_until_prompt()

    def _read_until_prompt(self) -> str:
        while b"(qemu)" not in self._buffer:
            chunk = self.sock.recv(65536)
            if not chunk:
                break
            self._buffer += chunk
        out, self._buffer = self._buffer, b""
        return out.decode(errors="replace")

    def cmd(self, line: str) -> str:
        self.sock.sendall((line + "\n").encode())
        return self._read_until_prompt()

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


def ppm_to_png(ppm_path: str, png_path: str) -> None:
    with open(ppm_path, "rb") as handle:
        data = handle.read()

    match = re.match(rb"P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
    if not match:
        raise ValueError("unexpected PPM header")

    width, height = int(match.group(1)), int(match.group(2))
    pixels = data[match.end():]
    stride = width * 3
    raw = b"".join(b"\x00" + pixels[y * stride:(y + 1) * stride] for y in range(height))

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (struct.pack(">I", len(payload)) + tag + payload
                + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    with open(png_path, "wb") as handle:
        handle.write(b"\x89PNG\r\n\x1a\n")
        handle.write(chunk(b"IHDR", ihdr))
        handle.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        handle.write(chunk(b"IEND", b""))


def read_vga_text(path: str) -> list[str]:
    with open(path, "rb") as handle:
        raw = handle.read(VGA_COLS * VGA_ROWS * 2)

    lines = []
    for row in range(VGA_ROWS):
        chars = [chr(raw[(row * VGA_COLS + col) * 2]) for col in range(VGA_COLS)]
        lines.append("".join(chars).rstrip())
    return lines


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    os.makedirs(BUILD, exist_ok=True)
    serial_log = os.path.join(BUILD, "serial.log")
    vga_dump = os.path.join(BUILD, "vga.bin")
    screenshot = os.path.join(BUILD, "vga.ppm")
    png = os.path.join(BUILD, "vga.png")
    sock_path = os.path.join(BUILD, "qemu-monitor.sock")

    for path in (serial_log, vga_dump, screenshot, png, sock_path):
        if os.path.exists(path):
            os.unlink(path)

    qemu = [
        "qemu-system-x86_64",
        "-cdrom", iso,
        "-m", "256M",
        "-smp", "2",
        "-machine", "pc",
        "-vga", "std",
        "-k", "en-us",
        "-no-reboot",
        "-display", "none",
        "-serial", f"file:{serial_log}",
        "-monitor", f"unix:{sock_path},server,nowait",
    ]

    print("booting:", " ".join(qemu))
    # The monitor's pmemsave parses its filename as an expression, so run QEMU
    # inside build/ and pass a bare filename to that command.
    proc = subprocess.Popen(qemu, cwd=BUILD, stdout=subprocess.DEVNULL,
                            stderr=subprocess.STDOUT)

    results: list[tuple[str, bool, str]] = []

    try:
        deadline = time.time() + 45
        serial_text = ""
        while time.time() < deadline:
            if os.path.exists(serial_log):
                with open(serial_log, "r", errors="replace") as handle:
                    serial_text = handle.read()
                if EXPECTED[-1] in serial_text:
                    break
            if proc.poll() is not None:
                break
            time.sleep(0.3)

        mon = Monitor(sock_path)
        mon.cmd(f"pmemsave 0x{VGA_BASE:x} {VGA_COLS * VGA_ROWS * 2} {os.path.basename(vga_dump)}")
        screendump = mon.cmd(f"screendump {screenshot}")
        qtree = mon.cmd("info qtree")
        mon.cmd("quit")
        mon.close()

        serial_lines = [line.rstrip("\r") for line in serial_text.splitlines()]
        serial_ok = all(line in serial_lines for line in EXPECTED)
        results.append(("serial (COM1) banner", serial_ok,
                        " | ".join(serial_lines[:4])))

        vga_ok = False
        vga_detail = "vga dump missing"
        if os.path.exists(vga_dump):
            vga_lines = read_vga_text(vga_dump)
            vga_ok = vga_lines[: len(EXPECTED)] == EXPECTED
            vga_detail = " | ".join(vga_lines[:4])
        results.append(("VGA text buffer banner", vga_ok, vga_detail))

        shot_ok = os.path.exists(screenshot) and os.path.getsize(screenshot) > 1024
        detail = "not produced"
        if shot_ok:
            try:
                ppm_to_png(screenshot, png)
                detail = f"{png} ({os.path.getsize(png)} bytes)"
            except (ValueError, OSError) as exc:
                detail = f"ppm written, png failed: {exc}"
        results.append(("VGA screenshot (screendump)", shot_ok, detail))

        kbd_ok = "i8042" in qtree
        results.append(("PS/2 keyboard controller (i8042)", kbd_ok,
                        "present" if kbd_ok else "not found in qtree"))

        if "error" in screendump.lower() or "not found" in screendump.lower():
            print(f"note: screendump said: {screendump.strip()}")
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()

    print()
    failed = 0
    for name, ok, detail in results:
        status = "PASS" if ok else "FAIL"
        if not ok:
            failed += 1
        print(f"[{status}] {name}")
        if detail:
            print(f"       {detail}")

    print()
    print("artifacts:", ", ".join(p for p in (serial_log, vga_dump, png) if os.path.exists(p)))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
