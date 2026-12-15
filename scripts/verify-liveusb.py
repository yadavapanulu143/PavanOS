#!/usr/bin/env python3
"""Verify persistence when PavanOS is booted from the Live USB image.

The release USB image is copied to a disposable file.  The copy is booted
twice under OVMF through the same xHCI USB path as a real stick:

  1. the PavanFS partition is mounted as C:, a directory and a file are
     created, and CHKDSK reports a clean volume;
  2. the same copy is booted again and the file, its contents and the
     directory must still be there.

The original release image is never modified.  The internal ATA policy is
covered by verify-usb.py and verify-usb-image.py; this test is specifically
about persistence on the boot medium.

Usage: python3 scripts/verify-liveusb.py [build/pavanos-usb.img]
"""

from __future__ import annotations

import hashlib
import os
import shutil
import sys
import tempfile
import time

from qemu_harness import BUILD, QemuSession, report

OVMF_CODE = "/usr/share/OVMF/OVMF_CODE_4M.fd"
OVMF_VARS = "/usr/share/OVMF/OVMF_VARS_4M.fd"

PROMPT_ROOT = "C:\\>"
PERSIST_FILE = os.path.join(BUILD, "liveusb-persistence.img")
UEFI_BASE = [
    "-m", "256M", "-smp", "2", "-machine", "q35", "-k", "en-us",
    "-no-reboot", "-display", "none",
]


def digest(path: str) -> str:
    sha = hashlib.sha256()

    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            sha.update(chunk)

    return sha.hexdigest()


def run(session: QemuSession, command: str, expect: str | None = None,
        timeout: float = 40.0, delay: float = 0.06) -> str:
    start = len(session.serial_text())

    session.send_key_sequence(command, delay=delay)
    session.send_keys("ret", delay=0.2)

    deadline = time.time() + timeout
    while time.time() < deadline:
        text = session.serial_text()[start:]
        if expect is not None and expect in text:
            break
        if expect is None and text.rstrip().endswith(">"):
            break
        time.sleep(0.1)

    time.sleep(0.35)
    return session.serial_text()[start:]


def uefi_args(image: str, vars_path: str) -> tuple[str, ...]:
    return (
        "-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}",
        "-drive", f"if=pflash,format=raw,file={vars_path}",
        "-device", "qemu-xhci,id=xhci",
        "-drive", f"file={image},format=raw,if=none,id=stick",
        "-device", "usb-storage,bus=xhci.0,drive=stick",
    )


def main() -> int:
    image = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        BUILD, "pavanos-usb.img")

    if not os.path.exists(image):
        print(f"error: USB image not found: {image}")
        return 2

    if not os.path.exists(OVMF_CODE) or not os.path.exists(OVMF_VARS):
        print("error: OVMF firmware not found (install ovmf)")
        return 2

    os.makedirs(BUILD, exist_ok=True)
    shutil.copyfile(image, PERSIST_FILE)
    original_digest = digest(image)

    with tempfile.NamedTemporaryFile(suffix=".fd", delete=False) as handle:
        vars_path = handle.name

    with open(OVMF_VARS, "rb") as source, open(vars_path, "wb") as target:
        target.write(source.read())

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, bool(ok), detail))

    try:
        with QemuSession(PERSIST_FILE, name="liveusb1", cdrom=False,
                         base_args=UEFI_BASE,
                         extra_args=uefi_args(PERSIST_FILE, vars_path)) as session:
            boot = session.wait_for_serial(PROMPT_ROOT, timeout=120)
            check("live USB boot reaches the shell",
                  PROMPT_ROOT in boot, boot.strip()[-200:])
            check("live mode protects the internal disks",
                  "Storage: live USB mode" in boot,
                  next((l for l in boot.splitlines()
                        if l.startswith("Storage:")), ""))
            check("the USB PavanFS partition is C:",
                  "Filesystem: PavanFS on usb0p2" in boot,
                  next((l for l in boot.splitlines()
                        if l.startswith("Filesystem:")), ""))

            chunk = run(session, "dir", "Directory of C:")
            check("the live volume starts empty",
                  "0 File(s)" in chunk and "0 Dir(s)" in chunk,
                  chunk.strip()[-160:])

            chunk = run(session, "md livedir", PROMPT_ROOT)
            check("MD creates a directory on the live volume",
                  "denied" not in chunk and "read-only" not in chunk,
                  chunk.strip()[-120:])

            chunk = run(session, "echo live usb persistence > live.txt",
                        PROMPT_ROOT)
            check("ECHO writes a file to the live volume",
                  "denied" not in chunk and "read-only" not in chunk,
                  chunk.strip()[-120:])

            chunk = run(session, "type live.txt", "live usb persistence")
            check("TYPE reads the new file", "live usb persistence" in chunk,
                  chunk.strip()[-160:])

            chunk = run(session, "copy live.txt livedir\\saved.txt", "copied")
            check("COPY writes into the new directory",
                  "1 file(s) copied" in chunk, chunk.strip()[-160:])

            chunk = run(session, "chkdsk", "problems", timeout=60)
            check("CHKDSK reports a clean live volume",
                  "problems      : 0" in chunk and "clean" in chunk,
                  next((l for l in chunk.splitlines()
                        if "problems" in l), ""))

            chunk = run(session, "userinfo", "No user processes")
            check("no user process is left behind",
                  "No user processes." in chunk, chunk.strip()[-160:])

        with QemuSession(PERSIST_FILE, name="liveusb2", cdrom=False,
                         base_args=UEFI_BASE,
                         extra_args=uefi_args(PERSIST_FILE, vars_path)) as session:
            boot = session.wait_for_serial(PROMPT_ROOT, timeout=120)
            check("the second live USB boot mounts the same volume",
                  "Filesystem: PavanFS on usb0p2" in boot,
                  next((l for l in boot.splitlines()
                        if l.startswith("Filesystem:")), ""))

            chunk = run(session, "dir", "Directory of C:")
            check("the file and directory survive the reboot",
                  "LIVE.TXT" in chunk and "LIVEDIR" in chunk,
                  chunk.strip()[-200:])

            chunk = run(session, "type live.txt", "live usb persistence")
            check("the file contents survive the reboot",
                  "live usb persistence" in chunk, chunk.strip()[-160:])

            chunk = run(session, "type livedir\\saved.txt",
                        "live usb persistence")
            check("the nested copy survives the reboot",
                  "live usb persistence" in chunk, chunk.strip()[-160:])

            chunk = run(session, "chkdsk", "problems", timeout=60)
            check("the rebooted volume is still clean",
                  "problems      : 0" in chunk, chunk.strip()[-160:])
    finally:
        os.unlink(vars_path)

        if os.path.exists(PERSIST_FILE):
            os.unlink(PERSIST_FILE)

    check("the release image itself was not modified",
          digest(image) == original_digest, "sha256 unchanged")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
