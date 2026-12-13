#!/usr/bin/env python3
"""Boot PavanOS with an emulated xHCI controller and a USB stick.

Boots share one raw image:

  1. blank stick: the controller is detected, the device is enumerated, the
     volume is listed, FORMAT prepares it and the file system is exercised;
  2. same stick: the volume is mounted automatically as C: and everything
     written in boot 1 must still be there;
  3. ATA disk and USB stick together: MOUNT switches drive C: between them;
  4. no USB device: the kernel reports an empty bus and keeps running.

Usage: python3 scripts/verify-usb.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import hashlib
import os
import sys
import time

from qemu_harness import BUILD, QemuSession, apply_backspaces, report

STICK = os.path.join(BUILD, "usb-test.img")
DISK = os.path.join(BUILD, "usb-ata-test.img")
IMAGE_SIZE = 16 * 1024 * 1024
PROMPT_ROOT = "C:\\>"

USB_ARGS = (
    "-device", "qemu-xhci,id=xhci",
    "-device", "usb-storage,bus=xhci.0,drive=stick",
    "-drive", f"file={STICK},format=raw,if=none,id=stick",
)


def make_blank(path: str) -> None:
    with open(path, "wb") as handle:
        handle.truncate(IMAGE_SIZE)


def digest_blank(path: str) -> str:
    """sha256 of the same-size image filled with zeros."""
    sha = hashlib.sha256()
    size = os.path.getsize(path)

    for _ in range(size // (1 << 20)):
        sha.update(b"\0" * (1 << 20))

    return sha.hexdigest()


def digest(path: str) -> str:
    sha = hashlib.sha256()

    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            sha.update(chunk)

    return sha.hexdigest()


def run(session: QemuSession, command: str, expect: str | None = None,
        timeout: float = 25.0, delay: float = 0.06) -> str:
    start = len(session.serial_text())

    session.send_key_sequence(command, delay=delay)
    session.send_keys("ret", delay=0.2)

    deadline = time.time() + timeout
    while time.time() < deadline:
        text = session.serial_text()
        if expect is not None and expect in text[start:]:
            break
        if expect is None and text[start:].rstrip().endswith(">"):
            break
        time.sleep(0.1)

    time.sleep(0.35)
    return session.serial_text()[start:]


def lines_of(chunk: str) -> str:
    return "\n".join(apply_backspaces(chunk))


def boot_line(serial: str, prefix: str) -> str:
    """Last boot line starting with prefix (earlier ones may be stale)."""
    found = ""

    for line in serial.splitlines():
        if line.startswith(prefix):
            found = line

    return found


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")

    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, bool(ok), detail))

    os.makedirs(BUILD, exist_ok=True)
    make_blank(STICK)
    make_blank(DISK)

    # ---------------------------------------------------------------- boot 1
    with QemuSession(iso, name="usb1", extra_args=USB_ARGS) as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=90)
        serial = session.serial_text()

        check("xHCI controller is detected", "USB: xHCI" in serial,
              next((l for l in serial.splitlines() if l.startswith("USB: xHCI")), ""))
        check("USB device is enumerated", "USB: 1 device" in serial,
              next((l for l in serial.splitlines() if l.startswith("USB: 1")), ""))
        check("mass storage volume is registered",
              "USB: QEMU" in serial and "sectors" in serial,
              next((l for l in serial.splitlines() if l.startswith("USB: QEMU")), ""))
        check("blank stick is reported as unformatted",
              "not formatted" in serial, boot_line(serial, "Filesystem:"))

        chunk = run(session, "usb", "Volumes:")
        check("USB lists the controller", "xHCI 1.0" in chunk and "polled" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "xHCI" in l), ""))
        check("USB lists the device", "mass storage" in chunk and "QEMU" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "storage" in l), ""))
        check("USB lists the volume", "usb0" in chunk and "16 MiB" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "usb0" in l), ""))

        chunk = run(session, "usbinfo 0", "Controller registers")
        check("USBINFO shows the descriptors",
              "Vendor          46f4" in chunk and "Product         0001" in chunk,
              "VID 46f4 / PID 0001")
        check("USBINFO shows the bulk endpoints",
              "Bulk IN" in chunk and "Bulk OUT" in chunk, "two bulk endpoints")
        check("USBINFO shows the storage capacity",
              "32768 sectors of 512 bytes" in chunk, "16 MiB capacity")
        check("USBINFO dumps controller registers",
              "USBCMD" in chunk and "PORT1" in chunk, "register dump")

        chunk = run(session, "format c:", "Proceed with Format")
        check("FORMAT asks before destroying the volume",
              "WARNING" in chunk and "(Y/N)" in chunk, "WARNING ... (Y/N)?")

        start = len(session.serial_text())
        session.send_key_sequence("y", delay=0.2)
        session.wait_for_serial("Format complete", timeout=40)
        time.sleep(0.4)
        chunk = session.serial_text()[start:]
        check("FORMAT prepares the USB volume", "Format complete" in chunk,
              next((l for l in chunk.splitlines() if "KiB" in l), ""))

        with open(STICK, "rb") as handle:
            magic = handle.read(8)
        check("PavanFS superblock reaches the stick", magic == b"PAVANFS1",
              magic.decode(errors="replace"))

        chunk = run(session, "dir", "Directory of C:")
        check("formatted USB volume starts empty",
              "0 File(s)" in chunk and "0 Dir(s)" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "File(s)" in l), ""))

        chunk = run(session, "md docs", PROMPT_ROOT)
        check("MD creates a directory on the stick", "denied" not in chunk, "no error")

        chunk = run(session, "echo usb stick data > note.txt", PROMPT_ROOT)
        check("ECHO writes a file to the stick", "denied" not in chunk,
              "echo usb stick data > note.txt")

        chunk = run(session, "type note.txt", "usb stick data")
        check("TYPE reads the file back", "usb stick data" in chunk, "usb stick data")

        chunk = run(session, "copy note.txt docs" + chr(92) + "copy.txt", "copied")
        check("COPY writes into a subdirectory", "1 file(s) copied" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "copied" in l), ""))

        chunk = run(session, "chkdsk", "problems", timeout=40)
        check("CHKDSK reports a clean USB volume",
              "problems      : 0" in chunk and "clean" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "problems" in l), ""))

    # ---------------------------------------------------------------- boot 2
    before = digest(STICK)

    with QemuSession(iso, name="usb2", extra_args=USB_ARGS) as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=90)
        serial = session.serial_text()

        check("reboot mounts the USB volume as C:",
              "Filesystem: PavanFS on usb0" in serial,
              boot_line(serial, "Filesystem:"))

        chunk = run(session, "dir", "Directory of C:")
        check("files survive a reboot",
              "NOTE.TXT" in chunk and "DOCS" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "NOTE" in l), ""))

        chunk = run(session, "type note.txt", "usb stick data")
        check("file contents survive a reboot", "usb stick data" in chunk,
              "usb stick data")

        chunk = run(session, "type docs" + chr(92) + "copy.txt", "usb stick data")
        check("nested file survives a reboot", "usb stick data" in chunk,
              "docs\\copy.txt")

        chunk = run(session, "usb", "Volumes:")
        check("USB reports the formatted volume",
              "PavanFS" in chunk and "not formatted" not in chunk,
              next((l for l in lines_of(chunk).splitlines() if "usb0" in l), ""))

    check("a read-only session leaves the stick untouched",
          digest(STICK) == before, "sha256 unchanged")

    # ---------------------------------------------------------------- boot 3
    with QemuSession(iso, name="usb3",
                     extra_args=USB_ARGS + ("-drive", f"file={DISK},format=raw,if=ide,index=0")) as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=90)
        serial = session.serial_text()

        check("ATA disk and USB stick coexist",
              "Disk: ATA PIO" in serial and "USB: 1 device" in serial,
              "two storage paths")

        chunk = run(session, "mount", "Volumes:")
        check("MOUNT lists both volumes",
              "ata0" in chunk and "usb0" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "ata0" in l), ""))

        chunk = run(session, "dir", "Directory of C:")
        check("the formatted USB stick owns drive C: at boot",
              "NOTE.TXT" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "NOTE" in l), ""))

        chunk = run(session, "mount 0", "read-only")
        check("live mode refuses the internal ATA disk",
              "ata0 is read-only" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "read-only" in l), ""))

        chunk = run(session, "echo stick side > side.txt", PROMPT_ROOT)
        check("writes still land on the stick",
              "denied" not in chunk and "read-only" not in chunk,
              "side.txt written")

        chunk = run(session, "type side.txt", "stick side")
        check("the stick keeps drive C: after the refusal",
              "stick side" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "stick side" in l), ""))

        chunk = run(session, "mount 1", "mounted as C:")
        check("MOUNT re-selects the USB volume",
              "usb0 mounted as C:" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "mounted" in l), ""))

        chunk = run(session, "dir", "Directory of C:")
        check("the USB volume shows its own files",
              "NOTE.TXT" in chunk and "SIDE.TXT" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "NOTE" in l),
                   chunk.strip().splitlines()[-1] if chunk.strip() else ""))

    check("the internal ATA disk was never written",
          digest(DISK) == digest_blank(DISK), "16 MiB of zeros")

    # ---------------------------------------------------------------- boot 4
    with QemuSession(iso, name="usb4",
                     extra_args=("-device", "qemu-xhci,id=xhci")) as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=90)
        serial = session.serial_text()

        check("empty xHCI controller is reported",
              "USB: 0 devices" in serial,
              next((l for l in serial.splitlines() if l.startswith("USB: 0")), ""))

        chunk = run(session, "usb", "No USB devices")
        check("USB command survives an empty bus", "No USB devices attached." in chunk,
              "No USB devices attached.")

        chunk = run(session, "dir", "Directory of C:")
        check("shell keeps working without USB storage",
              "Directory of C:" in chunk, "memfs fallback")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
