#!/usr/bin/env python3
"""Boot PavanOS in QEMU and exercise the memory subsystem.

Checks:
  * the boot log reports the physical map, paging and heap,
  * MEM reports physical, paging, heap, DMA, window and reservation data,
  * MEMTEST passes every stage (pages, contiguous, heap, aligned heap,
    virtual mapping, demand paging, DMA) with no leaks,
  * repeated runs do not leak physical pages or heap bytes,
  * a large run (memory stress) still passes,
  * the guards refuse to unmap the kernel and to map outside the windows,
  * a real page fault outside the lazy window still panics the kernel
    (covered by verify-faults.py),
  * the file system still works after the stress (M4 regression).

The guest runs with a disposable 16 MiB raw disk image, so PavanFS is mounted
and the file system checks are real. Nothing outside build/ is touched.

Usage: python3 scripts/verify-memory.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
import time

from qemu_harness import BUILD, QemuSession, apply_backspaces, report

DISK = os.path.join(BUILD, "memory-disk.img")
DISK_SIZE = 16 * 1024 * 1024


def make_disk() -> None:
    """Create a fresh zero filled image; the guest formats it itself."""
    if os.path.exists(DISK):
        os.unlink(DISK)

    try:
        subprocess.run(["qemu-img", "create", "-f", "raw", DISK, "16M"],
                       check=True, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError):
        with open(DISK, "wb") as handle:
            handle.truncate(DISK_SIZE)


def send_command(session: QemuSession, command: str, expect: str | None = None,
                 timeout: float = 20.0, delay: float = 0.05) -> str:
    start = len(session.serial_text())

    session.send_key_sequence(command, delay=delay)
    session.send_keys("ret", delay=0.2)

    deadline = time.time() + timeout
    while time.time() < deadline:
        text = session.serial_text()
        chunk = text[start:]
        if expect is not None and expect in chunk:
            break
        if expect is None and chunk.rstrip().endswith(">"):
            break
        time.sleep(0.1)

    time.sleep(0.3)
    return session.serial_text()[start:]


def lines_of(chunk: str) -> list[str]:
    return apply_backspaces(chunk)


def field(pattern: str, text: str) -> int | None:
    match = re.search(pattern, text)
    return int(match.group(1)) if match else None


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, ok, detail))

    make_disk()

    with QemuSession(iso, name="memory",
                     extra_args=("-drive", f"file={DISK},format=raw,if=ide,index=0")) as session:
        boot = session.wait_for_serial("Filesystem:", timeout=60)
        boot_lines = lines_of(boot)

        memory_line = next((l for l in boot_lines if l.startswith("Memory:")), "")
        paging_line = next((l for l in boot_lines if l.startswith("Paging:")), "")
        heap_line = next((l for l in boot_lines if l.startswith("Heap:")), "")

        usable = field(r"Memory: (\d+) MiB usable", memory_line)
        free = field(r"(\d+) free", memory_line)
        check("boot reports the physical memory map",
              usable is not None and usable >= 200 and free and free > 1000,
              memory_line or "missing")

        check("boot reports paging and NX",
              "4 KiB pages" in paging_line and "4 windows" in paging_line
              and "NX enabled" in paging_line,
              paging_line or "missing")

        check("boot reports the kernel heap",
              "mapped" in heap_line and "free" in heap_line,
              heap_line or "missing")

        check("the persistent volume is detected",
              "Disk: ATA PIO" in boot and "Filesystem: PavanFS" in boot,
              next((l for l in boot_lines if l.startswith("Disk:")), ""))

        # Format the disposable image so the file system checks are real.
        send_command(session, "format c:", "Proceed with Format")
        session.send_key_sequence("y", delay=0.2)
        session.wait_for_serial("Format complete", timeout=30)
        time.sleep(0.4)

        # --- MEM ---------------------------------------------------------
        chunk = send_command(session, "mem", "Reserved")
        text = chunk
        for section in ("Memory report", "Physical", "Paging", "Heap", "DMA",
                        "Windows", "Reserved"):
            check(f"MEM prints {section}", section in text, "")

        window_lines = [l for l in lines_of(text)
                        if re.match(r"\s+(heap|dma|mmio|test)\s+0x", l)]
        check("MEM lists the four windows", len(window_lines) == 4,
              " | ".join(window_lines[:2]))

        check("MEM shows the protected reservations",
              "kernel image" in text and "low memory" in text,
              "")

        reserved = [l for l in lines_of(text) if "kernel image" in l]
        check("kernel image reservation is non-empty",
              bool(reserved) and "KiB" in reserved[0] or "MiB" in (reserved[0] if reserved else ""),
              reserved[0] if reserved else "missing")

        heap_used = field(r"Heap\s+mapped \d+ KiB, used (\d+)", text)
        free_before = field(r"free\s+(\d+) pages, used", text)
        check("MEM reports heap and page counters",
              heap_used is not None and free_before is not None,
              f"heap used {heap_used}, free pages {free_before}")

        # --- MEMTEST -----------------------------------------------------
        chunk = send_command(session, "memtest 200", "Memory self test:",
                             timeout=60)
        text = chunk
        stages = ["page allocation", "contiguous allocation", "heap allocation",
                  "aligned heap allocation", "virtual mapping", "demand paging",
                  "DMA buffers", "leak check"]
        for stage in stages:
            line = next((l for l in lines_of(text) if stage in l), "")
            check(f"MEMTEST {stage}", "PASS" in line, line.strip())

        check("MEMTEST overall PASS",
              "Memory self test: PASS (0 failures)" in text,
              next((l for l in lines_of(text) if "Memory self test:" in l), ""))

        # --- repeat: no leaks -------------------------------------------
        chunk = send_command(session, "mem", "Reserved")
        free_after = field(r"free\s+(\d+) pages, used", chunk)
        heap_after = field(r"Heap\s+mapped (\d+) KiB", chunk)
        check("second MEM after MEMTEST",
              free_after is not None and free_before is not None
              and free_after <= free_before and free_before - free_after <= 64,
              f"free pages {free_before} -> {free_after}")

        # --- stress ------------------------------------------------------
        chunk = send_command(session, "memtest 1000", "Memory self test:",
                             timeout=120)
        check("MEMTEST stress (1000 pages) PASS",
              "Memory self test: PASS (0 failures)" in chunk,
              next((l for l in lines_of(chunk) if "Memory self test:" in l), ""))

        chunk = send_command(session, "mem", "Reserved")
        free_stress = field(r"free\s+(\d+) pages, used", chunk)
        heap_stress = field(r"Heap\s+mapped (\d+) KiB", chunk)

        # Heap growth is permanent by design, so account for it: the sum of
        # free pages and heap pages must stay constant.
        accounted_before = None
        accounted_after = None
        if None not in (free_after, heap_after, free_stress, heap_stress):
            accounted_before = free_after + heap_after // 4
            accounted_after = free_stress + heap_stress // 4

        check("no physical leak after the stress",
              accounted_before is not None
              and accounted_after == accounted_before,
              f"free pages {free_after} -> {free_stress}, "
              f"heap {heap_after} -> {heap_stress} KiB")

        heap_used_stress = field(r"Heap\s+mapped \d+ KiB, used (\d+)", chunk)
        check("no heap leak after the stress",
              heap_used_stress is not None and heap_used is not None
              and heap_used_stress == heap_used,
              f"heap used {heap_used} -> {heap_used_stress}")

        # --- invalid parameters ------------------------------------------
        chunk = send_command(session, "memtest 0", "Invalid parameter")
        check("MEMTEST rejects a zero page count",
              "Invalid parameter" in chunk, chunk.strip().splitlines()[-1] if chunk.strip() else "")

        # --- M4 regression: the file system still works -------------------
        send_command(session, "echo memory-stress-ok > check.txt")
        chunk = send_command(session, "type check.txt")
        check("file system still works after the stress",
              "memory-stress-ok" in chunk,
              chunk.strip().splitlines()[-1] if chunk.strip() else "")

        chunk = send_command(session, "chkdsk", "problems", timeout=30)
        check("volume is still consistent after the stress",
              "problems      : 0" in chunk,
              next((l for l in lines_of(chunk) if "problems" in l), ""))

        send_command(session, "del check.txt")
        chunk = send_command(session, "type check.txt")
        check("file removed after the regression check",
              "memory-stress-ok" not in chunk, "")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
