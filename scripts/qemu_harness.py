"""Shared QEMU helpers for the PavanOS boot tests."""

from __future__ import annotations

import os
import re
import socket
import subprocess
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "build")


def kernel_version() -> str:
    """The PAVANOS_VERSION string from kernel/include/version.h."""
    path = os.path.join(ROOT, "kernel", "include", "version.h")

    with open(path) as handle:
        match = re.search(r'PAVANOS_VERSION\s+"([^"]+)"', handle.read())

    return match.group(1) if match else "unknown"


VERSION = kernel_version()

VGA_BASE = 0xB8000
VGA_COLS, VGA_ROWS = 80, 25

QEMU_ARGS = [
    "-m", "256M",
    "-smp", "2",
    "-machine", "pc",
    "-vga", "std",
    "-k", "en-us",
    "-no-reboot",
    "-display", "none",
]


KEY_NAMES = {
    " ": "spc", ".": "dot", ",": "comma", ";": "semicolon", "'": "apostrophe",
    "/": "slash", "\\": "backslash", "-": "minus", "=": "equal",
    "`": "grave_accent", "[": "bracket_left", "]": "bracket_right",
    ":": "shift-semicolon", '"': "shift-apostrophe", "<": "shift-comma",
    ">": "shift-dot", "?": "shift-slash", "!": "shift-1", "@": "shift-2",
    "#": "shift-3", "$": "shift-4", "%": "shift-5", "^": "shift-6",
    "&": "shift-7", "*": "shift-8", "(": "shift-9", ")": "shift-0",
    "_": "shift-minus", "+": "shift-equal", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "|": "shift-backslash", "~": "shift-grave_accent",
}


def key_for(char: str) -> str:
    """Map a printable character to a QEMU sendkey key name."""
    if char in KEY_NAMES:
        return KEY_NAMES[char]
    if char.isupper():
        return "shift-" + char.lower()
    return char


class Monitor:
    """Minimal QEMU monitor client speaking over a UNIX socket."""

    def __init__(self, path: str, timeout: float = 30.0):
        deadline = time.time() + timeout
        while True:
            try:
                self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self.sock.connect(path)
                break
            except (FileNotFoundError, ConnectionRefusedError):
                if time.time() > deadline:
                    raise RuntimeError(f"monitor socket {path} never appeared")
                time.sleep(0.2)
        self.sock.settimeout(10.0)
        self._buffer = b""
        self._read_until_prompt()

    def _read_until_prompt(self) -> str:
        while b"(qemu)" not in self._buffer:
            chunk = self.sock.recv(65536)
            if not chunk:
                break
            self._buffer += chunk
        out, self._buffer = self._buffer, b""
        return re.sub(rb"\x1b\[[0-9;]*[A-Za-z]", b"", out).decode(errors="replace")

    def cmd(self, line: str) -> str:
        self.sock.sendall((line + "\n").encode())
        return self._read_until_prompt()

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


class QemuSession:
    """Boots an ISO headless with a serial log and a monitor socket."""

    def __init__(self, iso: str, name: str = "qemu",
                 extra_args: tuple[str, ...] = (), cdrom: bool = True,
                 base_args: list[str] | tuple[str, ...] | None = None):
        self.name = name
        self.iso = os.path.abspath(iso)
        self.serial_log = os.path.join(BUILD, f"{name}-serial.log")
        self.socket_path = os.path.join(BUILD, f"{name}-monitor.sock")
        self.extra_args = list(extra_args)
        self.cdrom = cdrom
        self.base_args = list(base_args) if base_args is not None else list(QEMU_ARGS)
        self.proc: subprocess.Popen | None = None
        self.command: list[str] = []
        self._monitor: Monitor | None = None

    def __enter__(self) -> "QemuSession":
        os.makedirs(BUILD, exist_ok=True)
        for path in (self.serial_log, self.socket_path):
            if os.path.exists(path):
                os.unlink(path)

        self.command = ["qemu-system-x86_64"]

        if self.cdrom:
            self.command += ["-cdrom", self.iso]

        self.command += [
            *self.base_args,
            "-serial", f"file:{self.serial_log}",
            "-monitor", f"unix:{self.socket_path},server,nowait",
            *self.extra_args,
        ]
        self.proc = subprocess.Popen(self.command, cwd=BUILD,
                                     stdout=subprocess.DEVNULL,
                                     stderr=subprocess.STDOUT)
        return self

    def __exit__(self, *exc_info) -> None:
        self.close()

    @property
    def monitor(self) -> Monitor:
        if self._monitor is None:
            self._monitor = Monitor(self.socket_path)
        return self._monitor

    def serial_text(self) -> str:
        if not os.path.exists(self.serial_log):
            return ""
        with open(self.serial_log, "r", errors="replace") as handle:
            return handle.read()

    def read_vga_text(self) -> list[str]:
        """Dump the VGA text buffer via the monitor and return 25 stripped rows."""
        dump = f"{self.name}-vga.bin"
        path = os.path.join(BUILD, dump)
        if os.path.exists(path):
            os.unlink(path)

        self.monitor.cmd(f"pmemsave 0x{VGA_BASE:x} {VGA_COLS * VGA_ROWS * 2} {dump}")

        deadline = time.time() + 5.0
        while not os.path.exists(path) and time.time() < deadline:
            time.sleep(0.05)

        with open(path, "rb") as handle:
            raw = handle.read(VGA_COLS * VGA_ROWS * 2)

        rows = []
        for row in range(VGA_ROWS):
            chars = [chr(raw[(row * VGA_COLS + col) * 2]) for col in range(VGA_COLS)]
            rows.append("".join(chars).rstrip())
        return rows

    def wait_for_serial(self, needle: str, timeout: float = 45.0) -> str:
        deadline = time.time() + timeout
        while time.time() < deadline:
            text = self.serial_text()
            if needle in text:
                return text
            if self.proc is not None and self.proc.poll() is not None:
                break
            time.sleep(0.25)
        return self.serial_text()

    def send_keys(self, *keys: str, delay: float = 0.09,
                  hold: float | None = None) -> None:
        for key in keys:
            if hold is None:
                self.monitor.cmd(f"sendkey {key}")
            else:
                self.monitor.cmd(f"sendkey {key} {int(hold * 1000)}")
            time.sleep(delay)

    def send_key_sequence(self, sequence: str, delay: float = 0.09,
                          hold: float | None = None) -> None:
        """Type text using QEMU key names for letters, digits and punctuation."""
        for char in sequence:
            self.send_keys(key_for(char), delay=delay, hold=hold)

    def close(self) -> None:
        if self._monitor is not None:
            try:
                self._monitor.cmd("quit")
            except OSError:
                pass
            self._monitor.close()
            self._monitor = None

        if self.proc is not None and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait(timeout=10)


def apply_backspaces(text: str) -> list[str]:
    """Replay echoed text into committed lines, honouring backspace and enter."""
    lines: list[str] = []
    current: list[str] = []

    for char in text:
        if char == "\r":
            continue
        if char == "\b":
            if current:
                current.pop()
        elif char == "\n":
            lines.append("".join(current))
            current = []
        else:
            current.append(char)

    if current:
        lines.append("".join(current))

    return lines


def report(results: list[tuple[str, bool, str]]) -> int:
    failed = 0
    print()
    for name, ok, detail in results:
        print(f"[{'PASS' if ok else 'FAIL'}] {name}")
        if detail:
            print(f"       {detail}")
        if not ok:
            failed += 1
    print()
    return 0 if failed == 0 else 1
