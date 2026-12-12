# PavanOS

An independent x86-64 operating system with its own kernel and a Windows CMD-style
command shell. No GUI: the system is text-only, using VGA text mode and a serial
console for output.

**Current milestone (3): native command interpreter.** GRUB loads the kernel
through Multiboot 1, the boot stub switches the CPU to 64-bit long mode, the
kernel installs its own IDT, remaps the PIC, services the PS/2 keyboard on IRQ1,
and starts a shell that implements HELP, CLS, ECHO, VER, CD, DIR and EXIT on top
of a small in-memory file system.

```
PAVANOS
Operating System successfully started!
Kernel: Running
Architecture: x86_64
Interrupts: enabled
Keyboard: ready
C:\>
```

## Requirements

Debian/Ubuntu host tools:

```bash
sudo apt-get install -y --no-install-recommends \
    gcc binutils make \
    qemu-system-x86 \
    grub-pc-bin grub-common grub-efi-amd64-bin \
    xorriso mtools nasm gdb
```

No cross-compiler is required: the host `gcc` targets `x86_64-linux-gnu` and is
used in freestanding mode.

## Build

```bash
make            # build build/kernel.elf (validates the Multiboot header)
make iso        # build build/pavanos.iso (GRUB El Torito image)
make clean      # remove build/
```

Build details:

- `gcc -m64 -ffreestanding -fno-pie -fno-pic -fno-stack-protector
  -mno-red-zone -mgeneral-regs-only` builds objects with no libc and no SSE.
- `as --64` assembles `boot/boot.S` and `kernel/arch/x86_64/isr_stubs.S`.
- `ld -nostdlib -T boot/link.ld` links at 1 MiB with separate R-X, R-- and RW
  segments; `grub-file --is-x86-multiboot` validates the result.
- `grub-mkrescue` builds a BIOS/UEFI bootable ISO.

## Run

```bash
make run          # interactive: curses display + serial on the terminal
make run-serial   # headless: serial console only (Ctrl-A X to quit)
make run-vnc      # VNC server on port 5901, serial to build/serial.log
make debug        # QEMU waits for gdb on :1234
```

Keyboard input goes through the emulated PS/2 controller, so type in the curses
window or in a VNC client. The serial console is output only: the kernel does
not read COM1 input yet.

Try it:

```
C:\>help
C:\>dir
C:\>cd windows
C:\WINDOWS>cd ..
C:\>echo hello world
C:\>ver
C:\>exit
```

## The shell

`kernel/shell/shell.c` implements the read-eval loop and the line editor;
`kernel/shell/shell_cmds.c` holds the command table and the command
implementations. Both sit on top of the existing keyboard API
(`keyboard_read_char()`), the path helpers and the VFS interface, so the shell
never touches hardware directly.

- Prompt: `C:\>` at the root, `C:\WINDOWS>` inside a directory (CMD style).
- Command names are case-insensitive (`DiR` runs `DIR`).
- Arguments are split on spaces and tabs; double quotes group arguments and keep
  spaces (`echo "a  b"` prints `a  b`). Quotes are removed from the argument.
- Up to 16 arguments are passed to a command; further arguments are ignored.
- Empty input just prints a new prompt. Unknown commands print
  `'name' is not recognized as an internal or external command.`
- Line editing: printable ASCII, Backspace erases the previous character, Enter
  submits. Tab and control characters are ignored (no completion yet).
- Maximum command line: 127 characters. Longer input is not stored; on Enter the
  shell prints `Command line too long.` and keeps the previous buffer intact.
- `EXIT` prints `Shell exited. System idle.` and returns to `kmain`, which keeps
  interrupts enabled and halts in a loop. Nothing is served after that until
  reset.

### Commands

