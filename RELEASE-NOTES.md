# PavanOS 1.0.0-rc1 — release candidate

This is the first release candidate of PavanOS 1.0.  It is a complete,
text-only x86-64 operating system built from scratch: its own kernel, PavanFS
file system, ring 3 user mode, freestanding user library, IPC, user heap,
anonymous virtual memory, USB and ATA storage drivers, and a Windows CMD-style
shell.

The release candidate is feature-frozen for the 1.0 line.  Only correctness,
security, compatibility and documentation fixes belong on this branch before
the final `1.0.0` tag.

## NVMe and power management

Two capabilities were added on top of the release candidate.  Both are
deliberately narrow:

- **NVMe (read-only).**  The driver claims a PCI NVMe controller, maps BAR0,
  resets the controller, builds one admin and one I/O queue pair, identifies
  the controller and namespace 1, and registers the namespace as a read-only
  block device.  It submits NVM Read commands only: there is no write, no
  format, no flush and no firmware download.  A namespace that already holds a
  PavanFS volume mounts as `C:` and can be read with `DIR`, `TYPE`, `CHKDSK`
  and ring 3 file calls; `COPY`, `DEL` and `FORMAT` are refused with a
  read-only error.  `make verify-nvme` proves the image is byte-identical
  after a full session and that a blank namespace stays unmountable.  The
  `NVME` command reports the controller, the namespace geometry and the
  read-only policy, and a failed probe reports the init stage that failed.
- **ACPI power management.**  `SHUTDOWN` writes an S5 sleep type to the FADT
  PM1 control block and `REBOOT` uses the FADT reset register, or the chipset
  reset port when the FADT declares none.  The S5 sleep type lives in the
  DSDT's `\_S5` package, which would need an AML interpreter, so the two
  values in use are tried in turn: 5 (the value the specification uses and
  most boards implement) and 0 (QEMU and Bochs).  A machine that answers
  neither halts and says so instead of pretending to power off, and `POWER`
  shows which path is available.  Nothing else in the ACPI path writes
  firmware memory.

## Boot media

| Artifact | Firmware | Notes |
|---|---|---|
| `pavanos-1.0.0-rc1.iso` | BIOS and UEFI | GRUB El Torito image, boots without persistent storage |
| `pavanos-1.0.0-rc1-usb.img` | BIOS and UEFI | Hybrid MBR image: FAT32 boot partition plus a 16 MiB PavanFS partition used as `C:` |

Both artifacts are produced by `make release`.  The generated
`build/release/SHA256SUMS` and `build/release/RELEASE-MANIFEST.txt` contain the
exact sizes and hashes of the published files.  Checksums are not embedded in
this file because they would be stale as soon as the bundle is rebuilt.

## What is in 1.0

- **Kernel**: Multiboot 1/2 hand-over, long mode, IDT/PIC/PIT, physical and
  virtual memory managers, kernel heap, DMA windows, preemptive round-robin
  scheduler and reaper.
- **Ring 3**: one PML4 per process, private code/data/stack, guarded stack,
  `int 0x80` syscalls, fault containment, process tree with `SPAWN`/`WAIT`,
  orphans and zombies.
- **Storage**: ATA PIO, xHCI USB mass storage over Bulk-Only Transport and a
  read-only NVMe namespace, PavanFS v1, in-memory fallback, transactional
  mount, `CHKDSK`, `FORMAT`, `MOUNT`/`UNMOUNT` and read-only protection for
  internal ATA and NVMe disks.
- **User library**: strings, memory, formatted output, console, file streams,
  directories, process wrappers, anonymous mappings and the boundary-tag heap
  allocator (`malloc`, `free`, `calloc`, `realloc`, `aligned_alloc`).
- **Shell**: 44 CMD-style commands, quoting, redirection for `ECHO`, two-stage
  pipelines, history-free line editing and a documented error model.

## New in the 1.0 release candidate

- Hardened PEXE header validation: a file shorter than the header is rejected
  before any field is read, `file_size` smaller than the text range is
  rejected, and overflowing `text_size + mem_size` or oversized fields are
  rejected before the loader allocates or copies anything.
- Hardened the user allocator: an alignment larger than the heap is rejected,
  the raw block is released when alignment arithmetic would overflow, and
  `realloc` on an aligned pointer moves the payload instead of splitting
  through it.
- Sleep arithmetic saturates instead of wrapping: a huge `SYS_SLEEP` request
  cannot become an immediate wake-up.
- Added `make release` (release bundle, manifest and SHA-256 checksums),
  `make verify-liveusb` (two boots of a disposable copy of the Live USB image)
  and integrated both USB-image and Live USB persistence checks into
  `make test-qemu`.
- Version is now `1.0.0-rc1`; the previous milestone was 0.19.0.

## Install

Write the USB image to the whole device, never to a partition:

```bash
sudo dd if=pavanos-1.0.0-rc1-usb.img of=/dev/sdX bs=4M conv=fsync status=progress
```

On Windows, use Rufus in DD image mode with an MBR partition scheme.  Secure
Boot must be disabled: the GRUB EFI loader in this image is unsigned.

The first partition holds the boot loader and the kernel; do not delete it.
The second partition is PavanFS and appears as `C:` inside PavanOS.  Windows
may offer to format it; decline, because that erases `C:`.

## Verification

The release candidate is tested with disposable QEMU images only:

```bash
make test-host      # host unit tests
make test           # host tests plus every QEMU verification
make release        # build the bundle, manifest and checksums
```

`make test` covers the kernel, shell, ATA/PavanFS, USB, ring 3, ELF64, process
tree, user library, user heap, blocking I/O, IPC, anonymous VM, fault
injection, BIOS and UEFI USB-image boot, and Live USB persistence.  It never
writes to a physical disk.

## Known limitations

See the **Known limitations** section of `README.md` for the full list.  The
most important 1.0 constraints are:

- single CPU, no SMP, no floating point in kernel threads;
- PavanFS v1: 16 MiB volumes, 128 inodes, 6656-byte files, no journal;
- ATA LBA28 PIO only, one primary channel, no AHCI/SATA driver;
- USB: one xHCI controller, root ports only, polled transfers;
- no networking, no `fork`/`execve`, no signals, no shared memory;
- the user heap only grows and is released when the process exits;
- Secure Boot is not supported; the boot loader is unsigned.
