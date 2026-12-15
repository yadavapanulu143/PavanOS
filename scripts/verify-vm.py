#!/usr/bin/env python3
"""Boot PavanOS and verify Milestone 17: user virtual memory and protection.

Checks, in order:

  * boot reports the embedded program counts and the release version
  * RUN lists the VM demos
  * VMTEST, MAPTEST, UNMAPTEST, VMSTRESS and MEMISOLATION exit 0
  * KILL of the VMCHURN mmap loop returns every page
  * a read-only mapping rejects a write, a non-executable mapping rejects an
    instruction fetch, and the stack guard page rejects a write
  * each rejected access is reported as a ring 3 page fault and the shell
    survives
  * repeated VM stress leaves the kernel free-page count flat
  * existing PEXE and ELF64 programs still run
  * no user process is left behind

Usage: python3 scripts/verify-vm.py [iso]
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, kernel_version, report

PROMPT_ROOT = "C:\\>"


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


def free_pages(session: QemuSession) -> int | None:
    chunk = send_command(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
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

    with QemuSession(iso, name="vm") as session:
        boot = session.wait_for_serial(PROMPT_ROOT, timeout=90)
        user_line = next((l for l in boot.splitlines()
                          if l.startswith("User mode:")), "")

        check("boot reports 63 PEXE and 37 ELF64 programs",
              "63 PEXE" in user_line and "37 ELF64" in user_line
              and "100 user programs" in user_line, user_line or "missing")

        chunk = send_command(session, "ver", "Version")
        check("the boot banner reports the release version",
              kernel_version() in chunk, chunk.strip()[-160:])

        baseline = free_pages(session)

        chunk = send_command(session, "run", "Usage: RUN")
        check("RUN lists the VM demos",
              all(name in chunk for name in
                  ("VMTEST", "MAPTEST", "UNMAPTEST", "VMSTRESS",
                   "PROTECTTEST", "NXFAULT", "GUARDTEST",
                   "MEMISOLATION")), "")

        demos = [
            ("vmtest", r"VMTEST: \d+ checks, 0 failed"),
            ("maptest", r"MAPTEST: \d+ checks, 0 failed"),
            ("unmaptest", r"UNMAPTEST: \d+ checks, 0 failed"),
            ("vmstress", r"VMSTRESS: 100 rounds, 800 mappings, \d+ checks, "
                         r"0 failed"),
            ("memisolation", r"MEMISOLATION: \d+ checks, 0 failed"),
        ]

        for name, pattern in demos:
            upper = name.upper()
            chunk = send_command(session, f"run {name}",
                                 f"{upper} exited with status 0", timeout=90)
            check(f"{upper} exits with status 0",
                  f"{upper} exited with status 0" in chunk,
                  chunk.strip()[-200:])
            check(f"{upper} reports zero failures",
                  re.search(pattern, chunk) is not None,
                  next((l for l in chunk.splitlines() if upper in l),
                       "missing"))

        chunk = send_command(session, "run memisolation",
                             "MEMISOLATION exited with status 0", timeout=90)
        check("MEMISOLATION runs a child in a separate address space",
              "MEMCHILD: pid" in chunk
              and "MEMISOLATION: parent" in chunk, chunk.strip()[-200:])

        # --- KILL during an mmap-heavy loop -----------------------------
        chunk = send_command(session, "run vmchurn", "VMCHURN: start",
                             timeout=20)
        match = re.search(r"Started VMCHURN with PID (\d+)", chunk)
        pid = int(match.group(1)) if match else None
        check("VMCHURN starts in ring 3", pid is not None, f"pid={pid}")

        if pid is not None:
            time.sleep(0.8)
            chunk = send_command(session, f"kill {pid}", "Terminated",
                                 timeout=20)
            check("KILL accepts the mmap workload", "Terminated" in chunk,
                  chunk.strip()[-120:])

            time.sleep(0.8)
            chunk = send_command(session, "userinfo", "No user processes")
            check("the killed mmap workload is gone",
                  "No user processes." in chunk, chunk.strip()[-160:])

            killed = free_pages(session)
            check("KILL returns every mmap page",
                  baseline is not None and killed is not None
                  and killed >= baseline - 2,
                  f"before={baseline} after={killed}")

        # --- hardware protection faults ---------------------------------
        chunk = send_command(session, "run protecttest", "terminated",
                             timeout=30)
        check("a read-only page rejects a ring 3 write",
              "PROTECTTEST: read-only page mapped" in chunk
              and "USER FAULT: vector 14" in chunk
              and "protection violation, write, user access" in chunk
              and "PROTECTTEST terminated (exit code -14)" in chunk,
              chunk.strip()[-260:])

        chunk = send_command(session, "run nxfault", "terminated", timeout=30)
        check("a non-executable page rejects an instruction fetch",
              "NXFAULT: executing non-executable page" in chunk
              and "USER FAULT: vector 14" in chunk
              and "protection violation, instruction fetch, user access"
              in chunk
              and "NXFAULT terminated (exit code -14)" in chunk,
              chunk.strip()[-260:])

        chunk = send_command(session, "run guardtest", "terminated", timeout=30)
        check("the stack guard page rejects a write",
              "GUARDTEST: touching the stack guard page" in chunk
              and "USER FAULT: vector 14" in chunk
              and "stack guard page (stack overflow)" in chunk
              and "GUARDTEST terminated (exit code -14)" in chunk,
              chunk.strip()[-260:])

        chunk = send_command(session, "ver", "Version")
        check("the shell survives every protection fault", "PavanOS" in chunk,
              chunk.strip()[-120:])

        # --- repeated execution and page accounting ----------------------
        for _ in range(3):
            send_command(session, "run vmtest",
                         "VMTEST exited with status 0", timeout=60)
            send_command(session, "run vmstress",
                         "VMSTRESS exited with status 0", timeout=90)

        after = free_pages(session)
        check("repeated VM runs leave the free page count flat",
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
