#!/usr/bin/env python3
"""Boot PavanOS with a disk and exercise Milestone 10 user file system calls.

Two boots share one raw image:

  1. format the volume, then run FCREATE, FREAD, FAPPEND, FDIR, FSTAT,
     FREMOVE and FERRORS; run two FMULTI processes at the same time; check
     that FHOLD keeps one descriptor open and that DEL invalidates it;
     repeat runs and check page and free-space counts do not leak;
  2. reboot and verify the files and their contents survived.

Usage: python3 scripts/verify-userfs.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, report

DISK = os.path.join(BUILD, "userfs-test.img")
DISK_SIZE = 16 * 1024 * 1024
PROMPT_ROOT = "C:\\>"


def make_blank_disk() -> None:
    with open(DISK, "wb") as handle:
        handle.truncate(DISK_SIZE)


def boot(iso: str, name: str) -> QemuSession:
    return QemuSession(iso, name=name,
                       extra_args=("-drive", f"file={DISK},format=raw,if=ide,index=0"))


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


def wait_for(session: QemuSession, needle: str, timeout: float = 20.0,
             start: int | None = None) -> str:
    deadline = time.time() + timeout

    if start is None:
        start = len(session.serial_text())

    while time.time() < deadline:
        text = session.serial_text()
        if needle in text[start:]:
            break
        time.sleep(0.1)

    time.sleep(0.3)
    return session.serial_text()[start:]


def wait_for_count(session: QemuSession, needle: str, count: int,
                   timeout: float = 20.0, start: int = 0) -> str:
    deadline = time.time() + timeout

    while time.time() < deadline:
        text = session.serial_text()
        if text[start:].count(needle) >= count:
            break
        time.sleep(0.1)

    time.sleep(0.3)
    return session.serial_text()[start:]


def free_pages(session: QemuSession) -> int | None:
    chunk = run(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
    return int(match.group(1)) if match else None


def free_bytes(session: QemuSession) -> int | None:
    chunk = run(session, "dir", "Directory of C:")
    match = re.search(r"(\d+)\s+bytes free", chunk)
    return int(match.group(1)) if match else None


def started_pid(chunk: str, name: str) -> int | None:
    match = re.search(rf"Started {name} with PID (\d+) in ring 3", chunk)
    return int(match.group(1)) if match else None


def userinfo_row(chunk: str, name: str) -> list[str]:
    for line in chunk.splitlines():
        if re.match(rf"^\s*\d+\s+{name}\s+", line):
            return line.split()
    return []


def format_volume(session: QemuSession) -> str:
    run(session, "format c:", "Proceed with Format")
    start = len(session.serial_text())
    session.send_key_sequence("y", delay=0.2)
    session.wait_for_serial("Format complete", timeout=30)
    time.sleep(0.4)
    return session.serial_text()[start:]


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
    with boot(iso, "userfs1") as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        serial = session.serial_text()

        check("kernel detects the ATA disk", "Disk: ATA PIO" in serial,
              next((l for l in serial.splitlines() if l.startswith("Disk:")), ""))
        check("kernel reports an unformatted volume",
              "not formatted" in serial,
              next((l for l in serial.splitlines() if "Filesystem:" in l), ""))

        chunk = format_volume(session)
        check("FORMAT prepares the volume", "Format complete" in chunk, "")

        chunk = run(session, "run fcreate", "FCREATE: OK")
        check("FCREATE creates and writes a file",
              "FCREATE: wrote 18 bytes" in chunk and "FCREATE: OK" in chunk,
              chunk.strip()[-200:])
        check("FCREATE checks a 4 KiB buffer and rejects 4097 bytes",
              "FCREATE: OK" in chunk, "")

        chunk = run(session, "run fread", "FREAD: OK")
        check("FREAD opens and reads the file",
              "hello from ring 3" in chunk and "FREAD: read 18 bytes" in chunk,
              chunk.strip()[-200:])
        check("FREAD uses two independent descriptors",
              "FREAD: OK" in chunk, "")

        chunk = run(session, "run fappend", "FAPPEND: OK")
        check("FAPPEND appends through O_APPEND",
              "appended line" in chunk and "FAPPEND: OK" in chunk,
              chunk.strip()[-220:])

        chunk = run(session, "run fdir", "FDIR: OK")
        check("FDIR enumerates the root directory",
              "USER.TXT" in chunk and "FDIR: entries" in chunk,
              chunk.strip()[-220:])

        chunk = run(session, "run fstat", "FSTAT: OK")
        check("FSTAT reports metadata and a missing file",
              "type file" in chunk and "ENOENT" in chunk,
              chunk.strip()[-200:])

        chunk = run(session, "run fremove", "FREMOVE: OK")
        check("FREMOVE creates and removes a directory and a file",
              "FREMOVE: OK" in chunk, chunk.strip()[-160:])

        chunk = run(session, "run ferrors", "FERRORS: OK")
        check("FERRORS handles bad descriptors, pointers and empty I/O",
              "FERRORS: OK" in chunk, chunk.strip()[-200:])

        # --- two processes accessing files at the same time ---------------
        start = len(session.serial_text())
        first = run(session, "run fmulti", "Started FMULTI")
        second = run(session, "run fmulti", "Started FMULTI")
        pid_one = started_pid(first, "FMULTI")
        pid_two = started_pid(second, "FMULTI")
        both = wait_for_count(session, "FMULTI: OK", 2, timeout=20, start=start)

        check("two FMULTI processes run at the same time",
              pid_one is not None and pid_two is not None and pid_one != pid_two,
              f"{pid_one}, {pid_two}")
        check("each process writes and reads its own pid-named file",
              both.count("FMULTI: OK") >= 2 and
              f"FMULTI: pid {pid_one} wrote and read" in both and
              f"FMULTI: pid {pid_two} wrote and read" in both,
              both.strip()[-240:])

        # --- exit with an open descriptor ---------------------------------
        hold_start = len(session.serial_text())
        chunk = run(session, "run fhold", "FHOLD: holding")
        fhold_pid = started_pid(chunk, "FHOLD")
        chunk = run(session, "userinfo", "FHOLD")
        row = userinfo_row(chunk, "FHOLD")

        check("FHOLD is listed with one open descriptor",
              fhold_pid is not None and row and row[-1] == "1",
              " ".join(row))

        held = wait_for(session, "FHOLD exited with status 0", timeout=20,
                        start=hold_start)
        check("a process exits with the file still open",
              "FHOLD: read after sleep returned 5" in held and
              "FHOLD exited with status 0" in held,
              held.strip()[-200:])

        chunk = run(session, "userinfo", "No user processes")
        check("the exited process is reaped", "No user processes." in chunk, "")

        chunk = run(session, "type hold.txt", "held")
        check("the file is intact after the descriptor cleanup",
              "held" in chunk, chunk.strip()[-120:])

        # --- DEL invalidates a descriptor held by another process ---------
        stale_start = len(session.serial_text())
        chunk = run(session, "run fhold", "FHOLD: holding")
        run(session, "del hold.txt", PROMPT_ROOT)
        stale = wait_for(session, "FHOLD: read after sleep returned -9",
                         timeout=20, start=stale_start)

        check("deleting an open file invalidates the descriptor",
              "FHOLD: read after sleep returned -9" in stale,
              stale.strip()[-200:])
        wait_for(session, "FHOLD exited with status 0", timeout=10,
                 start=stale_start)

        # --- repeated runs do not leak pages or blocks --------------------
        baseline_pages = free_pages(session)
        baseline_bytes = free_bytes(session)

        for _ in range(6):
            run(session, "run fremove", "FREMOVE: OK")

        end_pages = free_pages(session)
        end_bytes = free_bytes(session)

        check("repeated FREMOVE runs do not leak kernel pages",
              baseline_pages is not None and end_pages is not None and
              end_pages >= baseline_pages - 2,
              f"baseline={baseline_pages} end={end_pages}")
        check("repeated FREMOVE runs return every file system block",
              baseline_bytes is not None and end_bytes is not None and
              end_bytes == baseline_bytes,
              f"baseline={baseline_bytes} end={end_bytes}")

        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("the volume is consistent after the user file system session",
              "problems      : 0" in chunk,
              next((l for l in chunk.splitlines() if "problems" in l), ""))

    # ---------------------------------------------------------------- boot 2
    with boot(iso, "userfs2") as session:
        session.wait_for_serial(PROMPT_ROOT, timeout=60)
        serial = session.serial_text()

        check("reboot mounts the PavanFS volume",
              "Filesystem: PavanFS" in serial and "not formatted" not in serial,
              next((l for l in serial.splitlines() if "Filesystem:" in l), ""))

        chunk = run(session, "run fread", "FREAD: OK")
        check("user-created files and contents survive a reboot",
              "hello from ring 3" in chunk and "appended line" in chunk,
              chunk.strip()[-200:])

        chunk = run(session, "run fdir", "FDIR: OK")
        check("directory enumeration survives a reboot",
              "USER.TXT" in chunk, chunk.strip()[-160:])

        chunk = run(session, "run fstat", "FSTAT: OK")
        check("metadata survives a reboot", "type file" in chunk, "")

        chunk = run(session, "chkdsk", "problems", timeout=30)
        check("the volume still passes CHKDSK", "problems      : 0" in chunk, "")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
