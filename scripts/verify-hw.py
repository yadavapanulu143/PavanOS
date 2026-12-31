#!/usr/bin/env python3
"""Verify M18 hardware discovery, ACPI, drivers, ATA, AHCI detection and USB HID.

QEMU is the only hardware used here.  The script never writes a physical disk:
the ATA and USB images are disposable files under build/.
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, apply_backspaces, kernel_version, report

PROMPT = "C:\\>"
USB_IMAGE = os.path.join(BUILD, "hw-usb.img")


def run(session: QemuSession, command: str, expect: str | None = None,
        timeout: float = 20.0, delay: float = 0.15) -> str:
    start = len(session.serial_text())

    session.send_key_sequence(command, delay=delay)
    session.send_keys("ret", delay=0.25)

    deadline = time.time() + timeout
    while time.time() < deadline:
        text = session.serial_text()
        if expect is not None and expect in text[start:]:
            break
        if expect is None and text[start:].rstrip().endswith(">"):
            break
        time.sleep(0.1)

    time.sleep(0.35)
    return session.serial_text()[start:]


def lines_of(chunk: str) -> str:
    return "\n".join(apply_backspaces(chunk))


def wait_for(session: QemuSession, text: str, timeout: float = 10.0) -> str:
    deadline = time.time() + timeout

    while time.time() < deadline:
        serial = session.serial_text()

        if text in serial:
            return serial
        time.sleep(0.1)

    return session.serial_text()


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")

    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    os.makedirs(BUILD, exist_ok=True)
    with open(USB_IMAGE, "wb") as handle:
        handle.truncate(16 * 1024 * 1024)

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, bool(ok), detail))

    # ---------------------------------------------------------- PC + BIOS
    with QemuSession(iso, name="hw-pc") as session:
        session.wait_for_serial(PROMPT, timeout=90)
        serial = session.serial_text()

        check("PCI enumeration reports devices", "PCI: 6 devices" in serial,
              next((l for l in serial.splitlines() if l.startswith("PCI:")), ""))

        chunk = run(session, "ver", "Version")
        check("boot reports the release version",
              f"Version {kernel_version()}" in chunk, chunk.strip()[-80:])
        check("ACPI discovers the RSDT", "ACPI: RSDT" in serial,
              next((l for l in serial.splitlines() if l.startswith("ACPI:")), ""))
        check("ACPI discovers the MADT", "local APIC" in serial,
              next((l for l in serial.splitlines() if l.startswith("ACPI:")), ""))

        chunk = run(session, "acpi", "Access")
        check("ACPI command shows the RSDP and root table",
              "RSDP" in chunk and "Root table" in chunk, "RSDP / RSDT")
        check("ACPI command shows MADT CPU data",
              "local APIC" in chunk and "I/O APIC" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "MADT" in l), ""))

        chunk = run(session, "pci", "PCI devices")
        check("PCI command lists the host bridge",
              "Bridge (host)" in chunk and "8086" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "Bridge" in l), ""))

        chunk = run(session, "drivers", "States:")
        check("driver registry contains the ACPI and xHCI drivers",
              "acpi" in chunk and "xhci" in chunk, "acpi / xhci")
        check("ACPI driver is active", "acpi" in chunk and "active" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "acpi" in l), ""))
        check("missing ATA device is reported as a failed probe",
              "ata-pio" in chunk and "failed" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "ata-pio" in l), ""))

        chunk = run(session, "hwinfo", "Keyboard")
        check("HWINFO reports firmware, PCI and ACPI",
              "Firmware" in chunk and "PCI" in chunk and "ACPI" in chunk,
              "firmware / PCI / ACPI")
        check("HWINFO reports PS/2 plus USB HID keyboard support",
              "PS/2, USB HID boot protocol" in chunk, "keyboard line")

        chunk = run(session, "power", "Sources")
        check("POWER reports the ACPI shutdown and reset paths",
              "Shutdown" in chunk and "Reset" in chunk and "ACPI" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "Shutdown" in l), ""))

        chunk = run(session, "nvme", "Status")
        check("NVME reports no controller on a machine without one",
              "no such device" in chunk or "not present" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "Status" in l), ""))

        chunk = run(session, "drivers", "States:")
        check("the NVMe driver is registered",
              "nvme" in chunk, next((l for l in lines_of(chunk).splitlines() if l.startswith("nvme")), ""))

        chunk = run(session, "devices", "Block devices")
        check("DEVICES combines PCI and block information",
              "PCI devices" in chunk and "Block devices" in chunk,
              "PCI + block devices")

    # ---------------------------------------------------------- Q35 AHCI
    with QemuSession(iso, name="hw-q35", extra_args=("-machine", "q35")) as session:
        session.wait_for_serial(PROMPT, timeout=90)

        chunk = run(session, "hwinfo", "AHCI/SATA")
        check("Q35 AHCI controller is detected",
              "AHCI/SATA       1 controller (driver not implemented)" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "AHCI" in l), ""))

        chunk = run(session, "drivers", "States:")
        check("AHCI is matched but not claimed as a working driver",
              "ahci" in chunk and "matched" in chunk and "active" not in
              next((l for l in lines_of(chunk).splitlines() if l.startswith("ahci")), ""),
              next((l for l in lines_of(chunk).splitlines() if l.startswith("ahci")), ""))

        chunk = run(session, "pci 00:1f.2", "AHCI/SATA")
        check("PCI detail marks AHCI as not implemented",
              "AHCI/SATA (not implemented)" in chunk, "AHCI detail line")

    # ---------------------------------------------------------- USB keyboard
    with QemuSession(iso, name="hw-hid",
                     extra_args=("-device", "qemu-xhci,id=xhci",
                                 "-device", "usb-kbd,bus=xhci.0")) as session:
        session.wait_for_serial(PROMPT, timeout=90)
        serial = session.serial_text()

        check("USB HID boot keyboard is detected",
              "USB: 1 HID keyboard" in serial,
              next((l for l in serial.splitlines() if "HID keyboard" in l), ""))

        chunk = run(session, "usbinfo 0", "HID keyboard")
        check("USBINFO describes the HID keyboard",
              "class 3 (human interface)" in chunk and "protocol 01" in chunk,
              "HID interface")
        check("USBINFO shows the HID state",
              "State           ready" in chunk, "HID ready")

        # Type through QEMU's USB keyboard; the shell must echo and run it.
        chunk = run(session, "hwinfo", "Hardware summary", delay=0.2)
        check("USB HID input reaches the shell", "Hardware summary" in chunk,
              "typed hwinfo")

        chunk = run(session, "usbinfo 0", "HID keyboard")
        match = re.search(r"Reports\s+(\d+), keys (\d+), errors (\d+)", chunk)

        check("USB HID reports and key counts are recorded",
              match is not None and int(match.group(1)) > 0 and
              int(match.group(2)) > 0,
              match.group(0) if match else "no HID counters")

        # The background USBHID task must feed a ring 3 SYS_READ as well.
        chunk = run(session, "run blockread", "BLOCKREAD: pid", delay=0.2)
        start = len(session.serial_text())

        session.send_key_sequence("usb", delay=0.2)
        session.send_keys("ret", delay=0.2)
        chunk = wait_for(session, "BLOCKREAD: woke", timeout=5)
        check("USB HID input wakes a ring 3 reader",
              "BLOCKREAD: woke with 'usb' (3 bytes)" in chunk,
              chunk[chunk.find("BLOCKREAD: woke"):][:80])

    # ---------------------------------------------------------- USB storage
    with QemuSession(iso, name="hw-usb",
                     extra_args=("-device", "qemu-xhci,id=xhci",
                                 "-device", "usb-storage,bus=xhci.0,drive=stick",
                                 "-drive",
                                 f"file={USB_IMAGE},format=raw,if=none,id=stick")) as session:
        session.wait_for_serial(PROMPT, timeout=90)
        serial = session.serial_text()

        check("USB mass storage is enumerated",
              "USB: 1 device" in serial and "QEMU" in serial,
              next((l for l in serial.splitlines() if l.startswith("USB: QEMU")), ""))

        chunk = run(session, "devices", "USB devices")
        check("DEVICES lists the USB mass-storage volume",
              "usb0" in chunk and "mass storage" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "usb0" in l), ""))

        chunk = run(session, "drivers", "States:")
        check("USB storage driver is active",
              "usb-storage" in chunk and "active" in chunk,
              next((l for l in lines_of(chunk).splitlines() if "usb-storage" in l), ""))

    return report(results)


if __name__ == "__main__":
    raise SystemExit(main())
