#!/usr/bin/env python3
"""Boot PavanOS in QEMU and exercise process management and multitasking.

Checks:
  * the boot log reports the scheduler, timer and slice,
  * SCHED shows the timer advancing and the statistics counters,
  * TASKLIST shows the idle and main kernel threads,
  * START creates tasks that really run (their tick counts advance),
  * the shell stays responsive while a busy task hogs the CPU,
  * START SLEEP blocks and wakes on the timer,
  * a task that exits is reaped and its slot disappears,
  * KILL terminates tasks, refuses the idle/main threads and bad pids,
  * killed and exited tasks give their stacks back (MEM free pages return
    to the baseline),
  * the stress loop (many creates and kills) leaves no stack behind,
  * thread entry stack alignment is reported as ABI correct,
  * a full round of M1-M5 shell commands still works afterwards.

Usage: python3 scripts/verify-sched.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import (BUILD, VERSION, QemuSession, apply_backspaces,
                          report)


def send_command(session: QemuSession, command: str, expect: str | None = None,
                 timeout: float = 20.0, delay: float = 0.04) -> str:
    start = len(session.serial_text())

    session.send_key_sequence(command, delay=delay)
    session.send_keys("ret", delay=0.2)

    deadline = time.time() + timeout
    while time.time() < deadline:
        chunk = session.serial_text()[start:]
        if expect is not None and expect in chunk:
            break
        if expect is None and chunk.rstrip().endswith(">"):
            break
        time.sleep(0.1)

    time.sleep(0.25)
    return session.serial_text()[start:]


def lines_of(chunk: str) -> list[str]:
    return apply_backspaces(chunk)


def field(pattern: str, text: str) -> int | None:
    match = re.search(pattern, text)
    return int(match.group(1)) if match else None


def free_pages(session: QemuSession) -> int | None:
    chunk = send_command(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
    return int(match.group(1)) if match else None


def count_task_rows(chunk: str, name: str) -> int:
    """Number of TASKLIST rows for a task name (names repeat)."""
    return sum(1 for line in lines_of(chunk)
               if re.match(rf"^{name}\s+\d+\s+[A-Z]+", line))


def task_rows(chunk: str) -> dict[str, tuple[int, str, int]]:
    """Map task name -> (pid, state, cpu ticks) from a TASKLIST dump."""
    rows: dict[str, tuple[int, str, int]] = {}

    for line in lines_of(chunk):
        match = re.match(r"^([A-Z][A-Z0-9_]*)\s+(\d+)\s+([A-Z]+)\s+(\d+)\s+(\d+)", line)
        if match:
            rows[match.group(1)] = (int(match.group(2)), match.group(3), int(match.group(4)))

    return rows


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, ok, detail))

    with QemuSession(iso, name="sched") as session:
        boot = session.wait_for_serial("C:\\>", timeout=60)
        boot_lines = lines_of(boot)
        tasks_line = next((l for l in boot_lines if l.startswith("Tasks:")), "")

        check("boot reports the scheduler and timer",
              "round-robin" in tasks_line and "100 Hz" in tasks_line
              and "tick slice" in tasks_line,
              tasks_line or "missing")

        # --- TASKLIST: idle and main kernel thread ------------------------
        chunk = send_command(session, "tasklist", "KERNEL")
        rows = task_rows(chunk)

        check("TASKLIST shows the main kernel thread",
              "KERNEL" in rows and rows["KERNEL"][0] == 1 and rows["KERNEL"][1] == "RUNNING",
              str(rows.get("KERNEL")))

        check("TASKLIST shows the idle thread with pid 0",
              "IDLE" in rows and rows["IDLE"][0] == 0,
              str(rows.get("IDLE")))

        header = next((l for l in lines_of(chunk) if "Image Name" in l), "")
        check("TASKLIST reports the parent PID column", "PPID" in header,
              header or "missing")

        kernel_line = next((l for l in lines_of(chunk)
                            if l.startswith("KERNEL")), "")
        kernel_numbers = re.findall(r"\d+", kernel_line)
        check("kernel threads have no parent process",
              bool(kernel_numbers) and kernel_numbers[-1] == "0",
              kernel_line or "missing")

        check("the main thread runs on the boot stack",
              "boot" in chunk, next((l for l in lines_of(chunk) if "KERNEL" in l), ""))

        # --- SCHED: the timer really ticks ---------------------------------
        first = send_command(session, "sched", "reaped")
        time.sleep(0.6)
        second = send_command(session, "sched", "reaped")

        ticks_a = field(r"\((\d+) ticks\)", first)
        ticks_b = field(r"\((\d+) ticks\)", second)

        check("SCHED reports the round-robin policy",
              "round-robin, 3 ticks per slice" in first, first.splitlines()[2] if first else "")

        check("SCHED reports the PIT at 100 Hz",
              "PIT channel 0, 100 Hz" in first, "")

        check("the timer interrupt advances between commands",
              ticks_a is not None and ticks_b is not None and ticks_b > ticks_a + 20,
              f"{ticks_a} -> {ticks_b} ticks")

        check("SCHED reports uptime in seconds",
              re.search(r"uptime\s+\d+\.\d\d s", first) is not None, "")

        # --- START: a task really runs -------------------------------------
        baseline = free_pages(session)
        check("MEM reports the free page baseline", baseline is not None, str(baseline))

        chunk = send_command(session, "start count", "Started COUNT")
        match = re.search(r"Started COUNT with PID (\d+)", chunk)
        count_pid = int(match.group(1)) if match else None

        check("START creates a kernel task", count_pid is not None,
              next((l for l in lines_of(chunk) if l.startswith("Started")), ""))

        chunk = send_command(session, "start yield", "Started YIELD")
        match = re.search(r"Started YIELD with PID (\d+)", chunk)
        yield_pid = int(match.group(1)) if match else None

        check("START creates a second task with a new pid",
              yield_pid is not None and count_pid is not None and yield_pid != count_pid,
              f"count={count_pid} yield={yield_pid}")

        time.sleep(1.0)
        rows = task_rows(send_command(session, "tasklist", "YIELD"))

        check("the busy task accumulates CPU ticks",
              "COUNT" in rows and rows["COUNT"][2] > 5, str(rows.get("COUNT")))
        # A task that yields on every iteration is rarely running when the
        # timer fires, so its progress is visible in the yield counter.
        counters_a = field(r"YIELD (\d+)", send_command(session, "sched", "reaped"))
        time.sleep(0.5)
        counters_b = field(r"YIELD (\d+)", send_command(session, "sched", "reaped"))

        check("the yielding task keeps making progress",
              counters_a is not None and counters_b is not None and counters_b > counters_a,
              f"{counters_a} -> {counters_b} yields")

        # The shell must still answer while a busy loop runs.
        chunk = send_command(session, "ver", "Version")
        check("the shell stays responsive while tasks run",
              "PavanOS" in chunk and "Version" in chunk, chunk.strip().splitlines()[-2:])

        # --- blocking ------------------------------------------------------
        chunk = send_command(session, "start sleep", "Started SLEEP")
        match = re.search(r"Started SLEEP with PID (\d+)", chunk)
        sleep_pid = int(match.group(1)) if match else None

        blocked = False
        for _ in range(12):
            rows = task_rows(send_command(session, "tasklist", "SLEEP"))
            if "SLEEP" in rows and rows["SLEEP"][1] == "BLOCKED":
                blocked = True
                break
            time.sleep(0.05)

        check("a sleeping task shows the BLOCKED state", blocked, str(rows.get("SLEEP")))

        chunk = send_command(session, "sched", "reaped")
        wakes = field(r"blocks (\d+)", chunk)
        check("blocking calls are counted", wakes is not None and wakes > 0, f"blocks={wakes}")

        # --- exit and reap -------------------------------------------------
        chunk = send_command(session, "start once", "Started ONCE")
        time.sleep(0.4)
        rows = task_rows(send_command(session, "tasklist", "KERNEL"))
        chunk = send_command(session, "sched", "reaped")
        reaped = field(r"reaped\s+(\d+)", chunk)

        check("a task that exits is reaped",
              "ONCE" not in rows and reaped is not None and reaped >= 1,
              f"reaped={reaped} rows={sorted(rows)}")

        # --- KILL ----------------------------------------------------------
        chunk = send_command(session, f"kill {count_pid}", "Terminated")
        check("KILL terminates a running task", "Terminated process" in chunk, chunk.strip())

        chunk = send_command(session, f"kill {sleep_pid}", "Terminated")
        check("KILL terminates a blocked task", "Terminated process" in chunk, chunk.strip())

        chunk = send_command(session, "kill 0", "Access is denied")
        check("KILL refuses the idle thread", "Access is denied" in chunk, chunk.strip())

        chunk = send_command(session, "kill 1", "Access is denied")
        check("KILL refuses the main kernel thread", "Access is denied" in chunk, chunk.strip())

        chunk = send_command(session, "kill 4242", "Could not find")
        check("KILL reports unknown pids", "Could not find process with PID 4242" in chunk,
              chunk.strip())

        chunk = send_command(session, "kill xyz", "Invalid PID")
        check("KILL rejects a non numeric pid", "Invalid PID" in chunk, chunk.strip())

        chunk = send_command(session, "kill", "Usage")
        check("KILL without an argument prints the usage", "Usage: KILL <pid>" in chunk,
              chunk.strip())

        chunk = send_command(session, f"kill {yield_pid}", "Terminated")
        time.sleep(0.4)
        rows = task_rows(send_command(session, "tasklist", "KERNEL"))
        check("killed tasks disappear from TASKLIST",
              "COUNT" not in rows and "SLEEP" not in rows and "YIELD" not in rows,
              str(sorted(rows)))

        after = free_pages(session)
        check("killed tasks give their stacks back",
              baseline is not None and after is not None and after == baseline,
              f"{baseline} -> {after} free pages")

        # --- alignment -----------------------------------------------------
        chunk = send_command(session, "sched", "reaped")
        aligned = field(r"aligned (\d+)", chunk)
        misaligned = field(r"misaligned (\d+)", chunk)
        overflows = field(r"overflows (\d+)", chunk)

        check("every thread entered with an ABI aligned stack",
              misaligned == 0 and aligned is not None and aligned >= 3 and overflows == 0,
              f"aligned={aligned} misaligned={misaligned} overflows={overflows}")

        # --- stress --------------------------------------------------------
        stress_ok = True
        pids: list[int] = []

        for _ in range(10):
            chunk = send_command(session, "start count", "PID")
            match = re.search(r"PID (\d+)", chunk)
            if match:
                pids.append(int(match.group(1)))
            else:
                stress_ok = False

        check("ten tasks can be created in a row", stress_ok and len(pids) == 10,
              f"{len(pids)} pids")

        listing = send_command(session, "tasklist", "KERNEL")
        listed = count_task_rows(listing, "COUNT")
        check("all stress tasks are listed", listed == 10, f"{listed} COUNT tasks")

        killed = 0
        for pid in pids:
            chunk = send_command(session, f"kill {pid}", "Terminated")
            if "Terminated process" in chunk:
                killed += 1

        check("every stress task can be killed", killed == len(pids), f"{killed}/{len(pids)}")

        time.sleep(0.5)
        listing = send_command(session, "tasklist", "KERNEL")
        rows = task_rows(listing)
        after = free_pages(session)

        check("the process table is clean after the stress",
              count_task_rows(listing, "COUNT") == 0 and "KERNEL" in rows and "IDLE" in rows,
              str(sorted(rows)))

        check("the stress loop leaks no stack pages",
              baseline is not None and after is not None and after == baseline,
              f"{baseline} -> {after} free pages")

        chunk = send_command(session, "sched", "reaped")
        overflows = field(r"overflows (\d+)", chunk)
        check("no stack overflow was detected", overflows == 0, f"overflows={overflows}")

        # --- M1-M5 regression ---------------------------------------------
        chunk = send_command(session, "help", "TASKLIST")
        check("HELP lists the task manager commands",
              all(name in chunk for name in ("TASKLIST", "KILL", "START", "SCHED")), "")

        send_command(session, "md \\tmp")
        chunk = send_command(session, "dir \\")
        check("MD still works", "TMP" in chunk, "")

        chunk = send_command(session, "memtest", "PASS")
        check("MEMTEST still passes", "PASS" in chunk and "FAIL" not in chunk,
              next((l for l in lines_of(chunk) if "PASS" in l), ""))

        chunk = send_command(session, "ver", "Version")
        check("VER still works", f"Version {VERSION}" in chunk, chunk.strip().splitlines()[-2]
              if chunk.strip() else "")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
