# PavanOS

An independent x86-64 operating system with its own kernel and a Windows CMD-style
command shell. No GUI: the system is text-only, using VGA text mode and a serial
console for output.

**Current milestone (2): interrupts and keyboard input.** GRUB loads the kernel
through Multiboot 1, the boot stub switches the CPU to 64-bit long mode, the
kernel installs its own IDT, remaps the PIC, and services the PS/2 keyboard on
IRQ1. Keystrokes are translated to characters and queued for the shell that
Milestone 3 will add.

```
PAVANOS
Operating System successfully started!
Kernel: Running
Architecture: x86_64
Interrupts: enabled
Keyboard: ready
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

Debugging:

```bash
make debug &
gdb build/kernel.elf -ex 'target remote :1234'
```

## Interactive keyboard test

The kernel echoes what you type (a Milestone 2 diagnostic; Milestone 3 replaces
it with the shell prompt). Start the VM, then try:

| Input | Expected echo |
|---|---|
| `hello 123` + Enter | `hello 123` on its own line |
| `abc` + Backspace twice + `d` | `ad` |
| Shift+h, `i` | `Hi` |
| Shift+2 | `@` |
| Caps Lock, `ab`, Caps Lock, `c` | `ABc` |

```bash
make run                     # curses window
make run-vnc                 # then: vncviewer localhost:5901
```

## Testing

```bash
make test          # host unit tests + all QEMU tests
make test-host     # host unit tests only (fast, no QEMU)
make verify        # boot banner on VGA + COM1, screenshot, i8042 present
make verify-keyboard  # injects keystrokes and replays the echoed lines
make verify-faults    # fault-injection builds must report and halt, not reboot
```

What each test covers:

| Target | Coverage |
|---|---|
| `test-host` | `kb_translate` (letters, digits, symbols, shift, caps lock, control keys, release and extended scancodes) and the ring buffer (FIFO order, capacity, wrap-around) — 3320 checks |
| `verify` | Serial banner, VGA text buffer at `0xB8000` via `pmemsave`, screen dump to `build/vga.png`, PS/2 controller in `info qtree` |
| `verify-keyboard` | QEMU `sendkey` injects scancodes; the test replays the COM1 echo (including backspace) and asserts `hello 123`, `ad`, `Hi`, `@`, `ABc` |
| `verify-faults` | Two fault-injection kernels (`-DPAVANOS_FAULT_TEST=3` breakpoint, `=14` page fault) must print the exception dump, report `CR2`, halt, and never boot twice |

Test artifacts land in `build/`: `serial.log` files per test, `vga.bin`, `vga.ppm`,
`vga.png`.

## Layout

```
boot/
  boot.S        Multiboot 1 header, .bss zeroing, identity page tables, long mode
  link.ld       ELF64 linker script (1 MiB load address, R-X/R--/RW segments)
  grub.cfg      GRUB menu entry that loads /boot/kernel.elf
kernel/
  kmain.c       kernel entry point, subsystem init, diagnostic keyboard echo
  include/      io.h, vga.h, serial.h, console.h, kstring.h,
                idt.h, isr.h, pic.h, keyboard.h, kb_translate.h, char_queue.h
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
  lib/
    console.c  VGA + serial fan-out and kprintf
    kstring.c  memset, memcpy, strlen
    char_queue.c  single-producer/single-consumer ring buffer
tests/host/     host-compiled unit tests for kb_translate and char_queue
scripts/
  qemu_harness.py  shared QEMU session/monitor helper
  verify-boot.py, verify-keyboard.py, verify-faults.py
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
6. The idle loop drains the keyboard queue and halts with `sti; hlt`.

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
- Consumer API for the shell:

```c
bool   keyboard_has_input(void);
int    keyboard_read_char(void);                /* -1 when empty */
size_t keyboard_read(char *dst, size_t max);
void   keyboard_clear(void);
```

## Next milestone

CMD-style shell (no GUI): prompt, line editing, command dispatch and built-ins
(`help`, `cls`, `ver`, `dir`, `echo`, `type`, `exit`) on top of
`keyboard_read_char()`. Not implemented yet.
