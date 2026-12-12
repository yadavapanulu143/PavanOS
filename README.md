# PavanOS

An independent x86-64 operating system with its own kernel and a Windows CMD-style
command shell. No GUI: the system is text-only, using VGA text mode and a serial
console for output.

**Current milestone:** bootable kernel. GRUB loads the kernel through Multiboot 1,
the boot stub switches the CPU to 64-bit long mode, and the kernel prints its
banner to the VGA text screen and to COM1.

```
PAVANOS
Operating System successfully started!
Kernel: Running
Architecture: x86_64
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

- `gcc -m64 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -mno-red-zone`
  produces freestanding objects with no libc dependency.
- `as --64` assembles `boot/boot.S` (Multiboot header, 32-bit stub, long mode).
- `ld -nostdlib -T boot/link.ld` links at 1 MiB with separate R-X, R-- and RW
  segments; `grub-file --is-x86-multiboot` validates the result.
- `grub-mkrescue` builds a BIOS/UEFI bootable ISO.

## Run

```bash
make run          # interactive: curses display + serial on the terminal
make run-serial   # headless: serial console only (Ctrl-A X to quit)
make run-vnc      # VNC server on port 5901, serial to build/serial.log
make debug        # QEMU waits for gdb on :1234
make verify       # automated boot test (VGA buffer + serial + screenshot)
```

All targets boot with a PS/2 keyboard (`-machine pc`, `-k en-us`), so the future
shell will receive keystrokes from the curses window or from a VNC client
connected to `localhost:5901`.

Debugging:

```bash
make debug &
gdb build/kernel.elf -ex 'target remote :1234'
```

## Verification

`make verify` boots `build/pavanos.iso`, then checks:

| Check | Method |
|---|---|
| Serial banner | `-serial file:build/serial.log` compared with the expected lines |
| VGA banner | `pmemsave 0xb8000 4000` through the QEMU monitor, decoded as 80x25 text |
| Visual output | `screendump` converted to `build/vga.png` |
| Keyboard path | `info qtree` reports the i8042 PS/2 controller |

Artifacts land in `build/`: `serial.log`, `vga.bin`, `vga.ppm`, `vga.png`.

## Layout

```
boot/
  boot.S        Multiboot 1 header, .bss zeroing, identity page tables, long mode
  link.ld       ELF64 linker script (1 MiB load address, R-X/R--/RW segments)
  grub.cfg      GRUB menu entry that loads /boot/kernel.elf
kernel/
  kmain.c       kernel entry point
  include/      io.h, vga.h, serial.h, console.h, kstring.h
  drivers/      vga.c (80x25 text), serial.c (COM1, 115200 8N1)
  lib/          console.c (VGA + serial fan-out, kprintf), kstring.c
scripts/
  verify-boot.py  QEMU boot verification harness
```

## Boot flow

1. GRUB reads the Multiboot 1 header from the first 8 KiB of the ELF image.
2. GRUB loads the segments and jumps to `_start` in 32-bit protected mode.
3. `_start` zeroes `.bss`, builds PML4/PDPT/PD with 512 2 MiB pages identity
   mapping the first 1 GiB, sets `CR4.PAE`, `CR3`, `EFER.LME` and `CR0.PG`.
4. A far jump loads the 64-bit code segment; the stub passes the Multiboot magic
   and info pointer to `kmain` in `rdi`/`rsi` (System V ABI).
5. `kmain` initialises the VGA and serial drivers, verifies the Multiboot magic,
   prints the banner and halts.

## Next milestone

CMD-style shell (no GUI): line editing, command dispatch and built-ins
(`help`, `cls`, `ver`, `dir`, `echo`, `type`, `exit`), backed by a PS/2 keyboard
IRQ handler and an IDT/PIC setup. Not implemented yet.