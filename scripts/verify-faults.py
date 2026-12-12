#!/usr/bin/env python3
"""Verify that kernel faults are reported instead of silently rebooting.

Boots the fault-injection builds (PAVANOS_FAULT_TEST=3 and =14), which raise a
breakpoint or touch an unmapped address after the banner. Each kernel must
print an exception dump, halt, and never boot a second time.

Usage: python3 scripts/verify-faults.py [breakpoint.iso] [pagefault.iso]
"""

from __future__ import annotations

import os
import sys
import time

from qemu_harness import BUILD, QemuSession, report


def run_case(name: str, iso: str, vector: int, title: str,
             require_cr2: bool) -> list[tuple[str, bool, str]]:
    if not os.path.exists(iso):
        return [(f"{name}: ISO present", False, f"missing {iso}")]

    results: list[tuple[str, bool, str]] = []

    with QemuSession(iso, name=name) as session:
        print("booting:", " ".join(session.command))
        session.wait_for_serial("System halted", timeout=45)

        # Give a broken kernel time to triple-fault and reboot.
        time.sleep(3)
        serial = session.serial_text()
        alive = session.proc is not None and session.proc.poll() is None

    header = f"KERNEL EXCEPTION {vector}: {title}"
    results.append((f"{name}: handler reports {title}",
                    header in serial,
                    next((line for line in serial.splitlines() if "EXCEPTION" in line), "")))
    results.append((f"{name}: dump shows faulting RIP and CS",
                    "RIP=0x" in serial and " CS=0x" in serial,
                    next((line for line in serial.splitlines() if "RIP=" in line), "")))
    results.append((f"{name}: dump shows stack pointer",
                    "RSP=0x" in serial,
                    next((line for line in serial.splitlines() if "RSP=" in line), "")))
    if require_cr2:
        results.append((f"{name}: page fault reports CR2",
                        "CR2=0x" in serial,
                        next((line for line in serial.splitlines() if "CR2=" in line), "")))
    results.append((f"{name}: halts instead of rebooting",
                    serial.count("PAVANOS") == 1 and "System halted" in serial,
                    f"banner count={serial.count('PAVANOS')}"))
    results.append((f"{name}: QEMU still running (no triple fault)", alive,
                    f"process alive={alive}"))

    print(f"--- {name} output ---")
    print(serial.strip()[-400:])
    print()

    return results


def main() -> int:
    breakpoint_iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "fault", "pavanos.iso")
    pagefault_iso = sys.argv[2] if len(sys.argv) > 2 else os.path.join(BUILD, "fault-pf", "pavanos.iso")

    results = run_case("breakpoint", breakpoint_iso, 3, "Breakpoint", require_cr2=False)
    results += run_case("page-fault", pagefault_iso, 14, "Page Fault", require_cr2=True)

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
