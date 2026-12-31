#!/usr/bin/env python3
"""Boot PavanOS in QEMU and drive the CMD-style shell over the keyboard.

Checks:
  * the C:\\> prompt appears after boot,
  * HELP lists every command, VER/ECHO/ECHO. behave like CMD,
  * DIR lists the in-memory tree, CD moves, CD .. and CD \\ navigate,
  * CD reports CMD-style errors for missing paths and files,
  * CLS clears the VGA text buffer (checked through pmemsave),
  * unknown commands and over-long lines are rejected without damage,
  * empty input is ignored, EXIT stops the interpreter and leaves the kernel idle.

Usage: python3 scripts/verify-shell.py [path/to/pavanos.iso]
"""

from __future__ import annotations

import os
import sys
import time

from qemu_harness import (BUILD, VERSION, QemuSession, apply_backspaces,
                          report)

PROMPT_ROOT = "C:\\>"

HELP_SUMMARIES = [
    ("ACPI", "Shows read-only ACPI table discovery."),
    ("ATA", "Shows the ATA PIO drives and identify data."),
    ("BOOTINFO", "Shows how PavanOS was booted and what the screen is."),
    ("CD", "Displays the name of or changes the current directory."),
    ("CHKDSK", "Checks the PavanFS volume for consistency problems."),
    ("CLS", "Clears the screen."),
    ("COPY", "Copies one file to another location."),
    ("DEL", "Deletes one file."),
    ("DIR", "Displays a list of files and subdirectories."),
    ("DEVICES", "Lists PCI, ATA, block and USB hardware devices."),
    ("DISKS", "Lists block devices, their bus and read-only state."),
    ("DRIVERS", "Lists registered drivers and their bound devices."),
    ("ECHO", "Displays messages or writes them to a file."),
    ("EXEC", "Loads a PEXE or ELF64 executable from a file."),
    ("EXIT", "Quits the command interpreter."),
    ("FIND", "Prints lines from a pipeline containing text."),
    ("FORMAT", "Formats drive C: and destroys all data on it."),
    ("HELP", "Provides help information for PavanOS commands."),
    ("HWINFO", "Shows a compact hardware summary."),
    ("IPC", "Displays pipe and message queue statistics."),
    ("KILL", "Terminates a task by process id."),
    ("MD", "Creates a directory."),
    ("MEM", "Displays physical and virtual memory statistics."),
    ("MEMTEST", "Runs the kernel memory self test."),
    ("MOUNT", "Lists volumes or mounts one as C:."),
    ("MOVE", "Moves a file or renames a directory."),
    ("NVME", "Shows the NVMe controller and its namespace."),
    ("PCI", "Lists PCI devices or shows one device in detail."),
    ("POWER", "Shows the shutdown and reset paths."),
    ("RD", "Removes an empty directory."),
    ("REBOOT", "Restarts the machine through ACPI."),
    ("REN", "Renames a file."),
    ("RUN", "Starts a user program in ring 3."),
    ("SCHED", "Displays scheduler statistics."),
    ("SHUTDOWN", "Powers the machine off through ACPI S5."),
    ("SPAWN", "Starts a user program and returns its PID."),
    ("START", "Starts a kernel task, or lists the task names."),
    ("TASKLIST", "Displays the running tasks."),
    ("TYPE", "Displays the contents of a text file."),
    ("UNMOUNT", "Unmounts drive C: without changing the volume."),
    ("USB", "Lists USB devices and storage volumes."),
    ("USBINFO", "Shows one USB device and its controller."),
    ("USERINFO", "Shows ring 3 privilege and address space state."),
    ("VER", "Displays the PavanOS version."),
]

HELP_LINES = [f"{name:<14}{summary}" for name, summary in HELP_SUMMARIES]


