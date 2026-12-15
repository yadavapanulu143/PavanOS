#!/usr/bin/env python3
"""Boot PavanOS with a PavanFS image and verify Milestone 13.

Milestone 13 is the user-space standard library and the application
development environment.  Checks, in order:

  * boot reports the embedded program counts (63 PEXE + 37 ELF64)
  * RUN lists the ten library demos next to the earlier programs
  * STRINGTEST, MEMTEST and FORMATTEST report zero failures and exit 0
  * ECHO prints argv, including a quoted argument
  * CAT prints a file and reports a missing file with the errno text
  * COUNT reports the exact line, word and byte counts
  * COPY creates an identical file that TYPE and DIRLIST can see
  * FILETEST exercises create/write/read/append/truncate/stat/remove
  * SPAWNDEMO spawns a PEXE and an ELF64 child and reaps both
  * usage errors return the documented status
  * three repeated runs leave the free page count flat
  * a second boot finds the copied file and a clean volume

Usage: python3 scripts/verify-libc.py [iso] [image]
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, report

SAMPLE = os.path.join(BUILD, "..", "tests", "data", "sample.txt")


def send_command(session: QemuSession, command: str, expect: str | None = None,
                 timeout: float = 30.0, delay: float = 0.05) -> str:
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

    time.sleep(0.3)
    return session.serial_text()[start:]


def wait_for(session: QemuSession, needle: str, timeout: float = 30.0) -> str:
    return session.wait_for_serial(needle, timeout=timeout)


def free_pages(session: QemuSession) -> int | None:
    chunk = send_command(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
    return int(match.group(1)) if match else None


def sample_text() -> str:
    path = os.path.normpath(SAMPLE)
    with open(path, "r", encoding="utf-8") as handle:
        return handle.read()


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        BUILD, "pavanos.iso")
    image = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
        BUILD, "libc-test.img")

    for path in (iso, image):
        if not os.path.exists(path):
            print(f"error: file not found: {path}")
            return 2

    text = sample_text()
    lines = text.splitlines()
    words = len(re.findall(r"[^ \t\r\n\v\f]+", text))
    chars = len(text.encode("utf-8"))

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, ok, detail))

    disk_args = ("-drive",
                 f"file={os.path.basename(image)},format=raw,if=ide,index=0")

    with QemuSession(iso, name="libc", extra_args=disk_args) as session:
        boot = wait_for(session, "C:\\>", timeout=90)
        user_line = next((l for l in boot.splitlines()
                          if l.startswith("User mode:")), "")
        check("boot reports 63 PEXE and 37 ELF64 programs",
              "63 PEXE" in user_line and "37 ELF64" in user_line
              and "100 user programs" in user_line, user_line or "missing")

        baseline = free_pages(session)

        chunk = send_command(session, "run", "Usage: RUN")
        demos = ("ECHO", "CAT", "COPY", "COUNT", "DIRLIST", "SPAWNDEMO",
                 "MEMTEST", "STRINGTEST", "FORMATTEST", "FILETEST")
        check("RUN lists every library demo",
              all(name in chunk for name in demos),
              " ".join(name for name in demos if name not in chunk))
        check("RUN still lists PEXE and ELF64 images",
              "(PEXE)" in chunk and "(ELF64)" in chunk, "")

        # --- pure library tests ------------------------------------------
        chunk = send_command(session, "run stringtest",
                             "STRINGTEST exited with status 0", timeout=30)
        check("STRINGTEST passes every check",
              "STRINGTEST: 36 checks, 0 failed" in chunk, chunk.strip()[-120:])

        chunk = send_command(session, "run memtest",
                             "MEMTEST-APP exited with status 0", timeout=30)
        check("MEMTEST passes every check",
              "MEMTEST-APP: 17 checks, 0 failed" in chunk,
              chunk.strip()[-120:])

        chunk = send_command(session, "run formattest",
                             "FORMATTEST exited with status 0", timeout=30)
        check("FORMATTEST passes every check",
              "FORMATTEST: 18 checks, 0 failed" in chunk,
              chunk.strip()[-120:])

        # --- arguments ----------------------------------------------------
        chunk = send_command(session, "run echo alpha beta",
                             "ECHO exited with status 0", timeout=20)
        check("ECHO prints its command line",
              re.search(r"^(?:C:\\>)?alpha beta$", chunk,
                        re.MULTILINE) is not None,
              chunk.strip()[-120:])

        chunk = send_command(session, 'run echo "alpha beta" gamma',
                             "ECHO exited with status 0", timeout=20)
        check("a quoted argument reaches argv as one string",
              "alpha beta gamma" in chunk, chunk.strip()[-120:])

        # --- CAT ----------------------------------------------------------
        chunk = send_command(session, "run cat \\SAMPLE.TXT",
                             "CAT exited with status 0", timeout=25)
        check("CAT prints the whole file",
              all(line in chunk for line in lines), chunk.strip()[-160:])

        chunk = send_command(session, "run cat \\NOPE.TXT",
                             "CAT exited with status 1", timeout=20)
        check("CAT reports a missing file with the errno text",
              "CAT: cannot open \\NOPE.TXT: no such file or directory"
              in chunk, chunk.strip()[-160:])

        chunk = send_command(session, "run cat", "CAT exited with status 2",
                             timeout=20)
        check("CAT without a file prints usage and exits 2",
              "Usage: CAT <file> [file...]" in chunk, chunk.strip()[-120:])

        # --- COUNT --------------------------------------------------------
        chunk = send_command(session, "run count \\SAMPLE.TXT",
                             "COUNT exited with status 0", timeout=25)
        expected = f"COUNT: {len(lines)} lines, {words} words, {chars} chars"
        check("COUNT reports exact line, word and byte counts",
              expected in chunk, f"want '{expected}'")

        # --- COPY ---------------------------------------------------------
        chunk = send_command(session, "run copy \\SAMPLE.TXT \\COPY.TXT",
                             "COPY exited with status 0", timeout=25)
        check("COPY reports the byte count",
              f"COPY: copied {chars} bytes from \\SAMPLE.TXT to \\COPY.TXT"
              in chunk, chunk.strip()[-160:])

        chunk = send_command(session, "type \\COPY.TXT", None, timeout=20)
        check("the copied file has the same contents",
              all(line in chunk for line in lines), chunk.strip()[-160:])

        chunk = send_command(session, "run dirlist \\",
                             "DIRLIST exited with status 0", timeout=20)
        check("DIRLIST shows the sample and the copy with their sizes",
              f"DIRLIST: F SAMPLE.TXT {chars}" in chunk
              and f"DIRLIST: F COPY.TXT {chars}" in chunk,
              chunk.strip()[-200:])

        chunk = send_command(session, "run copy \\SAMPLE.TXT",
                             "COPY exited with status 2", timeout=20)
        check("COPY without a destination prints usage and exits 2",
              "Usage: COPY <source> <destination>" in chunk,
              chunk.strip()[-120:])

        # --- file API -----------------------------------------------------
        chunk = send_command(session, "run filetest",
                             "FILETEST exited with status 0", timeout=30)
        check("FILETEST passes every file API check",
              "FILETEST: 35 checks, 0 failed" in chunk,
              chunk.strip()[-160:])

        # --- process API --------------------------------------------------
        chunk = send_command(session, "run spawndemo",
                             "SPAWNDEMO exited with status 0", timeout=40)
        check("SPAWNDEMO spawns and reaps a PEXE child",
              "SPAWNDEMO: spawned CHILDSLEEP as" in chunk
              and "CHILDSLEEP wait returned" in chunk, "")
        check("SPAWNDEMO spawns and reaps an ELF64 child with argv",
              "SPAWNDEMO: spawned ELFARGS as" in chunk
              and "ELFARGS: argc=3" in chunk
              and "ARGV[2]=beta" in chunk, "")
        check("SPAWNDEMO rejects a missing program",
              "SPAWNDEMO: missing program rejected" in chunk
              and "SPAWNDEMO: 0 failed" in chunk, chunk.strip()[-160:])

        # --- no leaks -----------------------------------------------------
        for _ in range(3):
            send_command(session, "run stringtest",
                         "STRINGTEST exited with status 0", timeout=30)

        after = free_pages(session)
        check("three library runs leave the page count flat",
              baseline is not None and after == baseline,
              f"before={baseline} after={after}")

        chunk = send_command(session, "chkdsk", "problems", timeout=30)
        check("CHKDSK reports a clean volume after the library tests",
              "problems      : 0" in chunk, "")

    # ------------------------------------------------------------ boot 2 --
    with QemuSession(iso, name="libc2", extra_args=disk_args) as session:
        wait_for(session, "C:\\>", timeout=90)

        chunk = send_command(session, "type \\COPY.TXT", None, timeout=20)
        check("the copied file survives a reboot",
              all(line in chunk for line in lines), chunk.strip()[-160:])

        chunk = send_command(session, "run dirlist \\",
                             "DIRLIST exited with status 0", timeout=20)
        check("DIRLIST finds the copied file after a reboot",
              f"DIRLIST: F COPY.TXT {chars}" in chunk, chunk.strip()[-160:])

        chunk = send_command(session, "run filetest",
                             "FILETEST exited with status 0", timeout=30)
        check("FILETEST still passes on the second boot",
              "FILETEST: 35 checks, 0 failed" in chunk,
              chunk.strip()[-160:])

        chunk = send_command(session, "chkdsk", "problems", timeout=30)
        check("the volume is still clean after the second boot",
              "problems      : 0" in chunk, "")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
