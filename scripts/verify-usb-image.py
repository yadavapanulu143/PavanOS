#!/usr/bin/env python3
"""Verify that the PavanOS USB image boots on BIOS and on UEFI.

Both runs use the same raw image: on BIOS it is attached as an IDE disk, on
UEFI it is a USB stick behind an xHCI controller, so the live-USB code path
(internal disks read-only, PFS mounted from the stick) is exercised too.

    python3 scripts/verify-usb-image.py build/pavanos-usb.img
"""

from __future__ import annotations

import os
import socket
import subprocess
import sys
import tempfile
import time

OVMF_CODE = "/usr/share/OVMF/OVMF_CODE_4M.fd"
OVMF_VARS = "/usr/share/OVMF/OVMF_VARS_4M.fd"

QEMU_COMMON = [
    "-m", "256M", "-smp", "2", "-k", "en-us", "-no-reboot",
    "-display", "none",
]


class Failure(Exception):
    pass


def run_qemu(args: list[str], serial_path: str, duration: float) -> str:
    log = open(serial_path, "w")

    process = subprocess.Popen(
        ["qemu-system-x86_64", *args, "-serial", "file:" + serial_path],
        stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT,
    )

    try:
        deadline = time.time() + duration

        while time.time() < deadline:
            if process.poll() is not None:
                break
            time.sleep(0.5)
    finally:
        process.terminate()

        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()

        log.close()

    with open(serial_path) as handle:
        return handle.read()


def expect(text: str, needle: str, label: str) -> None:
    if needle not in text:
        raise Failure(f"{label}: expected {needle!r}")


def bios_boot(image: str) -> str:
    text = run_qemu(
        [*QEMU_COMMON,
         "-drive", f"file={image},format=raw,if=ide,index=0"],
        "/tmp/pavanos-usb-bios.log", 25.0,
    )

    expect(text, "Boot: BIOS firmware, Multiboot 1", "BIOS")
    expect(text, "Screen: vga text", "BIOS")
    expect(text, "Filesystem: PavanFS on ata0p2", "BIOS")
    expect(text, "C:\\>", "BIOS")
    return text


def uefi_boot(image: str) -> str:
    with tempfile.NamedTemporaryFile(suffix=".fd", delete=False) as handle:
        vars_path = handle.name

    with open(OVMF_VARS, "rb") as source, open(vars_path, "wb") as target:
        target.write(source.read())

    try:
        text = run_qemu(
            [*QEMU_COMMON, "-machine", "q35",
             "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
             "-drive", f"if=pflash,format=raw,file={vars_path}",
             "-device", "qemu-xhci,id=xhci",
             "-drive", f"file={image},format=raw,if=none,id=stick",
             "-device", "usb-storage,bus=xhci.0,drive=stick"],
            "/tmp/pavanos-usb-uefi.log", 35.0,
        )
    finally:
        os.unlink(vars_path)

    expect(text, "Boot: UEFI firmware, Multiboot 2", "UEFI")
    expect(text, "Screen: framebuffer", "UEFI")
    expect(text, "USB: xHCI", "UEFI")
    expect(text, "Storage: live USB mode", "UEFI")
    expect(text, "Filesystem: PavanFS on usb0p2", "UEFI")
    expect(text, "C:\\>", "UEFI")

    if "no console will be available" in text:
        raise Failure("UEFI: GRUB reported no console for the OS")

    return text


def framebuffer_renders(image: str) -> int:
    """Boot UEFI again and count lit pixels on the firmware framebuffer."""
    with tempfile.NamedTemporaryFile(suffix=".fd", delete=False) as handle:
        vars_path = handle.name

    with open(OVMF_VARS, "rb") as source, open(vars_path, "wb") as target:
        target.write(source.read())

    socket_path = "/tmp/pavanos-usb-monitor.sock"
    dump_path = "/tmp/pavanos-usb-screen.ppm"

    if os.path.exists(socket_path):
        os.unlink(socket_path)

    process = subprocess.Popen(
        ["qemu-system-x86_64", *QEMU_COMMON, "-machine", "q35",
         "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
         "-drive", f"if=pflash,format=raw,file={vars_path}",
         "-device", "qemu-xhci,id=xhci",
         "-drive", f"file={image},format=raw,if=none,id=stick",
         "-device", "usb-storage,bus=xhci.0,drive=stick",
         "-serial", "file:/tmp/pavanos-usb-fb.log",
         "-monitor", f"unix:{socket_path},server,nowait"],
        stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT,
    )

    try:
        time.sleep(28.0)
        monitor = socket.socket(socket.AF_UNIX)
        monitor.connect(socket_path)
        monitor.sendall(f"screendump {dump_path}\n".encode())
        time.sleep(2.0)
        monitor.close()
    finally:
        process.terminate()

        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()

        os.unlink(vars_path)

    with open(dump_path, "rb") as handle:
        data = handle.read()

    header = data.split(b"\n", 3)
    width, height = map(int, header[1].split())
    pixels = header[3]
    lit = sum(1 for i in range(0, len(pixels), 3)
              if pixels[i] or pixels[i + 1] or pixels[i + 2])

    if lit < 500:
        raise Failure(f"UEFI: framebuffer looks blank ({lit} lit pixels)")

    return lit


def main() -> int:
    image = sys.argv[1] if len(sys.argv) > 1 else "build/pavanos-usb.img"

    if not os.path.exists(image):
        raise SystemExit(f"image not found: {image} (run make usb-image)")

    if not os.path.exists(OVMF_CODE):
        raise SystemExit(f"OVMF not found: {OVMF_CODE} (install ovmf)")

    try:
        bios_boot(image)
        print("BIOS boot: PASS")

        uefi_boot(image)
        print("UEFI boot: PASS")

        lit = framebuffer_renders(image)
        print(f"UEFI framebuffer console: PASS ({lit} lit pixels)")
    except Failure as failure:
        print(f"FAIL: {failure}")
        return 1

    return 0


if __name__ == "__main__":
    sys.exit(main())
