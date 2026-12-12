#!/usr/bin/env python3
"""Verify the PS/2 keyboard path end to end by typing into a running guest.

QEMU injects scancodes through the i8042 controller, the kernel decodes them in
the IRQ1 handler, and the shell line editor echoes the characters back on COM1.
The test replays the echo (including backspace handling), strips the "C:\\>"
prompt prefix and compares the resulting lines.

Usage: python3 scripts/verify-keyboard.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import re
import sys

from qemu_harness import BUILD, QemuSession, apply_backspaces, report

READY = "Keyboard: ready"


PROMPT = re.compile(r"^[A-Z]:\\[^>]*>")


def typed_lines(serial: str) -> list[str]:
    _, _, echoed = serial.partition(READY)
    lines = apply_backspaces(echoed.lstrip("\r\n"))
    return [PROMPT.sub("", line) for line in lines]


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    with QemuSession(iso, name="keyboard") as session:
        print("booting:", " ".join(session.command))
        serial = session.wait_for_serial(READY)
        if READY not in serial:
            print("error: kernel never reported keyboard readiness")
            print(serial)
            return 1

        # Lowercase letters, digits and space, terminated with Enter.
        session.send_key_sequence("hello 123", delay=0.08)
        session.send_keys("ret", delay=0.08)
        session.wait_for_serial("hello 123", timeout=10)

        # Backspace must remove the previous character.
        session.send_key_sequence("abc", delay=0.08)
        session.send_keys("backspace", "backspace", delay=0.08)
        session.send_keys("d", "ret", delay=0.08)

        # Shift produces uppercase and shifted symbols.
        session.send_keys("shift-h", "i", "ret", delay=0.08)
        session.send_keys("shift-2", "ret", delay=0.08)

        # Caps Lock inverts letter case until toggled again.
        session.send_keys("caps_lock", delay=0.08)
        session.send_keys("a", "b", delay=0.08)
        session.send_keys("caps_lock", delay=0.08)
        session.send_keys("c", "ret", delay=0.08)

        serial = session.wait_for_serial("ABc", timeout=10)

    lines = typed_lines(serial)
    print("echoed lines:", lines)

    def check(name: str, expected: str) -> None:
        results.append((name, expected in lines, f"expected {expected!r} in {lines}"))

    check("letters, digits and space", "hello 123")
    check("backspace editing", "ad")
    check("shift produces uppercase", "Hi")
    check("shift produces symbols", "@")
    check("caps lock toggles case", "ABc")

    results.append(("no dropped or reordered keys",
                    lines.count("hello 123") == 1,
                    f"lines={lines}"))

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
