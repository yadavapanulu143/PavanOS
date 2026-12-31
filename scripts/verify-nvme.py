#!/usr/bin/env python3
"""Exercise the NVMe driver against a disposable QEMU namespace.

Two boots use one PavanFS-formatted image attached as an NVMe namespace:

  1. the namespace is discovered, mounted read-only as C: and read (DIR,
     TYPE, CHKDSK); every write is refused and the image is byte-identical
     afterwards;
  2. a blank namespace is reported as unformatted and stays unmountable,
     so an internal disk is never prepared behind the user's back.

The script never touches a physical disk: the namespace is a file under
build/.

Usage: python3 scripts/verify-nvme.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import hashlib
import os
import subprocess
import sys
import time

from qemu_harness import BUILD, QemuSession, apply_backspaces, report

IMAGE = os.path.join(BUILD, "nvme-test.img")
BLANK = os.path.join(BUILD, "nvme-blank.img")
SAMPLE = os.path.join(BUILD, "nvme-sample.txt")
SECTORS = 32768
PROMPT = "C:\\>"


def sha256(path: str) -> str:
    digest = hashlib.sha256()

    with open(path, "rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            digest.update(block)

    return digest.hexdigest()


def make_image(path: str, sectors: int, files: list[str]) -> None:
    with open(path, "wb") as handle:
        handle.truncate(sectors * 512)

    if files:
        subprocess.run(
            [sys.executable, os.path.join("scripts", "mkfs_pfs.py"), path,
             str(sectors), *files],
            check=True, stdout=subprocess.DEVNULL,
        )


def boot(iso: str, name: str, image: str) -> QemuSession:
    options = f"file={image},format=raw,if=none,id=nvme0"

    return QemuSession(
        iso, name=name,
        extra_args=("-drive", options,
                    "-device", "nvme,serial=PAVANOSNVME,drive=nvme0"),
    )


def run(session: QemuSession, command: str, expect: str | None = None,
        timeout: float = 25.0, delay: float = 0.06) -> str:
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


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    os.makedirs(BUILD, exist_ok=True)
    with open(SAMPLE, "w", encoding="ascii") as handle:
        handle.write("hello from nvme\n")

    make_image(IMAGE, SECTORS, [f"NVME.TXT={SAMPLE}"])
    make_image(BLANK, SECTORS, [])

    before = sha256(IMAGE)
    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, bool(ok), detail))

    # ------------------------------------------------------ formatted volume
    with boot(iso, "nvme-read", IMAGE) as session:
        serial = session.wait_for_serial(PROMPT, timeout=90)
        boot_line = next((l for l in serial.splitlines()
                          if l.startswith("Disk: NVMe")), "")

        check("the NVMe controller is brought up",
              "read-only" in boot_line and "QEMU NVMe" in boot_line, boot_line)

        chunk = run(session, "nvme", "Reads")
        lines = apply_backspaces(chunk)
        text = chr(10).join(lines)

        check("NVME shows the controller identity",
              "Model" in text and "Serial" in text and "PAVANOSNVME" in text,
              next((l for l in lines if "Model" in l), ""))
        check("NVME shows the namespace geometry",
              f"{SECTORS} blocks" in text and "512 bytes" in text,
              next((l for l in lines if "Namespace" in l), ""))
        check("NVME reports the read-only access policy",
              "read-only" in text, next((l for l in lines if "Access" in l), ""))

        chunk = run(session, "mount", "MOUNT <n>")
        check("MOUNT lists the namespace as an NVMe volume",
              "nvme0" in chunk and "nvme/ro" in chunk,
              next((l for l in chunk.splitlines() if "nvme0" in l), ""))

        chunk = run(session, "mount 0", PROMPT)
        check("the namespace mounts read-only as C:",
              "nvme0 mounted as C:" in chunk,
              next((l for l in apply_backspaces(chunk)
                    if "mounted" in l), ""))

        chunk = run(session, "dir", "File(s)")
        check("DIR reads the directory of the namespace",
              "NVME.TXT" in chunk, next((l for l in chunk.splitlines()
                                        if "NVME.TXT" in l), ""))

        chunk = run(session, "type nvme.txt", "hello from nvme")
        check("TYPE reads file data from the namespace",
              "hello from nvme" in chunk, "file content")

        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("CHKDSK validates the namespace",
              "problems      : 0" in chunk, "clean")

        chunk = run(session, "copy nvme.txt copy.txt", "read-only")
        check("COPY is refused on a read-only namespace",
              "read-only" in chunk, "write refused")

        chunk = run(session, "del nvme.txt", "read-only")
        check("DEL is refused on a read-only namespace",
              "read-only" in chunk, "delete refused")

        chunk = run(session, "format c:", "read-only")
        check("FORMAT is refused on a read-only namespace",
              "read-only" in chunk and "Proceed with Format" not in chunk,
              "format refused")

        chunk = run(session, "nvme", "Reads")
        check("the driver counted the reads", "Reads           0," not in chunk,
              next((l for l in apply_backspaces(chunk)
                    if "Reads" in l), ""))

    check("the namespace image is byte-identical after the run",
          sha256(IMAGE) == before, "sha256 unchanged")

    # ---------------------------------------------------------- blank volume
    with boot(iso, "nvme-blank", BLANK) as session:
        serial = session.wait_for_serial(PROMPT, timeout=90)

        check("a blank namespace is still reported",
              "Disk: NVMe" in serial,
              next((l for l in serial.splitlines() if l.startswith("Disk:")), ""))

        chunk = run(session, "mount", "MOUNT <n>")
        check("MOUNT marks the blank namespace as unformatted",
              "nvme0" in chunk and "not formatted" in chunk,
              next((l for l in chunk.splitlines() if "nvme0" in l), ""))

        chunk = run(session, "mount 0", PROMPT)
        check("a blank namespace is not mounted",
              "read-only" in chunk and "mounted as C:" not in chunk,
              next((l for l in apply_backspaces(chunk)
                    if "nvme0" in l), ""))

        chunk = run(session, "format c:", PROMPT)
        check("FORMAT cannot prepare the internal namespace",
              "read-only" in chunk or "nothing to format" in chunk or "no such" in chunk,
              "internal disk untouched")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
