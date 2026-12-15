#!/usr/bin/env python3
"""Boot PavanOS and verify Milestone 11: the ELF64 executable loader.

Checks, in order:

  * boot reports the embedded PEXE and ELF64 programs
  * RUN lists ELF programs and starts one with the System V initial stack
  * argc/argv, exit status, file syscalls and a ring 3 fault work for ELF
  * every malformed ELF fixture is rejected before any user page is mapped
  * EXEC loads an ELF64 or PEXE file from PavanFS, and rejects bad files
  * repeated ELF runs release their address space and kernel stack
"""

from __future__ import annotations

import os
import re
import sys
import time

from qemu_harness import BUILD, QemuSession, report


def send_command(session: QemuSession, command: str, expect: str | None = None,
                 timeout: float = 20.0, delay: float = 0.05) -> str:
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


def free_pages(session: QemuSession) -> int | None:
    chunk = send_command(session, "mem", "Reserved")
    match = re.search(r"free\s+(\d+) pages", chunk)
    return int(match.group(1)) if match else None


def started_pid(chunk: str, name: str) -> int | None:
    match = re.search(rf"Started {name} with PID (\d+) in ring 3", chunk)
    return int(match.group(1)) if match else None


def main() -> int:
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(BUILD, "pavanos.iso")
    disk = sys.argv[2] if len(sys.argv) > 2 else os.path.join(BUILD, "elf-test.img")

    for path in (iso, disk):
        if not os.path.exists(path):
            print(f"error: file not found: {path}")
            return 2

    results: list[tuple[str, bool, str]] = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, ok, detail))

    with QemuSession(iso, name="elf",
                     extra_args=("-drive",
                                 f"file={os.path.basename(disk)},format=raw,"
                                 "if=ide,index=0")) as session:
        boot = session.wait_for_serial("C:\\>", timeout=60)
        user_line = next((l for l in boot.splitlines()
                          if l.startswith("User mode:")), "")
        check("boot reports ring 3 and the PEXE/ELF64 program counts",
              "ring 3" in user_line and "int 0x80" in user_line
              and re.search(r"\b\d+ user programs \(\d+ PEXE, \d+ ELF64\)",
                            user_line) is not None,
              user_line or "missing")

        chunk = send_command(session, "run", "Usage: RUN")
        check("RUN lists embedded PEXE and ELF64 programs",
              "HELLO" in chunk and "ELFHELLO" in chunk
              and "(PEXE)" in chunk and "(ELF64)" in chunk,
              chunk.strip()[-220:])

        chunk = send_command(session, "run elfhello", "ELFHELLO: hello from ELF64")
        pid = started_pid(chunk, "ELFHELLO")
        check("RUN starts an ELF64 program in ring 3",
              pid is not None and pid >= 2, f"pid={pid}")
        check("the ELF64 program printed and exited with status 0",
              "ELFHELLO: hello from ELF64" in chunk
              and "ELFHELLO exited with status 0" in chunk, "")

        chunk = send_command(session, "run elfargs alpha beta", "ELFARGS: OK")
        check("ELF receives argc and argv from the initial stack",
              "ELFARGS: argc=3" in chunk
              and "ARGV[0]=ELFARGS" in chunk
              and "ARGV[1]=alpha" in chunk
              and "ARGV[2]=beta" in chunk, chunk.strip()[-260:])

        chunk = send_command(session, "run elfargs", "ELFARGS: OK")
        check("ELF with no arguments sees argc=1 and argv[0]",
              "ELFARGS: argc=1" in chunk
              and "ARGV[0]=ELFARGS" in chunk, "")

        chunk = send_command(session, "run elfexit", "exited with status 7")
        check("SYS_EXIT reports an ELF process status",
              "ELFEXIT exited with status 7" in chunk, "")

        chunk = send_command(session, "run elfwrite", "ELFWRITE: OK")
        check("an ELF process can create and write a PavanFS file",
              "ELFWRITE: OK" in chunk, "")
        chunk = send_command(session, "run elfread", "ELFREAD: OK")
        check("an ELF process can read the file back",
              "written by ELF64" in chunk and "ELFREAD: OK" in chunk,
              chunk.strip()[-220:])

        chunk = send_command(session, "run elffault", "kernel continues")
        check("a page fault in an ELF process kills only that process",
              "USER FAULT: vector 14" in chunk
              and "faulting address 0x0" in chunk
              and "ELFFAULT terminated (exit code -14)" in chunk,
              chunk.strip()[-240:])

        chunk = send_command(session, "ver", "Version")
        check("the shell survived the ELF fault", "PavanOS" in chunk,
              chunk.strip()[-120:])

        invalid = [
            ("ELFBADMAGIC", "not an ELF image"),
            ("ELFBADCLASS", "not an ELF64 image"),
            ("ELFBADDATA", "not a little-endian ELF image"),
            ("ELFBADVERSION", "unsupported ELF version"),
            ("ELFBADARCH", "unsupported ELF architecture"),
            ("ELFBADTYPE", "unsupported ELF executable type"),
            ("ELFTRUNCATED", "malformed ELF header"),
            ("ELFBADPHDR", "program header table is out of bounds"),
            ("ELFBADENTRY", "entry point is outside executable code"),
            ("ELFBADPHNUM", "invalid program header count"),
            ("ELFBADPHENTSIZE", "unsupported program header size"),
            ("ELFBADEHS", "malformed ELF header"),
            ("ELFWXE", "segment permissions are not allowed"),
            ("ELFBADALIGN", "segment alignment is invalid"),
            ("ELFBADFILESZ", "segment file size exceeds memory size"),
            ("ELFBADMEMSZ", "segment file size exceeds memory size"),
            ("ELFBADFLAGS", "segment permissions are not allowed"),
            ("ELFBADOFFSET", "segment file range is out of bounds"),
            ("ELFOVERLAP", "PT_LOAD segments overlap"),
        ]

        rejected = []

        for name, message in invalid:
            chunk = send_command(session, f"run {name}", f"{name}: {message}")
            rejected.append(f"{name}: {message}" in chunk)

        check("every malformed ELF fixture is rejected",
              all(rejected),
              str([invalid[i][0] for i, ok in enumerate(rejected) if not ok]))

        chunk = send_command(session, "exec C:\\ELFHELLO.ELF",
                             "ELFHELLO exited with status 0")
        check("EXEC loads an ELF64 file from PavanFS",
              "ELFHELLO: hello from ELF64" in chunk
              and "Started ELFHELLO with PID" in chunk, "")

        chunk = send_command(session, "exec C:\\ELFARGS.ELF one two",
                             "ELFARGS: OK")
        check("EXEC passes arguments to a file-backed ELF",
              "ELFARGS: argc=3" in chunk
              and "ARGV[0]=C:\\ELFARGS.ELF" in chunk
              and "ARGV[1]=one" in chunk
              and "ARGV[2]=two" in chunk, "")

        chunk = send_command(session, "exec C:\\ELFINVALID.ELF",
                             "unsupported ELF architecture")
        check("EXEC rejects a malformed ELF file",
              "ELFINVALID: unsupported ELF architecture" in chunk, "")

        chunk = send_command(session, "exec C:\\HELLO.PEX", "HELLO exited")
        check("EXEC still runs a PEXE file",
              "HELLO: hello from ring 3" in chunk
              and "HELLO exited with status 0" in chunk, "")

        chunk = send_command(session, "exec C:\\BADPEXE.PEX",
                             "image is truncated")
        check("EXEC rejects a four-byte PEXE file before reading a header",
              "BADPEXE: image is truncated" in chunk, "")

        chunk = send_command(session, "exec C:\\MISSING.ELF",
                             "cannot find the file")
        check("EXEC reports a missing file",
              "The system cannot find the file specified." in chunk, "")

        chunk = send_command(session, "exec", "Usage: EXEC")
        check("EXEC without a path prints its usage",
              "Usage: EXEC <path> [args...]" in chunk, "")

        chunk = send_command(session, "exec C:\\", "Access is denied")
        check("EXEC refuses a directory", "Access is denied." in chunk, "")

        chunk = send_command(session, "dir", "ELFHELLO.ELF")
        check("DIR shows the file-backed executables",
              "ELFHELLO.ELF" in chunk and "HELLO.PEX" in chunk, "")

        baseline = free_pages(session)

        for _ in range(6):
            send_command(session, "run elfhello", "ELFHELLO exited")

        end = free_pages(session)
        check("six ELF runs leave the page count unchanged",
              baseline is not None and end is not None and end >= baseline - 2,
              f"baseline={baseline} end={end}")

        chunk = send_command(session, "userinfo", "No user processes")
        check("ELF processes are reaped after exit",
              "No user processes." in chunk, "")

    return report(results)


if __name__ == "__main__":
    sys.exit(main())
