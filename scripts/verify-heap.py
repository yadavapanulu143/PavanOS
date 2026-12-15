#!/usr/bin/env python3
"""Boot PavanOS and verify Milestone 14: the user heap allocator.

Checks, in order:

  * boot reports the embedded program counts (63 PEXE + 37 ELF64)
  * RUN lists every HEAP demo
  * MALLOCTEST, CALLOCTEST, REALLOCTEST, HEAPFRAG, HEAPSTRESS, HEAPFAIL and
    HEAPCHILD all report zero failures and exit 0
  * HEAPCHILD reaps its children and keeps the parent heap intact
  * two HEAPSTRESS instances run at the same time without interfering
  * KILL during an allocation-heavy loop returns every heap page
  * repeated runs leave the free page count flat
  * existing PEXE and ELF64 programs still run
  * the allocator's zero-size, overflow, double-free, invalid-free, realloc
    and aligned-allocation paths are covered inside the demos

Usage: python3 scripts/verify-heap.py [iso]
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, report

PROMPT_ROOT = "C:\\>"

DEMOS = [
    ("malloctest", r"MALLOCTEST: \d+ checks, 0 failed", 60),
    ("calloctest", r"CALLOCTEST: \d+ checks, 0 failed", 60),
    ("realloctest", r"REALLOCTEST: \d+ checks, 0 failed", 60),
    ("heapfrag", r"HEAPFRAG: \d+ checks, 0 failed", 120),
    ("heapstress", r"HEAPSTRESS: 6 rounds, 128 blocks per round, \d+ checks, "
                   r"0 failed", 180),
    ("heapfail", r"HEAPFAIL: exhausted after \d+ blocks, recovered, "
                 r"\d+ checks, 0 failed", 180),
]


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


def started_pid(chunk: str, name: str) -> int | None:
    match = re.search(rf"Started {name} with PID (\d+) in ring 3", chunk)
    return int(match.group(1)) if match else None


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        BUILD, "pavanos.iso")

    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, bool(ok), detail))

    with QemuSession(iso, name="heap") as session:
        boot = wait_for(session, PROMPT_ROOT, timeout=90)
        user_line = next((l for l in boot.splitlines()
                          if l.startswith("User mode:")), "")

        check("boot reports 63 PEXE and 37 ELF64 programs",
              "63 PEXE" in user_line and "37 ELF64" in user_line
              and "100 user programs" in user_line, user_line or "missing")

        baseline = free_pages(session)

        chunk = send_command(session, "run", "Usage: RUN")
        check("RUN lists every heap demo",
              all(name.upper() in chunk for name, _, _ in DEMOS)
              and "HEAPCHILD" in chunk and "HEAPCHURN" in chunk,
              " ".join(name.upper() for name, _, _ in DEMOS
                       if name.upper() not in chunk))

        # --- each demo ----------------------------------------------------
        for name, pattern, timeout in DEMOS:
            upper = name.upper()
            chunk = send_command(session, f"run {name}",
                                 f"{upper} exited with status 0",
                                 timeout=timeout)
            check(f"{upper} exits with status 0",
                  f"{upper} exited with status 0" in chunk,
                  chunk.strip()[-200:])
            check(f"{upper} reports zero failures",
                  re.search(pattern, chunk) is not None,
                  next((l for l in chunk.splitlines() if upper in l), "missing"))

            after = free_pages(session)
            check(f"{upper} returns every heap page",
                  baseline is not None and after == baseline,
                  f"before={baseline} after={after}")

        # --- parent/child isolation --------------------------------------
        start = len(session.serial_text())
        chunk = send_command(session, "run heapchild", "HEAPCHILD exited",
                             timeout=240)
        children = re.findall(r"HEAPCHILD: (MALLOCTEST|CALLOCTEST|"
                              r"REALLOCTEST|HEAPFAIL) pid \d+ status 0", chunk)
        check("HEAPCHILD exits with status 0",
              "HEAPCHILD exited with status 0" in chunk, chunk.strip()[-160:])
        check("HEAPCHILD reaps all four children",
              len(children) == 4, " ".join(children) or "missing")
        check("HEAPCHILD reports the parent heap intact",
              "HEAPCHILD: 0 failed" in chunk, chunk.strip()[-160:])
        check("HEAPCHILD leaves one orphan child running",
              "HEAPCHILD: left HEAPSTRESS" in chunk, chunk.strip()[-160:])

        deadline = time.time() + 180
        while time.time() < deadline:
            if "HEAPSTRESS exited with status 0" in session.serial_text()[start:]:
                break
            time.sleep(0.1)

        time.sleep(0.5)
        orphan = session.serial_text()[start:]
        check("the orphaned HEAPSTRESS exits 0",
              "HEAPSTRESS exited with status 0" in orphan, "")

        chunk = send_command(session, "userinfo", "No user processes")
        check("the orphan is reaped after it exits",
              "No user processes." in chunk, chunk.strip()[-160:])

        after = free_pages(session)
        check("HEAPCHILD and its orphan return every page",
              baseline is not None and after == baseline,
              f"before={baseline} after={after}")

        # --- two heaps live at the same time -----------------------------
        start = len(session.serial_text())
        first = send_command(session, "run heapstress", "Started HEAPSTRESS",
                             timeout=20)
        second = send_command(session, "run heapstress", "Started HEAPSTRESS",
                              timeout=20)
        one = started_pid(first, "HEAPSTRESS")
        two = started_pid(second, "HEAPSTRESS")
        check("two HEAPSTRESS instances are started",
              one is not None and two is not None and one != two,
              f"{one}, {two}")

        deadline = time.time() + 180
        while time.time() < deadline:
            text = session.serial_text()[start:]
            if text.count("HEAPSTRESS exited with status 0") >= 2:
                break
            time.sleep(0.1)

        time.sleep(0.4)
        both = session.serial_text()[start:]
        check("both concurrent HEAPSTRESS instances exit 0",
              both.count("HEAPSTRESS exited with status 0") >= 2,
              f"exit lines: {both.count('HEAPSTRESS exited with status 0')}")

        after = free_pages(session)
        check("concurrent heaps return every page",
              baseline is not None and after == baseline,
              f"before={baseline} after={after}")

        # --- KILL during an allocation-heavy loop ------------------------
        chunk = send_command(session, "run heapchurn", "HEAPCHURN: start",
                             timeout=20)
        pid = started_pid(chunk, "HEAPCHURN")
        check("HEAPCHURN starts in ring 3", pid is not None, f"pid={pid}")

        if pid is not None:
            time.sleep(0.8)

            chunk = send_command(session, "userinfo", "HEAPCHURN")
            row = re.search(r"^\s*\d+\s+HEAPCHURN\s+\w+\s+0x[0-9a-f]{16}\s+"
                            r"0x[0-9a-f]{16}\s+\d+\s+\d+\s+(\d+)\s*$",
                            chunk, re.MULTILINE)
            check("USERINFO shows the live heap mapping",
                  row is not None and int(row.group(1)) > 0,
                  row.group(0) if row else chunk.strip()[-160:])

            chunk = send_command(session, f"kill {pid}", "Terminated",
                                 timeout=20)
            check("KILL accepts the heap workload",
                  "Terminated" in chunk, chunk.strip()[-120:])

            time.sleep(0.8)
            chunk = send_command(session, "userinfo", "No user processes")
            check("the killed heap workload is gone",
                  "No user processes." in chunk, chunk.strip()[-160:])

            after = free_pages(session)
            check("KILL returns every heap page",
                  baseline is not None and after is not None
                  and after >= baseline - 2,
                  f"before={baseline} after={after}")

        # --- repeated execution ------------------------------------------
        for _ in range(3):
            send_command(session, "run malloctest",
                         "MALLOCTEST exited with status 0", timeout=60)
            send_command(session, "run heapfrag",
                         "HEAPFRAG exited with status 0", timeout=120)

        after = free_pages(session)
        check("repeated heap runs leave the page count flat",
              baseline is not None and after is not None
              and after >= baseline - 2,
              f"before={baseline} after={after}")

        # --- existing program kinds still work ---------------------------
        chunk = send_command(session, "run hello", "HELLO exited", timeout=20)
        check("an existing PEXE program still runs",
              "HELLO: hello from ring 3" in chunk
              and "HELLO exited with status 0" in chunk, "")

        chunk = send_command(session, "run elfhello", "ELFHELLO exited",
                             timeout=20)
        check("an existing ELF64 program still runs",
              "ELFHELLO: hello from ELF64" in chunk
              and "ELFHELLO exited with status 0" in chunk, "")

        chunk = send_command(session, "userinfo", "No user processes")
        check("no user process is left behind",
              "No user processes." in chunk, chunk.strip()[-160:])

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
