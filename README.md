# PavanOS

An independent x86-64 operating system with its own kernel, its own persistent
file system and a Windows CMD-style command shell. No GUI: the system is
text-only, using VGA text mode and a serial console for output.

**Current milestone (4): disk I/O and a persistent file system.** GRUB loads the
kernel through Multiboot 1, the boot stub switches to 64-bit long mode, the
kernel installs its own IDT, remaps the PIC, services the PS/2 keyboard on IRQ1,
drives an ATA disk with polled PIO, mounts PavanFS from that disk, and starts the
shell on top of it.

```
PAVANOS
Operating System successfully started!
Kernel: Running
Architecture: x86_64
Interrupts: enabled
Keyboard: ready
Disk: ATA PIO QEMU HARDDISK, 32768 sectors (16384 KiB)
Filesystem: PavanFS, 16370 KiB free of 16371 KiB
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

`qemu-img` (from `qemu-utils`) is used to create the disk image when present;
`truncate` is the fallback. No cross-compiler is required: the host `gcc` targets
`x86_64-linux-gnu` and is used in freestanding mode.

## Build and run

```bash
make             # build build/kernel.elf (validates the Multiboot header)
make iso         # build build/pavanos.iso (GRUB El Torito image)
make disk        # create build/disk.img (16 MiB raw image, zeroed)
make run-disk    # boot with the disk attached (curses + serial)
make run         # boot without a disk (in-memory fallback file system)
make clean       # remove build/
```

First boot with a fresh image:

```
C:\>format c:
WARNING: ALL DATA ON DRIVE C: WILL BE LOST!
Proceed with Format (Y/N)? y
Format complete.
  16371 KiB total, 16371 KiB free
C:\>md docs
C:\>cd docs
C:\DOCS>echo hello disk > test.txt
C:\DOCS>type test.txt
hello disk
```

Reboot with the same image and `type test.txt` still prints `hello disk`.

## Storage stack

Three layers, each replaceable on its own:

```
shell  ->  vfs.h  ->  pfs.c (PavanFS)  ->  block.h  ->  ata.c  ->  IDE disk
                  \->  memfs.c (fallback / tests)