| Command | Behaviour |
|---|---|
| `HELP [command]` | Lists the commands with one-line summaries; `HELP DIR` shows the usage of one command |
| `CLS` | Clears the VGA text screen and sends `ESC[2J ESC[H` to COM1 |
| `DIR [path]` | Lists `.`, `..`, subdirectories (`<DIR>`) and files with sizes, then a file/dir/byte summary |
| `CD [path]` | With no argument prints `C:` plus the current directory; otherwise changes directory |
| `CD ..` | Moves to the parent directory; at the root it stays at the root |
| `CD \` | Returns to the root; `CD \DOCS` and `CD C:\DOCS` also work |
| `ECHO [text]` | Prints its arguments; `ECHO` alone prints `ECHO is on.`; `ECHO.` prints a blank line |
| `VER` | Prints `PavanOS [Version 0.3.0]` |
| `EXIT` | Leaves the interpreter and idles the kernel |

`CD` prints CMD-style errors: `The system cannot find the path specified.` for a
missing path and `The directory name is invalid.` when the target is a file.
`DIR` prints `File Not Found` for a missing path.

## File system (in-memory only)

There is **no disk driver and no persistence**. `kernel/fs/memfs.c` implements
`kernel/include/vfs.h` with a fixed table of 64 nodes in kernel memory, seeded at
boot with:

```
\WINDOWS\SYSTEM32
\DOCS\NOTES.TXT        128 bytes
\TEMP
\README.TXT            512 bytes
\AUTOEXEC.BAT           96 bytes
```

Nothing is read from or written to a disk. All changes (and the tree itself)
disappear on reset, and `DIR` reports `(in-memory, no disk)` instead of free
space so the output does not pretend real storage exists.

The interface is deliberately backend-agnostic: `vfs.h` exposes `vfs_lookup`,
`vfs_mkdir`, `vfs_create_file`, iteration over children, `vfs_walk` and
`vfs_path_of`. A real block-device backend replaces `memfs.c` and keeps the same
header; the shell and the tests do not change.

Limits: 64 nodes total, 32-character names, 16 directory levels for path
printing.

## Testing

```bash
make test             # host unit tests + all QEMU tests
make test-host        # host unit tests only (fast, no QEMU)
make verify           # boot banner on VGA + COM1, screenshot, i8042 present
make verify-keyboard  # injects keystrokes, replays the echoed lines
make verify-shell     # drives HELP/DIR/CD/ECHO/CLS/VER/EXIT and errors
make verify-faults    # fault-injection builds must report and halt, not reboot
```

| Target | Coverage |
|---|---|
| `test-host` | `kb_translate`, the ring buffer, the command tokenizer, path resolution and the in-memory file system — 3406 checks |
| `verify` | Serial banner, VGA text buffer at `0xB8000` via `pmemsave`, screen dump to `build/vga.png`, PS/2 controller in `info qtree` |
| `verify-keyboard` | QEMU `sendkey` injects scancodes; the test replays the COM1 echo (including backspace) and asserts `hello 123`, `ad`, `Hi`, `@`, `ABc` |
| `verify-shell` | 31 checks: prompt, all seven commands, quoted arguments, `CD ..`/`CD \`, CMD error messages, case-insensitive dispatch, empty and over-long input, `CLS` verified against the VGA buffer, `EXIT` leaving the kernel idle |
| `verify-faults` | Two fault-injection kernels (`-DPAVANOS_FAULT_TEST=3` breakpoint, `=14` page fault) must print the exception dump, report `CR2`, halt and never boot twice |

Test artifacts land in `build/`: per-test `*-serial.log`, `vga.bin`, `vga.png`,
`shell.ppm`.

## Layout

```
boot/
  boot.S        Multiboot 1 header, .bss zeroing, identity page tables, long mode
  link.ld       ELF64 linker script (1 MiB load address, R-X/R--/RW segments)
  grub.cfg      GRUB menu entry that loads /boot/kernel.elf
kernel/
  kmain.c       kernel entry point: console, IDT, PIC, keyboard, VFS, shell
  include/      io.h, vga.h, serial.h, console.h, kstring.h, version.h,
                idt.h, isr.h, pic.h, keyboard.h, kb_translate.h, char_queue.h,
                shell.h, shell_cmds.h, shell_parse.h, path.h, ascii.h, vfs.h
  arch/x86_64/
    idt.c       IDT construction and lidt
    isr_stubs.S 32 exception + 16 IRQ stubs, common save/restore prologue
    isr.c       exception dumps, IRQ dispatch, handler registration
    pic.c       PIC remap, masking, EOI
  drivers/
    vga.c      80x25 text mode
    serial.c   COM1, 115200 8N1
    keyboard.c IRQ1 handler, modifier state, input queue
    kb_translate.c  pure scancode set 1 (US) to character translation
  fs/
    memfs.c    in-memory node table backend for vfs.h
    vfs.c      backend-independent vfs_walk / vfs_path_of
  shell/
    shell.c    prompt, line editor, read-eval loop
    shell_cmds.c  command table, HELP/CLS/DIR/CD/ECHO/VER/EXIT, dispatch
  lib/
    console.c  VGA + serial fan-out, kprintf, console_clear
    kstring.c  memset, memcpy, strlen
    ascii.c    ASCII case helpers
    path.c     path resolution (".", "..", separators, drive prefix)
    shell_parse.c  command line tokenizer
    char_queue.c  single-producer/single-consumer ring buffer
