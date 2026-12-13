#!/usr/bin/env python3
"""Boot PavanOS with an emulated ATA disk and exercise the persistent file system.

Three boots share one raw image:

  1. blank image: the kernel must report an unformatted drive, FORMAT must
     prepare it, then files, directories and the shell commands are exercised;
  2. same image: everything created in boot 1 must still be there, and a
     read-only session must not modify the image;
  3. corrupted image: a garbage superblock must be detected and reported, and
     FORMAT must recover the volume.

Usage: python3 scripts/verify-disk.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import hashlib
import os
import sys
import time

from qemu_harness import BUILD, QemuSession, apply_backspaces, report

DISK = os.path.join(BUILD, "disk-test.img")
DISK_SIZE = 16 * 1024 * 1024
PROMPT_ROOT = "C:\\>"


def make_blank_disk() -> None:
    with open(DISK, "wb") as handle:
        handle.truncate(DISK_SIZE)


def corrupt_superblock() -> None:
    with open(DISK, "r+b") as handle:
        handle.seek(0)
        handle.write(b"\xff" * 512)


def disk_digest() -> str:
    digest = hashlib.sha256()
    with open(DISK, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def run(session: QemuSession, command: str, expect: str | None = None,
        timeout: float = 20.0, delay: float = 0.06) -> str:
    """Type a command, press Enter and return the serial output it produced."""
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


def lines_of(chunk: str) -> list[str]:
    return apply_backspaces(chunk)


def boot(iso: str, name: str) -> QemuSession:
    return QemuSession(iso, name=name,
                       extra_args=("-drive", f"file={DISK},format=raw,if=ide,index=0"))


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
    with boot(iso, "disk1") as session:
        print("booting:", " ".join(session.command))
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        serial = session.serial_text()

        check("kernel detects the ATA disk", "Disk: ATA PIO" in serial,
              next((l for l in serial.splitlines() if l.startswith("Disk:")), ""))
        check("kernel reports an unformatted volume",
              "not formatted" in serial,
              next((l for l in serial.splitlines() if "Filesystem:" in l), ""))

        chunk = run(session, "dir", "not formatted")
        check("DIR refuses an unformatted drive",
              "Drive C: is not formatted" in chunk,
              next((l for l in lines_of(chunk) if "formatted" in l), ""))

        chunk = run(session, "format c:", "Proceed with Format")
        check("FORMAT asks for confirmation", "WARNING" in chunk and "(Y/N)" in chunk,
              "WARNING ... Proceed with Format (Y/N)?")

        start = len(session.serial_text())
        session.send_key_sequence("y", delay=0.2)
        session.wait_for_serial("Format complete", timeout=30)
        time.sleep(0.4)
        chunk = session.serial_text()[start:]
        check("FORMAT prepares the volume", "Format complete" in chunk,
              next((l for l in chunk.splitlines() if "KiB" in l), ""))

        with open(DISK, "rb") as handle:
            magic = handle.read(8)
        check("PavanFS superblock is written to the image", magic == b"PAVANFS1",
              magic.decode(errors="replace"))
        check("disk image keeps its size", os.path.getsize(DISK) == DISK_SIZE,
              f"{os.path.getsize(DISK)} bytes")

        chunk = run(session, "dir", "Directory of C:")
        check("formatted volume starts empty",
              "0 File(s)" in chunk and "0 Dir(s)" in chunk,
              next((l for l in lines_of(chunk) if "Dir(s)" in l), ""))
        check("DIR reports free space from the file system",
              "bytes free" in chunk,
              next((l for l in lines_of(chunk) if "bytes free" in l), ""))

        chunk = run(session, "md docs", PROMPT_ROOT)
        check("MD creates a directory", "already exists" not in chunk, "no error")

        chunk = run(session, "cd docs", "C:\\DOCS>")
        check("CD enters the new directory", "C:\\DOCS>" in chunk, "prompt C:\\DOCS>")

        chunk = run(session, "echo hello disk > test.txt", "C:\\DOCS>")
        check("ECHO redirect creates a file", "Access is denied" not in chunk,
              "echo hello disk > test.txt")

        chunk = run(session, "type test.txt", "hello disk")
        check("TYPE reads the file back", "hello disk" in lines_of(chunk), "hello disk")

        chunk = run(session, "echo second line >> test.txt", "C:\\DOCS>")
        chunk = run(session, "type test.txt", "second line")
        check("ECHO >> appends to the file",
              "hello disk" in chunk and "second line" in chunk,
              "two lines")

        chunk = run(session, "copy test.txt copy.txt", "file(s) copied")
        check("COPY duplicates the file", "1 file(s) copied" in chunk,
              next((l for l in lines_of(chunk) if "copied" in l), ""))

        chunk = run(session, "type copy.txt", "second line")
        check("COPY preserves the contents",
              "hello disk" in chunk and "second line" in chunk, "two lines")

        chunk = run(session, "ren copy.txt renamed.txt", "C:\\DOCS>")
        chunk = run(session, "dir", "Directory of C:\\DOCS")
        check("REN renames the file",
              "RENAMED.TXT" in chunk and "COPY.TXT" not in chunk,
              next((l for l in lines_of(chunk) if "RENAMED" in l), ""))

        chunk = run(session, "del renamed.txt", "C:\\DOCS>")
        chunk = run(session, "dir", "Directory of C:\\DOCS")
        check("DEL deletes the file",
              "RENAMED.TXT" not in chunk and "TEST.TXT" in chunk,
              next((l for l in lines_of(chunk) if "File(s)" in l), ""))

        chunk = run(session, "cd \\", PROMPT_ROOT)
        chunk = run(session, "move docs\\test.txt moved.txt", PROMPT_ROOT)
        check("MOVE moves a file across directories", "cannot find" not in chunk,
              "move docs\\test.txt moved.txt")

        chunk = run(session, "type moved.txt", "second line")
        check("moved file keeps its contents",
              "hello disk" in chunk and "second line" in chunk, "two lines")

        chunk = run(session, "dir", "Directory of C:")
        check("root lists the moved file and the directory",
              "MOVED.TXT" in chunk and "DOCS" in chunk,
              next((l for l in lines_of(chunk) if "MOVED" in l), ""))

        chunk = run(session, "md temp", PROMPT_ROOT)
        chunk = run(session, "rd temp", PROMPT_ROOT)
        chunk = run(session, "dir", "Directory of C:")
        check("MD then RD removes an empty directory",
              "TEMP" not in chunk, "TEMP is gone")

        chunk = run(session, "type missing.txt", "cannot find")
        check("TYPE reports a missing file",
              "The system cannot find the file specified." in lines_of(chunk),
              "CMD-style error")

        chunk = run(session, "del missing.txt", "Could Not Find")
        check("DEL reports a missing file",
              "Could Not Find" in chunk, "Could Not Find C:\\MISSING.TXT")

        chunk = run(session, "md docs", "already exists")
        check("MD rejects an existing name",
              "already exists" in chunk, "A subdirectory or file DOCS already exists.")

        chunk = run(session, "echo keep > docs" + chr(92) + "keep.txt", PROMPT_ROOT)
        check("ECHO can create a file in a subdirectory",
              "cannot find" not in chunk and "denied" not in chunk,
              "docs" + chr(92) + "keep.txt")

        chunk = run(session, "rd docs", "not empty")
        check("RD rejects a non-empty directory",
              "The directory is not empty." in lines_of(chunk), "CMD-style error")

        chunk = run(session, "copy moved.txt moved.txt", "onto itself")
        check("COPY refuses to copy a file onto itself",
              "The file cannot be copied onto itself." in lines_of(chunk),
              "CMD-style error")

        chunk = run(session, "md docs" + chr(92) + "sub", PROMPT_ROOT)
        chunk = run(session, "move docs docs" + chr(92) + "sub", "denied")
        check("MOVE refuses to move a directory into itself",
              "Access is denied." in lines_of(chunk), "CMD-style error")

        chunk = run(session, "rd docs" + chr(92) + "sub", PROMPT_ROOT)
        check("RD removes the empty subdirectory", "cannot find" not in chunk,
              "docs" + chr(92) + "sub removed")

        chunk = run(session, "rd nothere", "cannot find")
        check("RD reports a missing directory",
              "The system cannot find the file specified." in lines_of(chunk),
              "CMD-style error")

        chunk = run(session, "copy missing.txt x.txt", "cannot find")
        check("COPY reports a missing source",
              "The system cannot find the file specified." in lines_of(chunk),
              "CMD-style error")

        chunk = run(session, "chkdsk", "problems", timeout=25)
        check("CHKDSK reports a clean volume",
              "problems      : 0" in chunk and "clean" in chunk,
              next((l for l in lines_of(chunk) if "problems" in l), ""))

        chunk = run(session, "dir", "Directory of C:")
        check("volume still consistent after the whole session",
              "1 File(s)" in chunk and "1 Dir(s)" in chunk,
              next((l for l in lines_of(chunk) if "File(s)" in l), ""))

    # ---------------------------------------------------------------- boot 2
    digest_before = disk_digest()

    with boot(iso, "disk2") as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        serial = session.serial_text()

        check("reboot mounts the existing volume",
              "Filesystem: PavanFS" in serial and "not formatted" not in serial,
              next((l for l in serial.splitlines() if "Filesystem:" in l), ""))

        chunk = run(session, "dir", "Directory of C:")
        check("files survive a reboot",
              "MOVED.TXT" in chunk and "DOCS" in chunk,
              next((l for l in lines_of(chunk) if "MOVED" in l), ""))

        chunk = run(session, "type moved.txt", "second line")
        check("file contents survive a reboot",
              "hello disk" in chunk and "second line" in chunk, "two lines")

        chunk = run(session, "chkdsk", "problems", timeout=25)
        check("recovered volume is consistent",
              "problems      : 0" in chunk,
              next((l for l in lines_of(chunk) if "problems" in l), ""))

        chunk = run(session, "dir docs", "Directory of C:\\DOCS")
        check("nested directory survives a reboot", "KEEP.TXT" in chunk,
              next((l for l in lines_of(chunk) if "KEEP" in l), ""))

    check("a read-only session does not modify the image",
          disk_digest() == digest_before, "sha256 unchanged")

    # ---------------------------------------------------------------- boot 3
    corrupt_superblock()

    with boot(iso, "disk3") as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        serial = session.serial_text()

        check("corrupted superblock is rejected",
              "not formatted" in serial,
              next((l for l in serial.splitlines() if "Filesystem:" in l), ""))

        chunk = run(session, "dir", "not formatted")
        check("kernel keeps running with a corrupted volume",
              "Drive C: is not formatted" in chunk, "error message, not a crash")

        chunk = run(session, "format c:", "Proceed with Format")
        start = len(session.serial_text())
        session.send_key_sequence("y", delay=0.2)
        session.wait_for_serial("Format complete", timeout=30)
        time.sleep(0.4)
        chunk = session.serial_text()[start:]
        check("FORMAT recovers a corrupted volume",
              "Format complete" in chunk, "volume re-initialised")

        chunk = run(session, "dir", "Directory of C:")
        check("recovered volume is empty",
              "0 File(s)" in chunk and "0 Dir(s)" in chunk,
              next((l for l in lines_of(chunk) if "File(s)" in l), ""))

        chunk = run(session, "chkdsk", "problems", timeout=25)
        check("recovered volume passes CHKDSK",
              "problems      : 0" in chunk,
              next((l for l in lines_of(chunk) if "problems" in l), ""))

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