```

### Block device layer (`kernel/include/block.h`, `kernel/fs/block.c`)

Drivers register a `struct block_device` with a name, sector size, sector count
and `read`/`write`/`flush` callbacks. Everything above the driver uses

```c
int block_read(int index, uint32_t lba, void *buffer, uint32_t count);
int block_write(int index, uint32_t lba, const void *buffer, uint32_t count);
int block_flush(int index);
```

The wrappers reject null buffers, zero-length requests, unknown device indexes
and any range that leaves the device (`lba >= sector_count` or
`count > sector_count - lba`, written so it cannot overflow). Drivers return
`BLOCK_OK`, `BLOCK_EINVAL`, `BLOCK_ENODEV`, `BLOCK_ERANGE`, `BLOCK_EIO`,
`BLOCK_ETIMEOUT` or `BLOCK_ENOSYS`; `block_status_string()` maps them to text.

### ATA PIO driver (`kernel/drivers/ata.c`)

- Primary bus (`0x1F0`/`0x3F6`), master drive, LBA28 addressing.
- `IDENTIFY DEVICE` (0xEC) on probe: reads the model string and the 28-bit
  sector count, and rejects devices without LBA support or with an ATAPI
  signature.
- `READ SECTORS` (0x20) / `WRITE SECTORS` (0x30) with `rep insw` / `rep outsw`,
  and `CACHE FLUSH` (0xE7) after every write.
- Polled, not interrupt driven: `nIEN` is set and every wait is bounded by a
  loop counter, so a missing or wedged device returns `BLOCK_ETIMEOUT` instead
  of hanging the kernel. `ERR`/`DF` return `BLOCK_EIO`, a floating bus (`0xFF`)
  returns `BLOCK_ENODEV`.
- The driver only ever talks to the image QEMU was given; the host disk is
  never touched.

### PavanFS (`kernel/include/pfs.h`, `kernel/fs/pfs.c`)

A small custom file system, chosen over FAT/ext2 because the whole format fits
in one page of documentation, every structure is validated on mount, and there
is no legacy behaviour to emulate. It is deliberately simple: fixed metadata
areas, direct block pointers, write-through updates, no journal.

Layout of a 512-byte-sector volume:

| LBA | Contents |
|---|---|
| 0 | superblock: magic `PAVANFS1`, version, sector size, total sectors, geometry, checksum |
| 1 | inode bitmap (128 bits) |
| 2-9 | block bitmap (32768 bits, one per data block) |
| 10-25 | inode table: 128 inodes × 64 bytes |
| 26-end | data blocks |

Inode (64 bytes): `type` (free/file/directory), `size`, 13 direct block
pointers. Directory data is an array of 32-byte entries: inode number plus a
27-character name, upper-cased, with an empty name marking a free slot.

Limits: 128 inodes, 13 blocks (6656 bytes) per file, 208 entries per directory,
16 MiB per volume, 27-character names.

Operations: create/read/write/delete files, create/remove directories, lookup,
iterate, rename and move (cross-directory), free-space reporting.

Durability: every mutation is written through to the disk immediately and the
IDE cache is flushed, so an unclean shutdown cannot lose metadata that the shell
already reported as done. There is no write-back cache.

Validation and recovery:

- `pfs_mount()` checks the magic, version, checksum, sector size, device size,
  the full geometry against the fixed layout, and the root inode. A volume that
  fails any check is reported as "not formatted" and is never used.
- `pfs_check()` (the `CHKDSK` command) walks every inode and directory entry and
  reports: bad inode types, sizes beyond the format limit, block pointers out of
  range, blocks referenced but not marked used, blocks claimed twice, leaked
  blocks, entries pointing at free inodes, invalid or duplicate names, orphaned
  inodes and multiply-linked inodes.
- Out-of-space and out-of-inodes are reported as `Insufficient disk space.`;
  a write that fails part-way frees the blocks it had just allocated, so a full
  disk cannot leave a half-written file behind.
- A failed lookup, a missing file and a deleted inode produce distinct errors
  (`ENOENT`, `ENOTDIR`, `EISDIR`, `EEXIST`, `ENOTEMPTY`), which the shell maps
  to CMD-style messages.

### Formatting

`FORMAT C:` writes a fresh superblock, bitmaps and inode table after asking
`Proceed with Format (Y/N)?`. `make disk` creates the image:

```bash
make disk          # build/disk.img, 16 MiB of zeros
qemu-img create -f raw /tmp/other.img 16M   # or by hand
```

PavanFS v1 accepts volumes between `PFS_MIN_SECTORS` (42 sectors) and
`PFS_MAX_SECTORS` (32794 sectors ≈ 16 MiB); `FORMAT` rejects anything else with
a clear message instead of writing a volume it could not address.

### VFS layer (`kernel/include/vfs.h`, `kernel/include/vfs_backend.h`)

The shell only calls `vfs_*`; a `struct vfs_backend` supplies the operations.
Two backends exist:

- `pfs_backend()` — PavanFS on the ATA disk, used whenever a disk is present.
- `memfs_backend` — metadata-only in-memory tree, kept as the fallback when no
  disk is attached (the shell still works, `TYPE`/`COPY` report "not supported")
  and as a lightweight backend in host tests.

`vfs_path_of()`/`vfs_walk()` are backend independent and handle `\`, `/`, `.`,
`..` and a `C:` prefix.

## The shell

Prompt: `C:\>` at the root, `C:\DOCS>` inside a directory. Command names are
case-insensitive. Arguments split on spaces and tabs; double quotes group
arguments; `>` and `>>` become their own tokens. Up to 16 arguments, 127
characters per line (`Command line too long.` beyond that). Backspace edits,
Enter submits, Tab is ignored. `EXIT` leaves the interpreter and idles the
kernel.

| Command | Behaviour |
|---|---|
| `HELP [command]` | Lists the commands, or shows the usage line and summary of one |
| `CLS` | Clears the VGA screen and sends `ESC[2J ESC[H` to COM1 |
| `DIR [path]` | Lists `.`, `..`, directories (`<DIR>`) and files with sizes, then file/dir/byte counts and free space |
| `CD [path]` | Prints `C:` plus the current directory, or changes directory (`..`, `\`, `C:\DOCS`) |
| `MD path` | Creates one directory (the parent must exist) |
| `RD path` | Removes an empty directory; refuses the current directory and its ancestors |
| `TYPE file` | Prints a text file |
| `COPY src [dst]` | Copies a file; an existing destination file is overwritten, a destination directory receives a copy with the source name |
| `DEL file` | Deletes a file (`Could Not Find ...` when it does not exist) |
| `REN old new` | Renames a file in place; the new name must not contain a path |
| `MOVE src dst` | Moves a file to another directory, or renames it; an existing destination file is replaced |
| `ECHO [text]` | Prints text; `ECHO` alone prints `ECHO is on.`; `ECHO.` prints a blank line |
| `ECHO text > file` | Creates or overwrites a file with the text plus a newline |
| `ECHO text >> file` | Appends to a file |
| `FORMAT C:` | Formats the disk after a `Y/N` confirmation |
| `CHKDSK` | Runs the full PavanFS consistency scan and prints the volume summary |
| `VER` | Prints `PavanOS [Version 0.4.0]` |
| `EXIT` | Leaves the interpreter and idles the kernel |

Error messages follow CMD: `The system cannot find the file specified.`,
`The system cannot find the path specified.`, `The directory name is invalid.`,
`The directory is not empty.`, `A subdirectory or file X already exists.`,
`Access is denied.`, `Insufficient disk space.`,
`Duplicate file name or file not found`,
`'x' is not recognized as an internal or external command.`

## Testing

```bash
make test             # host unit tests + every QEMU test
make test-host        # host unit tests only (fast, no QEMU)
make verify           # boot banner on VGA + COM1, screenshot, i8042 present
make verify-keyboard  # injects keystrokes, replays the echoed lines
make verify-shell     # drives every shell command against the memfs fallback
make verify-disk      # ATA + PavanFS: format, file operations, reboot, corruption
make verify-faults    # fault-injection builds must report and halt, not reboot
```

| Target | Coverage |
|---|---|
| `test-host` | 3617 checks: keyboard translation, ring buffer, tokenizer (including `>`/`>>`), path resolution, memfs, block layer bounds/errors, and PavanFS format/mount/file/dir/rename/move/disk-full/inode-exhaustion/corruption/persistence |
| `verify` | Serial banner, VGA text buffer via `pmemsave`, screen dump, PS/2 controller |
| `verify-keyboard` | QEMU `sendkey` scancodes replayed from the COM1 echo |
| `verify-shell` | 31 checks against the in-memory backend: prompt, help, all commands, quoting, errors, `CLS` verified in the VGA buffer, `EXIT` |
| `verify-disk` | 45 checks over three boots of one raw image: ATA detection, unformatted volume, `FORMAT`, file create/read/append/copy/rename/delete/move, directory create/remove, CMD error messages, `CHKDSK`, reboot persistence, read-only session leaves the image byte-identical, corrupted superblock detected and recovered |
| `verify-faults` | `#BP` and `#PF` dumps with `CR2`, halting instead of rebooting |

Disk test artifacts: `build/disk-test.img` plus the per-boot serial logs
`build/disk1-serial.log`, `build/disk2-serial.log`, `build/disk3-serial.log`.

## Layout

```
boot/
  boot.S        Multiboot 1 header, .bss zeroing, identity page tables, long mode
  link.ld       ELF64 linker script (1 MiB load address, R-X/R--/RW segments)
  grub.cfg      GRUB menu entry that loads /boot/kernel.elf
kernel/
  kmain.c       console, IDT, PIC, keyboard, ATA probe, PavanFS mount, shell
  include/      io.h, vga.h, serial.h, console.h, kstring.h, version.h,
                idt.h, isr.h, pic.h, keyboard.h, kb_translate.h, char_queue.h,
                shell.h, shell_cmds.h, shell_parse.h, path.h, ascii.h,
                block.h, ata.h, vfs.h, vfs_backend.h, pfs.h, memfs.h
  arch/x86_64/  idt.c, isr_stubs.S, isr.c, pic.c
  drivers/      vga.c, serial.c, keyboard.c, kb_translate.c, ata.c
  fs/           block.c (registry), vfs.c (dispatch + paths), pfs.c, memfs.c
  shell/        shell.c (prompt + line editor), shell_cmds.c (commands)
  lib/          console.c, kstring.c, ascii.c, path.c, shell_parse.c,
                char_queue.c
tests/host/     test_kb_translate, test_char_queue, test_shell_parse,
                test_path, test_memfs, test_block, test_pfs
scripts/        qemu_harness.py, verify-boot.py, verify-keyboard.py,
                verify-shell.py, verify-disk.py, verify-faults.py
```

## Boot flow

1. GRUB reads the Multiboot 1 header and loads the segments, then jumps to
   `_start` in 32-bit protected mode.
2. `_start` zeroes `.bss`, builds PML4/PDPT/PD with 512 2 MiB pages identity
   mapping the first 1 GiB, sets `CR4.PAE`, `CR3`, `EFER.LME` and `CR0.PG`.
3. A far jump loads the 64-bit code segment; the stub passes the Multiboot magic
   and info pointer to `kmain`.
4. `kmain` initialises the console, IDT, PIC and keyboard, enables interrupts,
   probes the ATA disk, mounts PavanFS (or falls back to memfs) and runs the
   shell.

## Interrupt architecture

- **IDT**: 48 gates, vectors 0-31 for exceptions, 32-47 for remapped IRQs.
- **Stubs**: every vector pushes a dummy error code where needed and the vector
  number, then the shared prologue saves all 15 GPRs, calls
  `interrupt_dispatch()` and `iretq`s back.
- **Exceptions**: vector, name, error code, `RIP`, `CS`, `RFLAGS`, `RSP`, `SS`
  and `CR2` for page faults, then interrupts off and halt.
- **PIC**: remapped to `0x20`/`0x28`; only IRQ1 (keyboard) is unmasked. The ATA
  driver polls and leaves the IDE interrupt line masked (`nIEN`).

## Keyboard driver

PS/2 set 1, US layout, Shift/Ctrl/Alt/Caps Lock, letters, digits, symbols,
space, Enter, Backspace, Tab. `kb_translate()` is a pure function so it is unit
tested on the host. Characters go through a 256-byte ring buffer filled from
IRQ1; the shell consumes them with `keyboard_read_char()`.

## Known limitations

- One IDE channel, one master drive, LBA28 only; no slave, no secondary bus, no
  ATAPI, no DMA, no interrupts from the disk.
- PavanFS v1: 128 inodes, 6656-byte files, 208 entries per directory, 16 MiB
  volumes, single volume `C:`, no timestamps, no permissions, no sparse files,
  no symbolic links, no journal. Directories never shrink (removed entries are
  reused, and `RD` frees the blocks).
- `CHKDSK` reports problems but does not repair them; the documented recovery
  path is to copy data off and run `FORMAT C:`.
- `MD` creates one level at a time; the parent must already exist.
- No wildcards (`*`), no `DEL /S`, no `XCOPY`, no batch files, no environment
  variables. Redirection exists only for `ECHO`.
- `COPY`/`MOVE` overwrite an existing destination file without asking.
- No write-back cache, so every write costs a disk flush; fine for a shell, slow
  for bulk data.
- Serial input is still output-only; there is no timer tick, scheduler, memory
  manager or networking.

## Next milestone

Not started. Natural candidates: a timer tick and preemptive scheduler, a memory
manager with paging for user processes, or `DEL`/`DIR` wildcard support and
redirection for more commands.