def send_command(session: QemuSession, command: str, expect: str | None = None,
                 timeout: float = 15.0, delay: float = 0.06,
                 hold: float | None = None) -> str:
    """Type a command, press Enter and return the new serial output."""
    start = len(session.serial_text())

    session.send_key_sequence(command, delay=delay, hold=hold)
    session.send_keys("ret", delay=0.2)

    deadline = time.time() + timeout
    while time.time() < deadline:
        text = session.serial_text()
        if expect is not None and expect in text[start:]:
            break
        if expect is None and text[start:].rstrip().endswith(">"):
            break
        time.sleep(0.1)

    time.sleep(0.3)
    return session.serial_text()[start:]


def output_lines(chunk: str) -> list[str]:
    """Replay echoed output into committed lines."""
    return [line for line in apply_backspaces(chunk)]


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    if not os.path.exists(iso):
        print(f"error: ISO not found: {iso}")
        return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, bool(ok), detail))

    with QemuSession(iso, name="shell") as session:
        print("booting:", " ".join(session.command))
        session.wait_for_serial(PROMPT_ROOT, timeout=60)

        boot = session.serial_text()
        check("boot reaches the CMD-style prompt", PROMPT_ROOT in boot,
              next((l for l in boot.splitlines() if l.endswith(">")), ""))
        check("milestone 2 banner preserved",
              all(line in boot for line in ("PAVANOS", "Interrupts: enabled",
                                             "Keyboard: ready")))

        # --- HELP -------------------------------------------------------
        chunk = send_command(session, "help", "Provides help information")
        lines = output_lines(chunk)
        missing = [line for line in HELP_LINES if line not in lines]
        check("HELP lists all forty-four commands", not missing,
              "; ".join(missing) if missing else
              " ".join(name for name, _ in HELP_SUMMARIES))

        # --- VER --------------------------------------------------------
        chunk = send_command(session, "ver", "PavanOS [Version")
        lines = output_lines(chunk)
        check("VER reports the PavanOS version",
              f"PavanOS [Version {VERSION}]" in lines,
              next((l for l in lines if "Version" in l), ""))

        # --- ECHO -------------------------------------------------------
        chunk = send_command(session, "echo hello world", "hello world")
        check("ECHO prints its arguments", "hello world" in output_lines(chunk),
              "hello world")

        chunk = send_command(session, 'echo "quoted  args"', "quoted  args")
        check("ECHO keeps spaces inside quotes",
              "quoted  args" in output_lines(chunk), "quoted  args")

        chunk = send_command(session, "echo", "ECHO is on")
        check("ECHO without arguments reports its state",
              "ECHO is on." in output_lines(chunk), "ECHO is on.")

        chunk = send_command(session, "help dir", "Displays a list")
        check("HELP <command> shows the usage line",
              f"{'DIR':<14}[drive:][path]" in output_lines(chunk),
              f"{'DIR':<14}[drive:][path]")

        chunk = send_command(session, "echo.", None)
        check("ECHO. prints a blank line", "\n\n" in chunk.replace("\r", ""),
              "blank line before the next prompt")

        # --- DIR --------------------------------------------------------
        chunk = send_command(session, "dir", "Directory of C:")
        lines = output_lines(chunk)
        check("DIR shows the root directory",
              " Directory of C:\\" in lines
              and "WINDOWS" in chunk and "DOCS" in chunk and "TEMP" in chunk,
              " | ".join(l for l in lines if l.strip())[:120])
        check("DIR shows files with sizes",
              "README.TXT" in chunk and "512" in chunk and "96" in chunk,
              next((l for l in lines if "README" in l), ""))
        check("DIR summarises files and directories",
              "2 File(s)" in chunk and "608 bytes" in chunk and "3 Dir(s)" in chunk,
              next((l for l in lines if "File(s)" in l), ""))

        # --- CD ---------------------------------------------------------
        chunk = send_command(session, "cd windows", "C:\\WINDOWS>")
        check("CD enters a subdirectory", "C:\\WINDOWS>" in chunk,
              "prompt is now C:\\WINDOWS>")

        chunk = send_command(session, "dir", "Directory of C:\\WINDOWS")
        lines = output_lines(chunk)
        check("DIR works inside a subdirectory",
              " Directory of C:\\WINDOWS" in lines and "SYSTEM32" in chunk,
              next((l for l in lines if "SYSTEM32" in l), ""))

        chunk = send_command(session, "cd ..", PROMPT_ROOT)
        check("CD .. returns to the parent", PROMPT_ROOT in chunk, "prompt is C:\\>")

        chunk = send_command(session, "cd \\docs", "C:\\DOCS>")
        check("CD \\docs is an absolute change", "C:\\DOCS>" in chunk, "prompt is C:\\DOCS>")

        chunk = send_command(session, "dir", "Directory of C:\\DOCS")
        check("DIR lists the DOCS directory",
              "NOTES.TXT" in chunk and "128 bytes" in chunk,
              next((l for l in output_lines(chunk) if "NOTES" in l), ""))

        chunk = send_command(session, "cd \\", PROMPT_ROOT)
        check("CD \\ returns to the root", PROMPT_ROOT in chunk, "prompt is C:\\>")

        chunk = send_command(session, "cd", PROMPT_ROOT)
        check("CD without arguments prints the directory", "C:\\" in output_lines(chunk),
              "C:\\")

        chunk = send_command(session, "cd missing", "cannot find the path")
        check("CD reports a missing directory",
              "The system cannot find the path specified." in output_lines(chunk),
              "CMD-style error message")

        chunk = send_command(session, "cd readme.txt", "directory name is invalid")
        check("CD rejects a file path",
              "The directory name is invalid." in output_lines(chunk),
              "CMD-style error message")

        # --- CLS --------------------------------------------------------
        chunk = send_command(session, "cls", "\x1b[2J", timeout=8)
        check("CLS sends an ANSI clear to the serial console", "\x1b[2J\x1b[H" in chunk,
              "ESC[2J ESC[H")

        time.sleep(0.5)
        rows = session.read_vga_text()
        non_empty = [row for row in rows if row]
        check("CLS clears the VGA screen",
              not any("PAVANOS" in row for row in rows)
              and non_empty and non_empty[0].startswith(PROMPT_ROOT),
              " | ".join(non_empty[:2]))

        # --- errors and limits -----------------------------------------
        chunk = send_command(session, "foobar", "not recognized")
        check("unknown command is reported CMD-style",
              "'foobar' is not recognized as an internal or external command."
              in output_lines(chunk),
              next((l for l in output_lines(chunk) if "not recognized" in l), ""))

        chunk = send_command(session, "DiR", "Directory of C:")
        check("command names are case-insensitive",
              " Directory of C:\\" in output_lines(chunk), "DiR executes DIR")

        chunk = send_command(session, "", PROMPT_ROOT, timeout=5)
        check("empty input is ignored", "not recognized" not in chunk,
              "prompt returned without an error")

        long_input = "a" * 140
        chunk = send_command(session, long_input, "Command line too long",
                             timeout=30, delay=0.02, hold=0.01)
        check("over-long input is rejected", "Command line too long." in chunk,
              f"{len(long_input)} characters typed")

        chunk = send_command(session, "ver", "PavanOS [Version")
        check("shell still works after an over-long line",
              f"PavanOS [Version {VERSION}]" in output_lines(chunk),
              "VER after overflow")

        # --- EXIT -------------------------------------------------------
        chunk = send_command(session, "exit", "Shell exited", timeout=8)
        check("EXIT leaves the kernel idle", "Shell exited. System idle." in chunk,
              "kernel halted with interrupts enabled")

        prompts_before = session.serial_text().count(PROMPT_ROOT)
        session.send_key_sequence("help", delay=0.06)
        session.send_keys("ret", delay=0.2)
        time.sleep(2.0)
        after = session.serial_text()
        check("no prompt is served after EXIT",
              after.count(PROMPT_ROOT) == prompts_before,
              f"prompt count stayed at {prompts_before}")
        check("kernel stays alive after EXIT",
              session.proc is not None and session.proc.poll() is None,
              "QEMU still running")

        session.monitor.cmd(f"screendump {os.path.join(BUILD, 'shell.ppm')}")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
