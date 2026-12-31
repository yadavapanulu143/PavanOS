#!/usr/bin/env python3
"""Verify the ACPI power paths: POWER, REBOOT and SHUTDOWN.

QEMU is the only machine used here.  A reboot must bring the kernel banner
back (a hang would leave the prompt dead), and a shutdown must really end the
QEMU process: the script fails when QEMU keeps running after S5, because that
would mean the driver claimed a power-off it did not perform.

Usage: python3 scripts/verify-power.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import sys
import time

from qemu_harness import BUILD, QemuSession, apply_backspaces, report

PROMPT = "C:\\>"
BANNER = "Operating System successfully started"

# A real reset must actually reset the machine, so this session drops the
# harness default -no-reboot and boots the way a user's machine would.
REBOOT_BASE = [
    "-m", "256M", "-smp", "2", "-machine", "pc", "-vga", "std",
    "-k", "en-us", "-display", "none",
]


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


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, bool(ok), detail))

    # ------------------------------------------------------------ POWER info
    with QemuSession(iso, name="power-info") as session:
        session.wait_for_serial(PROMPT, timeout=90)

        chunk = run(session, "power", "Sources")
        text = "\n".join(apply_backspaces(chunk))

        check("POWER reports the shutdown path",
              "Shutdown" in text and "ACPI" in text,
              next((l for l in text.splitlines() if "Shutdown" in l), ""))
        check("POWER reports the reset path",
              "Reset" in text,
              next((l for l in text.splitlines() if "Reset" in l), ""))
        check("POWER names both commands",
              "SHUTDOWN" in text and "REBOOT" in text, "SHUTDOWN / REBOOT")

        chunk = run(session, "help shutdown", "Powers the machine off")
        check("HELP documents SHUTDOWN",
              "Powers the machine off" in chunk, "HELP SHUTDOWN")

        chunk = run(session, "help reboot", "Restarts the machine")
        check("HELP documents REBOOT",
              "Restarts the machine" in chunk, "HELP REBOOT")

    # --------------------------------------------------------------- REBOOT
    with QemuSession(iso, name="power-reboot",
                     base_args=REBOOT_BASE) as session:
        session.wait_for_serial(PROMPT, timeout=90)
        before = session.serial_text().count(BANNER)

        chunk = run(session, "reboot", "Restarting", timeout=40)
        check("REBOOT reports the request",
              "Restarting" in chunk,
              next((l for l in apply_backspaces(chunk) if "Restart" in l), ""))

        # A real reset replays the whole boot: the banner has to appear again,
        # and then a new prompt, which is what proves the shell came back.
        deadline = time.time() + 150.0
        while time.time() < deadline:
            if session.serial_text().count(BANNER) > before:
                break
            time.sleep(0.5)

        after = session.serial_text().count(BANNER)

        check("REBOOT brings the kernel banner back", after > before,
              f"{before} -> {after} banners")

        deadline = time.time() + 90.0
        while time.time() < deadline:
            if session.serial_text().rstrip().endswith(">"):
                break
            time.sleep(0.5)

        chunk = run(session, "ver", "Version")
        check("the shell works after the reboot", "Version" in chunk, "VER")

    # ------------------------------------------------------------- SHUTDOWN
    with QemuSession(iso, name="power-off") as session:
        session.wait_for_serial(PROMPT, timeout=90)

        chunk = run(session, "shutdown", "Shutting down", timeout=40)
        check("SHUTDOWN reports the request",
              "Shutting down" in chunk,
              next((l for l in apply_backspaces(chunk) if "Shutting" in l), ""))

        deadline = time.time() + 60.0
        while time.time() < deadline:
            if session.proc is not None and session.proc.poll() is not None:
                break
            time.sleep(0.25)

        exited = session.proc is not None and session.proc.poll() is not None
        serial = session.serial_text()

        check("SHUTDOWN powers the machine off",
              exited, f"qemu exit status {session.proc.poll() if exited else 'running'}")
        check("SHUTDOWN never claims a power-off it did not perform",
              exited or "still running" in serial,
              next((l for l in serial.splitlines() if "halted" in l), "halted"))

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
