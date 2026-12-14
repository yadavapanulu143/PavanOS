#!/usr/bin/env python3
"""Boot PavanOS and verify Milestone 12: advanced process management.

Checks, in order:

  * boot reports the embedded PEXE and ELF64 programs
  * SPAWN starts a child, the child knows its parent, WAIT collects it
  * TASKLIST reports the parent PID of a running child
  * WAIT: WNOHANG, blocking, wait-any, ECHILD and EINVAL rules
  * an ELF64 child receives argv from SPAWN
  * three concurrent children are reaped exactly once
  * process-table exhaustion is reported and every zombie is reclaimed
  * a parent that exits first leaves a running orphan that is reaped
  * the shell SPAWN command loads PEXE and ELF64 files from C:
  * KILL of a parent blocked in WAIT orphans its child cleanly
  * pages and process slots return to the baseline (no leaks)
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, report


def send_command(session: QemuSession, command: str, expect: str | None = None,
                 timeout: float = 25.0, delay: float = 0.05) -> str:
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


def wait_for(session: QemuSession, needle: str, timeout: float = 25.0) -> str:
    return session.wait_for_serial(needle, timeout=timeout)


def free_pages(session: QemuSession) -> int | None:
    chunk = send_command(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
    return int(match.group(1)) if match else None


def started_pid(chunk: str, name: str) -> int | None:
    match = re.search(rf"Started {name} with PID (\d+) in ring 3", chunk)
    return int(match.group(1)) if match else None


def task_rows(chunk: str) -> dict[str, tuple[int, str, int]]:
    """Map task name -> (pid, state, parent pid) from a TASKLIST dump."""
    rows: dict[str, tuple[int, str, int]] = {}

    for line in chunk.splitlines():
        match = re.match(
            r"^([A-Z][A-Z0-9_]*)\s+(\d+)\s+([A-Z]+)\s+(\d+)\s+(\d+)\s+(.*)$",
            line)
        if not match:
            continue

        numbers = re.findall(r"\d+", match.group(6))
        ppid = int(numbers[-1]) if numbers else -1
        rows[match.group(1)] = (int(match.group(2)), match.group(3), ppid)

    return rows


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        BUILD, "pavanos.iso")
    disk = sys.argv[2] if len(sys.argv) > 2 else os.path.join(
        BUILD, "process-test.img")

    for path in (iso, disk):
        if not os.path.exists(path):
            print(f"error: file not found: {path}")
            return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, ok, detail))

    with QemuSession(iso, name="process",
                     extra_args=("-drive",
                                 f"file={os.path.basename(disk)},format=raw,"
                                 "if=ide,index=0")) as session:
        boot = wait_for(session, "C:\\>", timeout=90)
        user_line = next((l for l in boot.splitlines()
                          if l.startswith("User mode:")), "")
        check("boot reports ring 3 and the PEXE/ELF64 program counts",
              "ring 3" in user_line and "int 0x80" in user_line
              and re.search(r"\b\d+ user programs \(\d+ PEXE, \d+ ELF64\)",
                            user_line) is not None,
              user_line or "missing")

        baseline = free_pages(session)

        chunk = send_command(session, "run", "Usage: RUN")
        names = ("SPAWNTEST", "WAITTEST", "CHILDSLEEP", "CHILDFAIL",
                 "MULTICHILD", "ORPHANTEST", "REAPTEST", "CHILDSLEEPELF")
        check("RUN lists every process-management demo",
              all(name in chunk for name in names),
              " ".join(name for name in names if name not in chunk))

        # --- SPAWN + WAIT ------------------------------------------------
        chunk = send_command(session, "run spawntest", "SPAWNTEST: OK",
                             timeout=30)
        parent = re.search(r"SPAWNTEST: pid (\d+) ppid (\d+)", chunk)
        child = re.search(r"SPAWNTEST: child PID (\d+)", chunk)

        check("SPAWN returns a child pid",
              started_pid(chunk, "SPAWNTEST") is not None and child is not None
              and int(child.group(1)) >= 2,
              f"parent={parent.group(1) if parent else None} "
              f"child={child.group(1) if child else None}")
        check("the child knows its own parent",
              parent is not None and parent.group(2) == "1",
              parent.group(0) if parent else "missing")
        check("the child reports the spawning process as its parent",
              parent is not None and child is not None
              and f"CHILDSLEEP: pid {child.group(1)} ppid {parent.group(1)}"
              in chunk, "")
        check("WAIT returns the child pid and status 0",
              child is not None and
              f"SPAWNTEST: wait returned {child.group(1)} status 0" in chunk,
              "")
        check("the parent exits with status 0",
              parent is not None and
              f"[{parent.group(1)}] SPAWNTEST exited with status 0" in chunk,
              "")

        # --- TASKLIST parent column --------------------------------------
        chunk = send_command(session, "run spawntest", "SPAWNTEST: waiting",
                             timeout=20)
        parent_pid = started_pid(chunk, "SPAWNTEST")
        listing = send_command(session, "tasklist", "KERNEL", timeout=10)
        header = next((l for l in listing.splitlines()
                       if "Image Name" in l), "")
        rows = task_rows(listing)
        child_row = rows.get("CHILDSLEEP")
        check("TASKLIST has a parent PID column",
              "PPID" in header, header or "missing")
        check("TASKLIST shows the parent of a running child",
              parent_pid is not None and child_row is not None
              and child_row[2] == parent_pid,
              f"row={child_row} parent={parent_pid}")
        wait_for(session, "SPAWNTEST: OK", timeout=20)

        # --- WAIT rules ---------------------------------------------------
        chunk = send_command(session, "run waittest", "WAITTEST: OK",
                             timeout=35)
        check("WAIT with WNOHANG returns 0 while the child runs",
              "WAITTEST: WNOHANG returned 0" in chunk, "")
        check("a blocking WAIT returns the pid and status 0",
              "WAITTEST: blocking wait returned" in chunk
              and "WAITTEST: status 0" in chunk, "")
        check("wait-any collects a second child with status 3",
              "WAITTEST: wait-any returned" in chunk
              and "WAITTEST: status 3" in chunk, "")
        check("an ELF64 child receives argc and argv from SPAWN",
              "CHILDSLEEPELF: argc=3" in chunk
              and "CHILDSLEEPELF: argv[1]=alpha" in chunk
              and "CHILDSLEEPELF: argv[2]=beta" in chunk, "")
        check("WAIT on a pid that is not a child fails with ECHILD",
              "WAITTEST: non-child wait returned -10" in chunk, "")
        check("WAIT twice for the same child fails with ECHILD",
              "WAITTEST: double wait returned -10" in chunk, "")
        check("WAIT with an invalid pid fails with EINVAL",
              "WAITTEST: bad pid returned -22" in chunk, "")
        check("WAITTEST exits with status 0",
              "WAITTEST exited with status 0" in chunk, "")

        # --- multiple children -------------------------------------------
        chunk = send_command(session, "run multichild", "MULTICHILD: OK",
                             timeout=30)
        pids = re.search(r"MULTICHILD: child PIDs((?: \d+){3})", chunk)
        reaps = re.findall(r"MULTICHILD: reaped (\d+) status 0", chunk)
        check("MULTICHILD runs three children at once",
              pids is not None and len(pids.group(1).split()) == 3,
              pids.group(1) if pids else "missing")
        check("wait-any reaps every child exactly once with status 0",
              len(reaps) == 3 and len(set(reaps)) == 3, f"reaps={reaps}")

        # --- exhaustion and zombie reaping -------------------------------
        chunk = send_command(session, "run reaptest", "REAPTEST: OK",
                             timeout=60)
        check("eight spawn/wait cycles complete",
              "REAPTEST: 8 children reaped" in chunk, "")
        check("process-table exhaustion is reported cleanly",
              "REAPTEST: table full reported" in chunk, "")
        check("WAIT reclaims every zombie after exhaustion",
              "REAPTEST: all zombies reaped" in chunk, "")
        after_reap = free_pages(session)
        check("spawn/wait cycles return every page",
              baseline is not None and after_reap == baseline,
              f"before={baseline} after={after_reap}")

        listing = send_command(session, "tasklist", "KERNEL", timeout=10)
        check("no terminated process is left after REAPTEST",
              "TERMINATED" not in listing, "")

        # --- orphans ------------------------------------------------------
        chunk = send_command(session, "run orphantest",
                             "ORPHANTEST: exiting, the child keeps running",
                             timeout=20)
        orphan = re.search(r"ORPHANTEST: child PID (\d+)", chunk)
        orphan_pid = orphan.group(1) if orphan else None
        text = wait_for(session, "ORPHANTEST exited with status 0", timeout=10)
        check("the parent exits while the child is still running",
              orphan_pid is not None
              and "ORPHANTEST exited with status 0" in text, "")

        if orphan_pid is not None:
            text = wait_for(session,
                            f"CHILDSLEEP: pid {orphan_pid} ppid 0 sleeping",
                            timeout=10)
            check("the orphan keeps running with no parent",
                  f"CHILDSLEEP: pid {orphan_pid} ppid 0 sleeping" in text, "")

            text = wait_for(
                session, f"[{orphan_pid}] CHILDSLEEP exited with status 0",
                timeout=25)
            check("the kernel reaps the orphan when it exits",
                  f"[{orphan_pid}] CHILDSLEEP exited with status 0" in text, "")
            time.sleep(0.4)

        after_orphan = free_pages(session)
        check("orphan cleanup returns every page",
              baseline is not None and after_orphan == baseline,
              f"before={baseline} after={after_orphan}")

        # --- shell SPAWN of files ----------------------------------------
        chunk = send_command(session, "spawn \\childsleep.pex",
                             "CHILDSLEEP exited with status 0", timeout=25)
        check("SPAWN runs a PEXE file from C:",
              started_pid(chunk, "CHILDSLEEP") is not None
              and "CHILDSLEEP: exiting 0" in chunk, "")

        chunk = send_command(session, "spawn \\elfargs.elf one two",
                             "ELFARGS: OK", timeout=20)
        check("SPAWN passes arguments to an ELF64 file from C:",
              "ELFARGS: argc=3" in chunk and "ARGV[1]=one" in chunk
              and "ARGV[2]=two" in chunk, "")

        chunk = send_command(session, "spawn \\badexec.txt",
                             "not a PEXE or ELF executable", timeout=10)
        check("SPAWN rejects a file that is not an executable",
              "not a PEXE or ELF executable" in chunk, "")
        chunk = send_command(session, "spawn nosuch",
                             "cannot find the file specified", timeout=10)
        check("SPAWN reports a missing program",
              "cannot find the file specified" in chunk, "")
        chunk = send_command(session, "spawn", "Usage: SPAWN", timeout=10)
        check("SPAWN without a name prints its usage", "Usage: SPAWN" in chunk,
              "")

        # --- KILL of a parent blocked in WAIT -----------------------------
        chunk = send_command(session, "run spawntest", "SPAWNTEST: waiting",
                             timeout=20)
        parent_pid = started_pid(chunk, "SPAWNTEST")
        child_match = re.search(r"SPAWNTEST: child PID (\d+)", chunk)
        child_pid = int(child_match.group(1)) if child_match else None
        check("a waiting parent and its child are both visible",
              parent_pid is not None and child_pid is not None,
              f"parent={parent_pid} child={child_pid}")

        if parent_pid is not None:
            chunk = send_command(session, f"kill {parent_pid}",
                                 "Terminated process", timeout=10)
            check("KILL terminates a parent blocked in WAIT",
                  f"Terminated process {parent_pid}." in chunk, "")

        listing = send_command(session, "tasklist", "KERNEL", timeout=10)
        rows = task_rows(listing)
        orphan_row = rows.get("CHILDSLEEP")
        check("killing the parent orphans the running child",
              child_pid is not None and orphan_row is not None
              and orphan_row[0] == child_pid and orphan_row[2] == 0,
              f"row={orphan_row}")
        check("the killed parent disappears from TASKLIST",
              parent_pid is not None and "SPAWNTEST" not in rows, "")

        if child_pid is not None:
            text = wait_for(
                session, f"[{child_pid}] CHILDSLEEP exited with status 0",
                timeout=25)
            check("the orphaned child finishes and is reaped",
                  f"[{child_pid}] CHILDSLEEP exited with status 0" in text, "")

        # --- regressions ---------------------------------------------------
        chunk = send_command(session, "run hello", "HELLO exited with status 0",
                             timeout=15)
        check("RUN still starts a PEXE program",
              "HELLO: hello from ring 3" in chunk, "")
        chunk = send_command(session, "run elfhello",
                             "ELFHELLO exited with status 0", timeout=15)
        check("RUN still starts an ELF64 program",
              "ELFHELLO: hello from ELF64" in chunk, "")

        final_free = free_pages(session)
        check("the whole suite leaves the page count flat",
              baseline is not None and final_free == baseline,
              f"before={baseline} after={final_free}")
        listing = send_command(session, "tasklist", "KERNEL", timeout=10)
        check("no terminated process is left at the end",
              "TERMINATED" not in listing, "")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