tests/host/     host-compiled unit tests (keyboard, queue, parser, path, memfs)
scripts/
  qemu_harness.py  shared QEMU session/monitor helper
  verify-boot.py, verify-keyboard.py, verify-shell.py, verify-faults.py
```

## Boot flow

1. GRUB reads the Multiboot 1 header from the first 8 KiB of the ELF image.
2. GRUB loads the segments and jumps to `_start` in 32-bit protected mode.
3. `_start` zeroes `.bss`, builds PML4/PDPT/PD with 512 2 MiB pages identity
   mapping the first 1 GiB, sets `CR4.PAE`, `CR3`, `EFER.LME` and `CR0.PG`.
4. A far jump loads the 64-bit code segment; the stub passes the Multiboot magic
   and info pointer to `kmain` in `rdi`/`rsi` (System V ABI).
5. `kmain` initialises the console, installs the IDT, remaps the PIC, registers
   the keyboard handler, unmasks IRQ1 and enables interrupts.
6. `kmain` creates the in-memory file system and runs the shell; `EXIT` returns
   to an idle `sti; hlt` loop.

## Interrupt architecture

- **IDT**: 48 gates, vectors 0-31 for CPU exceptions and 32-47 for the remapped
  IRQs, all present 64-bit interrupt gates with DPL 0 and code selector `0x08`.
- **Stubs** (`isr_stubs.S`): every vector has a stub that pushes a dummy error
  code where the CPU does not, pushes the vector number, and jumps to the shared
  prologue. The prologue saves all 15 general purpose registers, aligns the
  stack to 16 bytes, calls `interrupt_dispatch()` with a
  `struct interrupt_frame *`, restores the registers and executes `iretq`.
- **Exceptions**: `interrupt_dispatch()` prints the vector, name, error code,
  `RIP`, `CS`, `RFLAGS`, `RSP`, `SS` and, for vector 14, `CR2`. The kernel then
  disables interrupts and halts, so a fault is visible instead of silently
  rebooting.
- **PIC**: remapped from the BIOS vectors to `0x20`/`0x28`, all lines masked at
  boot, IRQ1 unmasked by the keyboard driver, EOI sent after each IRQ.
- **Dispatch**: `irq_register(irq, handler)` installs a handler; the timer and
  other lines stay masked until a later milestone needs them.

## Keyboard driver

- PS/2 set 1 scancodes, US layout, with release bit (`0x80`) and extended
  prefix (`0xE0`) handling. Arrow and keypad extra keys are ignored for now.
- `kb_translate()` is a pure function (no I/O) so it can be unit tested on the
  host; it tracks left/right Shift, Ctrl, Alt and Caps Lock.
- Supported input: letters, digits, symbols, space, Enter (`\n`), Backspace
  (`\b`) and Tab (`\t`). Caps Lock inverts letter case and combines with Shift
  the usual way.
- Characters are queued in a 256-byte ring buffer from the IRQ handler; one slot
  is reserved so full and empty are distinguishable, and characters are dropped
  when the queue is full.
- Consumer API used by the shell:

```c
bool   keyboard_has_input(void);
int    keyboard_read_char(void);                /* -1 when empty */
size_t keyboard_read(char *dst, size_t max);
void   keyboard_clear(void);
```

## Known limitations

- No disk driver, no persistence: the file system is a fixed in-memory tree that
  is recreated at every boot.
- `DIR` shows no timestamps or attributes, and does not sort entries (creation
  order is used).
- The shell has no tab completion, no command history, no redirection, no pipes
  and no batch files. `ECHO` does not expand environment variables.
- Only a single drive (`C:`) and a single user; no permissions.
- No timer tick (IRQ0 stays masked), no scheduler, no memory manager, no
  networking.
- Serial input is not read; the serial console is output only.

## Next milestone

Not started. Natural candidates: an ATA/ATAPI block driver behind the existing
`vfs.h` interface, a real on-disk file system, or shell features such as
history and tab completion.
