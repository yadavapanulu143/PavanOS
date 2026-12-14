#!/usr/bin/env python3
"""Verify Milestone 15: blocking reads and event-driven process waiting.

The test drives the real PS/2 path through QEMU: a ring 3 process blocks in
SYS_READ, the shell keeps running, a key press wakes exactly the console
owner, a timed read expires, and KILL/Ctrl+C release a blocked process.

Usage: python3 scripts/verify-blocking.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, VERSION, QemuSession, report


def send_command(session: QemuSession, command: str,
                 expect: str | None = None, timeout: float = 20.0,
                 delay: float = 0.04) -> str:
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

    time.sleep(0.2)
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

    time.sleep(0.2)
    return session.serial_text()[start:]


def free_pages(session: QemuSession) -> int | None:
    chunk = send_command(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
    return int(match.group(1)) if match else None


def sched_field(session: QemuSession, pattern: str) -> int | None:
    chunk = send_command(session, "sched", "reaped")
    match = re.search(pattern, chunk)
    return int(match.group(1)) if match else None


def interrupt_blocked_reader(session: QemuSession) -> str:
    """Ctrl+C terminates the console owner, then a VER proves the shell is back."""
    session.send_keys("ctrl-c", delay=0.2)
    return send_command(session, "ver", "Version")


def no_user_processes(session: QemuSession) -> bool:
    chunk = send_command(session, "userinfo", "No user processes")
    return "No user processes." in chunk


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD,
                                                             "pavanos.iso")

    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, ok, detail))

    with QemuSession(iso, name="blocking") as session:
        boot = session.wait_for_serial("C:\\>", timeout=60)

        version = send_command(session, "ver", "Version")
        check("boot reports the M15 version",
              f"PavanOS [Version {VERSION}]" in version, version.strip()[-120:])

        chunk = send_command(session, "run", "Usage: RUN")
        check("RUN lists the blocking demos",
              all(name in chunk for name in
                  ("BLOCKREAD", "WAITDEMO", "MULTIWAIT", "READTIMEOUT",
                   "KILLWAIT", "INPUTSTRESS", "SCHEDWAIT", "ORPHANREAD")),
              chunk.strip()[-160:])

        baseline_pages = free_pages(session)
        baseline_blocks = sched_field(session, r"blocks (\d+)")
        baseline_timeouts = sched_field(session, r"timeouts\s+(\d+)")
        baseline_idle = sched_field(session, r"idle\s+(\d+) ticks")

        check("MEM and SCHED baselines are available",
              baseline_pages is not None and baseline_blocks is not None
              and baseline_timeouts is not None and baseline_idle is not None,
              f"pages={baseline_pages} blocks={baseline_blocks} "
              f"timeouts={baseline_timeouts} idle={baseline_idle}")

        # --- blocking, idle CPU and a partial read ------------------------
        start = len(session.serial_text())
        session.send_key_sequence("run blockread", delay=0.04)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "BLOCKREAD: pid", timeout=10, start=start)
        pid_match = re.search(r"BLOCKREAD: pid (\d+) waiting", chunk)
        check("BLOCKREAD blocks before input arrives",
              pid_match is not None, chunk.strip()[-160:])

        time.sleep(1.2)
        before_input = session.serial_text()[start:]
        check("no data is returned before the wake-up",
              "BLOCKREAD: woke" not in before_input,
              before_input.strip()[-120:])

        sent = time.time()
        input_start = len(session.serial_text())
        session.send_key_sequence("hello", delay=0.04)
        session.send_keys("ret", delay=0.1)
        chunk = wait_for(session, "BLOCKREAD: woke", timeout=5,
                         start=input_start)
        latency = time.time() - sent
        check("a key press wakes the blocked reader",
              "BLOCKREAD: woke with 'hello' (5 bytes)" in chunk,
              chunk.strip()[-160:])
        check("the wake-up latency is bounded", latency < 2.0,
              f"{latency:.3f} s")

        blocks_after = sched_field(session, r"blocks (\d+)")
        idle_after = sched_field(session, r"idle\s+(\d+) ticks")
        check("blocking is accounted for",
              baseline_blocks is not None and blocks_after is not None
              and blocks_after > baseline_blocks,
              f"{baseline_blocks} -> {blocks_after}")
        check("the CPU was idle while the process was blocked",
              baseline_idle is not None and idle_after is not None
              and idle_after - baseline_idle > 80,
              f"{baseline_idle} -> {idle_after} idle ticks")

        # --- partial reads assemble a line -------------------------------
        start = len(session.serial_text())
        session.send_key_sequence("run blockread", delay=0.04)
        session.send_keys("ret", delay=0.2)
        wait_for(session, "BLOCKREAD: pid", timeout=10, start=start)

        start = len(session.serial_text())
        session.send_key_sequence("abc", delay=0.04)
        time.sleep(0.3)
        session.send_key_sequence("def", delay=0.04)
        session.send_keys("ret", delay=0.1)
        chunk = wait_for(session, "BLOCKREAD: woke", timeout=5, start=start)
        check("partial reads are joined into one line",
              "BLOCKREAD: woke with 'abcdef' (6 bytes)" in chunk,
              chunk.strip()[-160:])

        # --- zero length, bad pointer and two blocking reads -------------
        start = len(session.serial_text())
        session.send_key_sequence("run waitdemo", delay=0.04)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "WAITDEMO: waiting for line 1",
                         timeout=10, start=start)
        check("a zero-length read returns 0 without blocking",
              "WAITDEMO: zero-length read returned 0" in chunk,
              chunk.strip()[-200:])
        check("an invalid read buffer is refused",
              "WAITDEMO: bad buffer returned -14" in chunk,
              chunk.strip()[-200:])

        start = len(session.serial_text())
        session.send_key_sequence("one", delay=0.04)
        session.send_keys("ret", delay=0.1)
        first_line = wait_for(session, "WAITDEMO: line 1 is 'one'",
                              timeout=5, start=start)

        start = len(session.serial_text())
        session.send_key_sequence("two", delay=0.04)
        session.send_keys("ret", delay=0.1)
        chunk = wait_for(session, "WAITDEMO: done", timeout=5, start=start)
        check("repeated blocking reads keep their own data",
              "WAITDEMO: line 1 is 'one'" in first_line
              and "WAITDEMO: line 2 is 'two'" in chunk,
              (first_line + chunk).strip()[-200:])

        # --- several waiters, one console owner ---------------------------
        start = len(session.serial_text())
        session.send_key_sequence("run multiwait", delay=0.04)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "MULTIWAIT: children", timeout=10,
                         start=start)
        children = re.search(r"MULTIWAIT: children (\d+) and (\d+)", chunk)
        check("two processes wait for the console",
              children is not None and chunk.count("BLOCKREAD: pid") == 2,
              chunk.strip()[-200:])

        first_start = len(session.serial_text())
        session.send_key_sequence("first", delay=0.04)
        session.send_keys("ret", delay=0.1)
        chunk = wait_for(session, "MULTIWAIT: child", timeout=6,
                         start=first_start)
        check("the console owner receives the first line",
              "BLOCKREAD: woke with 'first'" in chunk,
              chunk.strip()[-200:])
        check("the second waiter stays blocked",
              "BLOCKREAD: woke with 'second'" not in chunk,
              chunk.strip()[-200:])

        second_start = len(session.serial_text())
        session.send_key_sequence("second", delay=0.04)
        session.send_keys("ret", delay=0.1)
        chunk = wait_for(session, "MULTIWAIT: done", timeout=6,
                         start=second_start)
        check("console ownership passes to the next waiter",
              "BLOCKREAD: woke with 'second'" in chunk,
              chunk.strip()[-200:])

        # --- timed reads and timeouts ------------------------------------
        start = len(session.serial_text())
        session.send_key_sequence("run readtimeout", delay=0.04)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "READTIMEOUT: waiting up to",
                         timeout=8, start=start)
        check("two timed reads expire in order",
              "READTIMEOUT: timeout 1 after 300 ms" in chunk
              and "READTIMEOUT: timeout 2 after 300 ms" in chunk,
              chunk.strip()[-200:])

        start = len(session.serial_text())
        session.send_key_sequence("x", delay=0.1)
        chunk = wait_for(session, "READTIMEOUT: got key", timeout=5,
                         start=start)
        check("a timed read is woken by a key", "got key 'x'" in chunk,
              chunk.strip()[-120:])

        start = len(session.serial_text())
        session.send_key_sequence("line", delay=0.04)
        session.send_keys("ret", delay=0.1)
        chunk = wait_for(session, "READTIMEOUT: 0 failed", timeout=5,
                         start=start)
        check("a normal read follows a timed read",
              "READTIMEOUT: line is 'line'" in chunk,
              chunk.strip()[-160:])

        timeouts_after = sched_field(session, r"timeouts\s+(\d+)")
        check("timed-out waiters are counted",
              baseline_timeouts is not None and timeouts_after is not None
              and timeouts_after >= baseline_timeouts + 2,
              f"{baseline_timeouts} -> {timeouts_after}")

        # --- a child runs while the parent is blocked ---------------------
        start = len(session.serial_text())
        session.send_key_sequence("run schedwait", delay=0.04)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "SLEEP: woke up", timeout=8, start=start)
        check("the scheduler runs a child while the parent is blocked",
              "SCHEDWAIT: child" in chunk and "SLEEP: woke up" in chunk,
              chunk.strip()[-200:])

        start = len(session.serial_text())
        session.send_key_sequence("wake", delay=0.04)
        session.send_keys("ret", delay=0.1)
        chunk = wait_for(session, "SCHEDWAIT: done", timeout=6, start=start)
        check("the blocked parent resumes after the child ran",
              "SCHEDWAIT: woke with 'wake'" in chunk
              and "SCHEDWAIT: child" in chunk, chunk.strip()[-200:])

        # --- repeated one-character wake-ups ------------------------------
        stress_before = free_pages(session)
        for attempt in range(3):
            start = len(session.serial_text())
            session.send_key_sequence("run inputstress", delay=0.04)
            session.send_keys("ret", delay=0.2)
            wait_for(session, "INPUTSTRESS: send", timeout=8, start=start)
            start = len(session.serial_text())
            session.send_key_sequence("abcdefgh", delay=0.04)
            chunk = wait_for(session, "INPUTSTRESS: 8 chars done", timeout=8,
                             start=start)
            check(f"input stress cycle {attempt + 1} completes",
                  "abcdefgh" in chunk, chunk.strip()[-120:])

        stress_after = free_pages(session)
        check("repeated blocked runs leave the page count unchanged",
              stress_before is not None and stress_after is not None
              and stress_after >= stress_before - 2,
              f"{stress_before} -> {stress_after}")

        # --- kill a blocked process with the foreground interrupt --------
        kill_before = free_pages(session)
        start = len(session.serial_text())
        session.send_key_sequence("run killwait", delay=0.04)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "KILLWAIT: pid", timeout=10, start=start)
        kill_pid = re.search(r"KILLWAIT: pid (\d+)", chunk)
        check("KILLWAIT blocks while holding heap pages",
              kill_pid is not None
              and "allocated 65536 bytes and is blocking" in chunk,
              chunk.strip()[-200:])

        time.sleep(0.4)
        chunk = interrupt_blocked_reader(session)
        check("Ctrl+C terminates the blocked console owner",
              "PavanOS" in chunk, chunk.strip()[-160:])
        check("the killed blocked process is gone", no_user_processes(session),
              "")

        kill_after = free_pages(session)
        check("a blocked process returns its heap pages",
              kill_before is not None and kill_after is not None
              and kill_after >= kill_before - 2,
              f"{kill_before} -> {kill_after}")

        # --- parent exits while the child is blocked ---------------------
        orphan_before = free_pages(session)
        start = len(session.serial_text())
        session.send_key_sequence("run orphanread", delay=0.04)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "BLOCKREAD: pid", timeout=10, start=start)
        check("a parent can exit while its child is blocked",
              "ORPHANREAD: child" in chunk and "BLOCKREAD: pid" in chunk
              and "ORPHANREAD exited with status 0" in chunk,
              chunk.strip()[-220:])

        chunk = interrupt_blocked_reader(session)
        check("the orphaned blocked reader is cleaned up",
              "PavanOS" in chunk and no_user_processes(session), "")

        orphan_after = free_pages(session)
        check("the orphaned reader returns its pages",
              orphan_before is not None and orphan_after is not None
              and orphan_after >= orphan_before - 2,
              f"{orphan_before} -> {orphan_after}")

        # --- KILL a process blocked in WAIT ------------------------------
        start = len(session.serial_text())
        session.send_key_sequence("run spawntest", delay=0.04)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "SPAWNTEST: waiting", timeout=10,
                         start=start)
        parent = re.search(r"SPAWNTEST: pid (\d+)", chunk)
        check("a parent blocks in WAIT for a sleeping child",
              parent is not None, chunk.strip()[-160:])

        if parent is not None:
            child_start = len(session.serial_text())
            chunk = send_command(session, f"kill {parent.group(1)}",
                                 "Terminated")
            check("KILL terminates a blocked WAIT parent",
                  "Terminated process" in chunk, chunk.strip()[-160:])
        else:
            child_start = len(session.serial_text())

        chunk = wait_for(session, "CHILDSLEEP exited with status 0",
                         timeout=8, start=child_start)
        check("the orphaned child finishes after the parent is killed",
              "CHILDSLEEP exited with status 0" in chunk,
              chunk.strip()[-160:])
        check("no user process survives the kill tests",
              no_user_processes(session), "")

        # --- existing PEXE and ELF64 applications ------------------------
        chunk = send_command(session, "run hello", "HELLO exited")
        check("the existing PEXE applications still run",
              "HELLO: hello from ring 3" in chunk, "")

        start = len(session.serial_text())
        session.send_key_sequence("run echo", delay=0.04)
        session.send_keys("ret", delay=0.2)
        wait_for(session, "ECHO: type a line", timeout=10, start=start)
        start = len(session.serial_text())
        session.send_key_sequence("elfline", delay=0.04)
        session.send_keys("ret", delay=0.1)
        chunk = wait_for(session, "ECHO: done", timeout=6, start=start)
        check("the existing ELF64 ECHO application still reads input",
              "elfline" in chunk and "ECHO: done" in chunk,
              chunk.strip()[-160:])

        # --- final leak check --------------------------------------------
        final_pages = free_pages(session)
        check("the whole M15 suite leaves the page count stable",
              baseline_pages is not None and final_pages is not None
              and final_pages >= baseline_pages - 2,
              f"{baseline_pages} -> {final_pages}")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
