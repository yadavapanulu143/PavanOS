#!/usr/bin/env python3
"""Verify Milestone 16: pipes, message queues and shell pipelines.

The test boots the real ISO, runs every IPC demo in ring 3, exercises all
four two-command pipeline shapes, kills a process blocked on a pipe, and checks
that repeated execution leaves no active IPC object and no steadily growing
memory use.

Usage: python3 scripts/verify-ipc.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, VERSION, QemuSession


def send_command(session: QemuSession, command: str,
                 expect: str | None = None, timeout: float = 30.0,
                 delay: float = 0.035) -> str:
    start = len(session.serial_text())

    session.send_key_sequence(command, delay=delay)
    session.send_keys("ret", delay=0.15)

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


def free_pages(session: QemuSession) -> int | None:
    chunk = send_command(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
    return int(match.group(1)) if match else None


def ipc_active(session: QemuSession) -> tuple[int, int] | None:
    chunk = send_command(session, "ipc", "Limits:")
    match = re.search(r"IPC objects: (\d+) pipes active, (\d+) queues active",
                      chunk)
    return (int(match.group(1)), int(match.group(2))) if match else None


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

    with QemuSession(iso, name="ipc") as session:
        session.wait_for_serial("C:\\>", timeout=60)

        version = send_command(session, "ver", "Version")
        check("boot reports the M16 version",
              f"PavanOS [Version {VERSION}]" in version,
              version.strip()[-120:])

        chunk = send_command(session, "run", "Usage: RUN")
        check("RUN lists the IPC demos",
              all(name in chunk for name in
                  ("PIPEDEMO", "PIPESTRESS", "PIPEBLOCK", "MQDEMO",
                   "IPCDEMO", "IPCFAIL", "PIPEIDLE")),
              chunk.strip()[-200:])

        baseline_pages = free_pages(session)

        chunk = send_command(session, "run pipedemo", "PIPEDEMO: PASS",
                             timeout=20)
        check("PIPEDEMO creates, duplicates and closes a pipe",
              "PIPEDEMO: PASS" in chunk and "FAILED" not in chunk,
              chunk.strip()[-200:])

        chunk = send_command(session, "run ipcdemo", "IPCDEMO: PASS",
                             timeout=25)
        check("IPCDEMO passes pipe and queue checks",
              "IPCDEMO: PASS" in chunk and "PIPECHILD: read 3 bytes" in chunk,
              chunk.strip()[-240:])

        chunk = send_command(session, "run mqdemo", "MQDEMO: PASS",
                             timeout=25)
        check("MQDEMO exchanges request and reply messages",
              "MQDEMO: PASS" in chunk and "MQCHILD: got 'ping'" in chunk,
              chunk.strip()[-240:])

        chunk = send_command(session, "run pipestress", "PIPESTRESS: PASS",
                             timeout=30)
        check("PIPESTRESS moves 16 KiB through a pipe",
              "PIPESTRESS: PASS" in chunk and
              "PIPEDRAIN: 16384 bytes" in chunk,
              chunk.strip()[-240:])

        chunk = send_command(session, "run pipeblock", "PIPEBLOCK: PASS",
                             timeout=30)
        check("PIPEBLOCK blocks a writer until the reader drains",
              "PIPEBLOCK: PASS" in chunk and
              "PIPEDRAIN: 8192 bytes" in chunk,
              chunk.strip()[-240:])

        chunk = send_command(session, "run ipcfail", "IPCFAIL: PASS",
                             timeout=20)
        check("IPCFAIL rejects bad descriptors, pointers and sizes",
              "IPCFAIL: PASS" in chunk and "FAILED" not in chunk,
              chunk.strip()[-260:])

        chunk = send_command(session, "pipeproducer | pipecat",
                             "PIPECAT: 17 bytes", timeout=30)
        check("program | program uses a real pipe",
              all(line in chunk for line in ("alpha", "beta", "gamma"))
              and "PIPECAT: 17 bytes" in chunk,
              chunk.strip()[-260:])

        chunk = send_command(session, "help | find RUN", "RUN ", timeout=20)
        check("builtin | builtin captures output",
              "RUN           Starts a user program" in chunk
              and "BOOTINFO" not in chunk,
              chunk.strip()[-240:])

        chunk = send_command(session, "dir | find .", "<DIR>", timeout=20)
        check("DIR | FIND filters directory output",
              "<DIR>" in chunk and "README.TXT" in chunk,
              chunk.strip()[-240:])

        chunk = send_command(session, "help | pipecat", "PIPECAT:", timeout=30)
        check("builtin | program feeds the capture through a pipe",
              "Provides help information" in chunk and "PIPECAT:" in chunk,
              chunk.strip()[-260:])

        chunk = send_command(session, "pipeproducer | find beta", "beta",
                             timeout=30)
        check("program | builtin reads the pipe",
              "beta" in chunk and "alpha" not in chunk,
              chunk.strip()[-240:])

        chunk = send_command(session, "run pipeidle", "PIPEIDLE: pid",
                             timeout=20)
        match = re.search(r"PIPEIDLE: pid (\d+) waiting", chunk)
        check("PIPEIDLE blocks in a pipe read", match is not None,
              chunk.strip()[-160:])

        if match:
            pid = match.group(1)
            chunk = send_command(session, f"kill {pid}", "Terminated process")
            check("KILL terminates a pipe-blocked process",
                  "Terminated process" in chunk, chunk.strip()[-160:])

            time.sleep(0.5)
            active = ipc_active(session)
            check("KILL releases the blocked pipe",
                  active == (0, 0), f"active={active}")
            check("no user process survives KILL", no_user_processes(session))

        if baseline_pages is not None:
            warm = free_pages(session)

            for _ in range(3):
                send_command(session, "run pipedemo", "PIPEDEMO: PASS",
                             timeout=20)

            after = free_pages(session)
            check("repeated launches keep physical memory stable",
                  warm is not None and after is not None
                  and abs(after - warm) <= 4,
                  f"warm={warm} after={after}")

        active = ipc_active(session)
        check("all IPC objects are released",
              active == (0, 0), f"active={active}")
        check("no user process remains", no_user_processes(session))

        chunk = send_command(session, "run hello", "HELLO", timeout=20)
        check("existing PEXE still runs", "HELLO" in chunk,
              chunk.strip()[-160:])

        chunk = send_command(session, "run elfhello", "ELFHELLO", timeout=20)
        check("existing ELF64 image still runs", "ELFHELLO" in chunk,
              chunk.strip()[-160:])

    failures = 0
    for name, ok, detail in results:
        status = "ok" if ok else "FAIL"
        print(f"{status:4} {name}")
        if not ok and detail:
            print(f"     {detail}")
        if not ok:
            failures += 1

    print(f"\n{len(results) - failures}/{len(results)} checks passed")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
