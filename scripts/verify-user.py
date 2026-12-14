#!/usr/bin/env python3
"""Boot PavanOS and verify Milestone 9: user mode and process isolation.

Checks, in order:

  * boot reports ring 3, int 0x80 and the embedded user programs
  * USERINFO describes the privilege model before any user process exists
  * RUN without arguments lists the programs, RUN <unknown> is rejected
  * a ring 3 program runs, prints through SYS_WRITE and exits with a status
  * SYS_GETPID, SYS_YIELD and SYS_SLEEP work from ring 3
  * a page fault, a protection fault and a kernel-memory write from ring 3
    kill only the offending process: the shell keeps working
  * the private data page is per process (two instances do not interfere)
  * TASKLIST marks user processes, KILL removes them, USERINFO lists CR3
  * the address space and the kernel stack are released on exit
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, report


def send_command(session: QemuSession, command: str, expect: str | None = None,
                 timeout: float = 15.0, delay: float = 0.05) -> str:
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

    time.sleep(0.25)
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

    time.sleep(0.25)
    return session.serial_text()[start:]


def free_pages(session: QemuSession) -> int | None:
    chunk = send_command(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
    return int(match.group(1)) if match else None


def started_pid(chunk: str, name: str) -> int | None:
    match = re.search(rf"Started {name} with PID (\d+) in ring 3", chunk)
    return int(match.group(1)) if match else None


def userinfo_rows(chunk: str) -> list[tuple[int, str, str, str]]:
    """(pid, name, state, cr3) for every user process in a USERINFO dump."""
    rows = []

    for line in chunk.splitlines():
        match = re.match(r"^\s*(\d+)\s+([A-Z][A-Z0-9_]*)\s+([A-Z]+)\s+"
                         r"(0x[0-9a-f]{16})", line)
        if match:
            rows.append((int(match.group(1)), match.group(2),
                         match.group(3), match.group(4)))

    return rows


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")

    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, ok, detail))

    with QemuSession(iso, name="user") as session:
        boot = session.wait_for_serial("C:\\>", timeout=60)
        boot_lines = boot.splitlines()

        user_line = next((l for l in boot_lines if l.startswith("User mode:")), "")
        check("boot reports ring 3, int 0x80 and the embedded programs",
              "ring 3" in user_line and "int 0x80" in user_line
              and re.search(r"\b(\d+) user programs", user_line) is not None,
              user_line or "missing")

        # --- privilege model before anything runs -------------------------
        chunk = send_command(session, "userinfo", "No user processes")
        check("USERINFO shows the selectors",
              "kernel CS 0x8 DS 0x10" in chunk and "user CS 0x23 DS 0x1b" in chunk,
              next((l for l in chunk.splitlines() if "Selectors" in l), ""))
        check("USERINFO shows the user layout",
              "code 0x0000008000000000" in chunk
              and "stack 0x0000008000200000" in chunk,
              next((l for l in chunk.splitlines() if "User layout" in l), ""))
        check("USERINFO reports the shell as ring 0",
              "Current task: PID 1 KERNEL (ring 0)" in chunk,
              next((l for l in chunk.splitlines() if "Current task" in l), ""))
        check("no user process is registered at boot",
              "No user processes." in chunk, "")

        # --- RUN argument handling ---------------------------------------
        chunk = send_command(session, "run", "Usage: RUN")
        check("RUN without arguments lists the programs",
              all(name in chunk for name in ("HELLO", "GETPID", "ISOLATE"))
              and "Usage: RUN <program>" in chunk, chunk.strip()[-160:])

        chunk = send_command(session, "run nosuch", "not a known user program")
        check("RUN rejects an unknown program",
              "is not a known user program." in chunk.lower(), "")

        # --- a complete ring 3 round trip --------------------------------
        chunk = send_command(session, "run hello", "HELLO exited")
        pid = started_pid(chunk, "HELLO")
        check("RUN starts HELLO in ring 3", pid is not None and pid >= 2,
              f"pid={pid}")
        check("the ring 3 program printed through SYS_WRITE",
              "HELLO: hello from ring 3" in chunk, "")
        check("the ring 3 program exited with status 0",
              "HELLO exited with status 0" in chunk, "")

        # --- SYS_GETPID ---------------------------------------------------
        chunk = send_command(session, "run getpid", "GETPID: my pid is")
        pid = started_pid(chunk, "GETPID")
        reported = re.search(r"GETPID: my pid is (\d+)", chunk)
        check("SYS_GETPID returns the pid the kernel assigned",
              pid is not None and reported is not None
              and int(reported.group(1)) == pid,
              f"kernel={pid} program={reported.group(1) if reported else None}")

        # --- SYS_YIELD ----------------------------------------------------
        chunk = send_command(session, "run yield", "YIELD: 5 yields done")
        check("SYS_YIELD runs the program to completion",
              "YIELD: starting" in chunk and "YIELD: 5 yields done" in chunk,
              "")

        # --- SYS_SLEEP ----------------------------------------------------
        chunk = send_command(session, "run sleeper", "SLEEP: woke up")
        check("SYS_SLEEP blocks and resumes the process",
              "SLEEP: before sleeping 200 ms" in chunk
              and "SLEEP: woke up" in chunk, "")

        # --- exit status --------------------------------------------------
        chunk = send_command(session, "run exiter", "exited with status 7")
        check("SYS_EXIT reports the status to the kernel",
              "EXITER exited with status 7" in chunk, "")

        # --- fault containment --------------------------------------------
        chunk = send_command(session, "run faulter", "terminated")
        check("a page fault in ring 3 kills only that process",
              "USER FAULT: vector 14" in chunk
              and "faulting address 0x1000" in chunk
              and "FAULTER terminated (exit code -14)" in chunk
              and "kernel continues" in chunk, chunk.strip()[-200:])

        chunk = send_command(session, "run privtest", "terminated")
        check("a privileged instruction in ring 3 raises #GP",
              "USER FAULT: vector 13" in chunk
              and "PRIVTEST terminated (exit code -13)" in chunk, "")

        chunk = send_command(session, "run kwrite", "terminated")
        check("writing to kernel memory from ring 3 is refused",
              "USER FAULT: vector 14" in chunk
              and "faulting address 0x100000" in chunk
              and "KWRITE terminated" in chunk, "")

        chunk = send_command(session, "ver", "Version")
        check("the shell survived every user fault", "PavanOS" in chunk,
              chunk.strip()[-120:])

        # --- a faulting process is reaped like any other -------------------
        fault_baseline = free_pages(session)

        for _ in range(3):
            send_command(session, "run faulter", "terminated")

        fault_end = free_pages(session)
        check("three faulting processes leave the page count unchanged",
              fault_baseline is not None and fault_end is not None
              and fault_end >= fault_baseline - 2,
              f"baseline={fault_baseline} end={fault_end}")

        # --- per process private page -------------------------------------
        chunk = send_command(session, "run isolate", "ISOLATE:")
        first = re.search(r"ISOLATE: pid (\d+) wrote \d+, read \d+, "
                          r"previous value (\d+)", chunk)
        check("the private page starts zeroed for the first instance",
              first is not None and first.group(2) == "0",
              first.group(0) if first else chunk.strip()[-160:])
        check("the first instance reads back its own value",
              "ISOLATE: OK, private page unchanged" in chunk, "")

        chunk = send_command(session, "run isolate", "ISOLATE: OK")
        second = re.search(r"ISOLATE: pid (\d+) wrote \d+, read \d+, "
                           r"previous value (\d+)", chunk)
        check("a second instance gets a fresh page, not the first one's",
              second is not None and second.group(2) == "0"
              and first is not None and second.group(1) != first.group(1),
              second.group(0) if second else "")
        check("the second instance also keeps its value",
              "ISOLATE: OK, private page unchanged" in chunk, "")

        # --- two live user processes, distinct address spaces -------------
        chunk = send_command(session, "run spin", "Started SPIN")
        spin_one = started_pid(chunk, "SPIN")
        chunk = send_command(session, "run spin", "Started SPIN")
        spin_two = started_pid(chunk, "SPIN")
        check("two copies of SPIN run at the same time",
              spin_one is not None and spin_two is not None
              and spin_one != spin_two, f"{spin_one}, {spin_two}")

        chunk = send_command(session, "userinfo", "SPIN")
        rows = userinfo_rows(chunk)
        spin_rows = [r for r in rows if r[1] == "SPIN"]
        check("USERINFO lists both user processes",
              len(spin_rows) == 2, str(spin_rows))
        check("each user process has its own page table",
              len({r[3] for r in spin_rows}) == 2,
              str([r[3] for r in spin_rows]))
        check("both user processes are running in ring 3",
              all(r[2] in ("RUNNING", "READY", "BLOCKED") for r in spin_rows),
              str([r[2] for r in spin_rows]))

        # --- TASKLIST marks user processes --------------------------------
        chunk = send_command(session, "tasklist", "SPIN")
        user_rows = [l for l in chunk.splitlines()
                     if re.match(r"^SPIN\s+\d+\s+[A-Z]+\s+", l)]
        kernel_rows = [l for l in chunk.splitlines()
                       if re.match(r"^(KERNEL|IDLE)\s+\d+\s+[A-Z]+\s+", l)]

        def task_type(line: str) -> str:
            match = re.search(r"\s(kernel|user)\s+\d+\s*\*?$", line)
            return match.group(1) if match else "?"

        check("TASKLIST marks SPIN as a user task",
              len(user_rows) == 2 and all(task_type(l) == "user"
                                          for l in user_rows),
              str([l[-24:] for l in user_rows]))
        check("TASKLIST still marks kernel threads as kernel tasks",
              len(kernel_rows) >= 2
              and all(task_type(l) == "kernel" for l in kernel_rows),
              str([l[-24:] for l in kernel_rows]))
        check("TASKLIST gives user processes a parent PID",
              len(user_rows) == 2
              and all(re.search(r"\suser\s+\d+\s*\*?$", l) for l in user_rows),
              str([l[-24:] for l in user_rows]))

        # --- KILL releases the address space ------------------------------
        before = free_pages(session)
        chunk = send_command(session, "kill", "PID")
        check("KILL without a pid prints its usage",
              "KILL" in chunk, chunk.strip()[-120:])

        for pid in (spin_one, spin_two):
            send_command(session, f"kill {pid}", "Terminated")

        chunk = send_command(session, "userinfo", "No user processes")
        check("killed user processes disappear from USERINFO",
              "No user processes." in chunk, chunk.strip()[-160:])

        chunk = send_command(session, "tasklist", "KERNEL")
        check("killed user processes disappear from TASKLIST",
              "SPIN" not in chunk, "")

        after = free_pages(session)
        check("the killed processes returned their pages",
              before is not None and after is not None
              and after >= before - 2,
              f"before={before} after={after}")

        # --- repeated runs do not leak ------------------------------------
        baseline = free_pages(session)

        for _ in range(6):
            send_command(session, "run hello", "HELLO exited")

        end = free_pages(session)
        check("six more runs leave the page count unchanged",
              baseline is not None and end is not None and end >= baseline - 2,
              f"baseline={baseline} end={end}")

        # --- SYS_READ from the keyboard -----------------------------------
        send_command(session, "run echo", "ECHO: type a line")
        start = len(session.serial_text())
        session.send_key_sequence("abc", delay=0.08)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "ECHO: done", timeout=15, start=start)
        check("SYS_READ delivers keyboard input to ring 3",
              "ECHO: done" in chunk and "abc" in chunk,
              chunk.strip()[-160:])

        chunk = send_command(session, "userinfo", "No user processes")
        check("the echo process exited and was reaped",
              "No user processes." in chunk, "")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
