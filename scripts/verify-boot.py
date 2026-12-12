#!/usr/bin/env python3
"""Boot a PavanOS ISO and verify the kernel banner on VGA and COM1.

Checks:
  1. COM1 log carries the Milestone 1 banner plus the interrupt/keyboard lines.
  2. The VGA text buffer at 0xB8000 carries the banner.
  3. A screen dump of the VGA console is written to build/vga.ppm (+ .png).
  4. The PS/2 keyboard controller (i8042) is present.

Usage: python3 scripts/verify-boot.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import struct
import sys
import zlib

from qemu_harness import BUILD, QemuSession, report

BANNER = [
    "PAVANOS",
    "Operating System successfully started!",
    "Kernel: Running",
    "Architecture: x86_64",
]
MILESTONE2 = ["Interrupts: enabled", "Keyboard: ready"]

VGA_BASE = 0xB8000
VGA_COLS, VGA_ROWS = 80, 25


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

    vga_dump = os.path.join(BUILD, "vga.bin")
    screenshot = os.path.join(BUILD, "vga.ppm")
    png = os.path.join(BUILD, "vga.png")
    for path in (vga_dump, screenshot, png):
        if os.path.exists(path):
            os.unlink(path)

    results: list[tuple[str, bool, str]] = []

    with QemuSession(iso, name="boot") as session:
        print("booting:", " ".join(session.command))
        serial = session.wait_for_serial(MILESTONE2[-1])

        serial_lines = [line.rstrip("\r") for line in serial.splitlines()]
        serial_ok = all(line in serial_lines for line in BANNER + MILESTONE2)
        results.append(("serial (COM1) banner", serial_ok,
                        " | ".join(serial_lines[:6])))

        mon = session.monitor
        mon.cmd(f"pmemsave 0x{VGA_BASE:x} {VGA_COLS * VGA_ROWS * 2} {os.path.basename(vga_dump)}")
        screendump = mon.cmd(f"screendump {screenshot}")
        qtree = mon.cmd("info qtree")

        vga_ok = False
        vga_detail = "vga dump missing"
        if os.path.exists(vga_dump):
            vga_lines = read_vga_text(vga_dump)
            vga_ok = vga_lines[: len(BANNER)] == BANNER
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

        if "error" in screendump.lower():
            print(f"note: screendump said: {screendump.strip()}")

    code = report(results)
    print("artifacts:", ", ".join(p for p in (vga_dump, png) if os.path.exists(p)))
    return code


if __name__ == "__main__":
    sys.exit(main())
