#!/usr/bin/env python3
"""Exercise PavanFS reliability, integrity diagnostics and safe unmount.

Four boots share one disposable 16 MiB image:

  1. blank image -> FORMAT, create files, CHKDSK, CHKDSK /F refusal, busy
     UNMOUNT while FHOLD has a descriptor, UNMOUNT/MOUNT and MEM stability;
  2. reboot -> persistence, CHKDSK, UNMOUNT/MOUNT;
  3. corrupt a file inode size -> CHKDSK reports the category, TYPE fails
     safely, the shell survives, FORMAT recovers;
  4. corrupt a directory entry -> CHKDSK reports it, DIR/TYPE stay safe,
     FORMAT recovers.

The read-only volume policy is covered by verify-disk (byte-identical image)
and verify-usb (Live USB freezes internal ATA disks).

Usage: python3 scripts/verify-storage.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, apply_backspaces, report

DISK = os.path.join(BUILD, "storage-test.img")
DISK_SIZE = 16 * 1024 * 1024
PROMPT_ROOT = "C:\\>"

INODE_TABLE_LBA = 10
INODE_SIZE = 64


def make_blank_disk() -> None:
    with open(DISK, "wb") as handle:
        handle.truncate(DISK_SIZE)


def corrupt_inode_size(ino: int, size: int) -> None:
    with open(DISK, "r+b") as handle:
        handle.seek(INODE_TABLE_LBA * 512 + ino * INODE_SIZE + 4)
        handle.write(size.to_bytes(4, "little"))


def corrupt_first_directory_entry() -> None:
    with open(DISK, "r+b") as handle:
        handle.seek(INODE_TABLE_LBA * 512 + 8)  # root inode blocks[0]
        root_block = int.from_bytes(handle.read(4), "little")
        handle.seek(root_block * 512)
        handle.write((127).to_bytes(4, "little"))


def boot(iso: str, name: str) -> QemuSession:
    options = f"file={DISK},format=raw,if=ide,index=0"
    return QemuSession(iso, name=name, extra_args=("-drive", options))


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


def wait_for(session: QemuSession, needle: str, timeout: float = 25.0) -> str:
    start = len(session.serial_text())
    deadline = time.time() + timeout
    while time.time() < deadline:
        text = session.serial_text()
        if needle in text[start:]:
            break
        time.sleep(0.1)
    time.sleep(0.2)
    return session.serial_text()[start:]


def format_volume(session: QemuSession) -> str:
    chunk = run(session, "format c:", "Proceed with Format")
    session.send_key_sequence("y", delay=0.2)
    session.wait_for_serial("Format complete", timeout=30)
    time.sleep(0.4)
    return chunk + session.serial_text()


def free_pages(mem_output: str) -> int | None:
    match = re.search(r"free\s+(\d+) pages", mem_output)
    return int(match.group(1)) if match else None


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, bool(ok), detail))

    os.makedirs(BUILD, exist_ok=True)
    make_blank_disk()

    # ---------------------------------------------------------------- boot 1
    with boot(iso, "storage1") as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        serial = session.serial_text()
        check("ATA disk is detected", "Disk: ATA PIO" in serial,
              next((l for l in serial.splitlines() if l.startswith("Disk:")), ""))
        check("blank image is unformatted", "not formatted" in serial,
              next((l for l in serial.splitlines() if "Filesystem:" in l), ""))

        format_volume(session)
        chunk = run(session, "dir", "Directory of C:")
        check("FORMAT creates an empty PavanFS volume",
              "0 File(s)" in chunk and "0 Dir(s)" in chunk,
              next((l for l in apply_backspaces(chunk) if "File(s)" in l), ""))

        run(session, "echo storage data > keep.txt", PROMPT_ROOT)
        run(session, "md docs", PROMPT_ROOT)
        run(session, "echo nested > docs" + chr(92) + "nested.txt", PROMPT_ROOT)
        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("CHKDSK reports a clean volume",
              "problems      : 0" in chunk and "clean" in chunk,
              next((l for l in apply_backspaces(chunk) if "problems" in l), ""))

        chunk = run(session, "chkdsk /f", "read-only")
        check("CHKDSK /F refuses to pretend it repaired the volume",
              "automatic repair is not supported" in chunk,
              next((l for l in apply_backspaces(chunk) if "repair" in l), ""))

        # FHOLD keeps one file open for three seconds; UNMOUNT must refuse.
        run(session, "run fhold", "FHOLD: holding")
        chunk = run(session, "unmount", "busy", timeout=10)
        check("UNMOUNT refuses while a user descriptor is open",
              "busy" in chunk and "open file" in chunk,
              next((l for l in apply_backspaces(chunk) if "busy" in l), ""))
        wait_for(session, "FHOLD exited with status 0", timeout=20)
        chunk = run(session, "unmount", "unmounted")
        check("UNMOUNT releases a quiet volume", "unmounted" in chunk,
              next((l for l in apply_backspaces(chunk) if "unmounted" in l), ""))
        chunk = run(session, "dir", "not formatted")
        check("an unmounted volume reports not formatted",
              "Drive C: is not formatted" in chunk, "safe error")

        chunk = run(session, "mount 0", "mounted as C:")
        check("MOUNT reattaches the selected volume", "mounted as C:" in chunk,
              next((l for l in apply_backspaces(chunk) if "mounted" in l), ""))
        chunk = run(session, "type keep.txt", "storage data")
        check("MOUNT preserves the files", "storage data" in chunk, "keep.txt")

        chunk = run(session, "mem", "free")
        before = free_pages(chunk)
        for _ in range(3):
            run(session, "mount 0", "mounted as C:")
        chunk = run(session, "mem", "free")
        after = free_pages(chunk)
        check("repeated MOUNT does not leak physical pages",
              before is not None and before == after,
              f"free pages {before} -> {after}")

        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("volume is consistent after the mount cycle",
              "problems      : 0" in chunk, "clean")

    # ---------------------------------------------------------------- boot 2
    with boot(iso, "storage2") as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        serial = session.serial_text()
        check("reboot mounts the existing volume",
              "Filesystem: PavanFS" in serial and "not formatted" not in serial,
              next((l for l in serial.splitlines() if "Filesystem:" in l), ""))

        chunk = run(session, "type keep.txt", "storage data")
        check("files survive a reboot", "storage data" in chunk, "keep.txt")
        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("persisted volume passes CHKDSK",
              "problems      : 0" in chunk, "clean")

        run(session, "unmount", "unmounted")
        run(session, "mount 0", "mounted as C:")
        chunk = run(session, "type keep.txt", "storage data")
        check("UNMOUNT and MOUNT keep the data intact",
              "storage data" in chunk, "keep.txt")

    # ---------------------------------------------------------------- boot 3
    corrupt_inode_size(1, 0xFFFFFFFF)

    with boot(iso, "storage3") as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("CHKDSK reports an impossible inode size",
              "problems      : 0" not in chunk and
              ("bad sizes" in chunk or "inode table" in chunk),
              next((l for l in apply_backspaces(chunk) if "problems" in l), ""))
        chunk = run(session, "type keep.txt", "I/O error")
        check("TYPE fails safely on a corrupt inode",
              "I/O error" in chunk, "shell survived")
        chunk = run(session, "dir", "Directory of C:")
        check("DIR remains usable on a corrupt inode",
              "KEEP.TXT" in chunk, "listing survives")

        format_volume(session)
        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("FORMAT recovers an inode-corrupt volume",
              "problems      : 0" in chunk, "clean")
        chunk = run(session, "echo recovery > keep.txt", PROMPT_ROOT)
        check("recovered volume accepts files", "cannot" not in chunk,
              "keep.txt created")

    # ---------------------------------------------------------------- boot 4
    corrupt_first_directory_entry()

    with boot(iso, "storage4") as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("CHKDSK reports a corrupt directory entry",
              "problems      : 0" not in chunk and "directories" in chunk,
              next((l for l in apply_backspaces(chunk) if "problems" in l), ""))
        chunk = run(session, "dir", "Directory of C:")
        check("DIR survives a corrupt directory entry",
              "KEEP.TXT" not in chunk or "File(s)" in chunk, "no crash")
        chunk = run(session, "type keep.txt", "cannot find")
        check("TYPE rejects a directory entry with a bad inode",
              "cannot find" in chunk, "safe error")

        format_volume(session)
        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("FORMAT recovers a directory-corrupt volume",
              "problems      : 0" in chunk, "clean")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
