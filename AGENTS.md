# PavanOS — repository notes

Independent x86-64 hobby OS: own kernel, own file system (PavanFS), Windows
CMD-style shell, text mode only (VGA + COM1). No GUI, no third-party kernel code.

## Build and test

```bash
make iso            # build/kernel.elf + build/pavanos.iso (GRUB El Torito)
make test           # host unit tests + every QEMU verification (slow, ~10 min)
make test-host      # host unit tests only (fast)
make verify         # boot banner (VGA + serial)
make verify-keyboard
make verify-shell   # shell against the memfs fallback
make verify-disk    # ATA + PavanFS over three boots of one image
make verify-memory  # PMM/VMM/heap/DMA, MEM + MEMTEST, stress, leaks
make verify-faults  # fault injection (#BP, #PF) must panic and halt
make run-disk       # interactive boot with a disk image
```

Everything is freestanding: `-ffreestanding -mno-red-zone -mcmodel=small
-mgeneral-regs-only`, no libc, no SSE. Host tests compile the same sources with
the host gcc, so kernel modules must not depend on kernel-only headers.

## Layout

```
boot/            Multiboot 1 header, page tables, long mode, linker script
kernel/kmain.c   boot sequence: console, IDT/PIC/keyboard, memory, disk, shell
kernel/arch/     idt.c, isr_stubs.S, isr.c, pic.c
kernel/drivers/  vga, serial, keyboard, kb_translate, ata (polled PIO)
kernel/fs/       block registry, vfs dispatch, pfs (disk), memfs (fallback)
kernel/mm/       pmm (physical policy), vmm (paging), kheap, dma
kernel/lib/      pure helpers: kstring, ascii, path, shell_parse, char_queue,
                 memmap, physmap, vrange, heap  (all host-testable)
kernel/shell/    shell.c (line editor), shell_cmds.c, shell_mem.c (MEM/MEMTEST)
tests/host/      one test binary per kernel/lib or kernel/fs module
scripts/         qemu_harness.py + verify-*.py driven by QEMU serial/sendkey
```

## Invariants

- Page size is 4096 everywhere; `PAGE_SIZE`/`PAGE_MASK` live in `pmm.h`.
- Virtual layout: PML4[0] identity map of 4 GiB, PML4[256] direct map at
  `0xFFFF800000000000` (2 MiB pages), windows at PML4 slots 320+:
  heap `0xFFFFA00000000000` (map only), dma `0xFFFFB0..` (map/unmap, uncached),
  mmio `0xFFFFC0..`, test `0xFFFFD0..` (map/unmap/lazy).
- `vmm_map()`/`vmm_unmap()` refuse page-unaligned addresses, addresses outside a
  capable window, and protected ranges (low memory, kernel image, identity and
  direct map). Never bypass those checks.
- Physical pages always come from `pmm_*` and are zeroed; DMA memory always from
  `dma_alloc()` (physically contiguous, aligned, `PCD|PWT|NX`).
- Drivers register a `struct block_device`; the shell only calls `vfs_*`.
- Boot must never panic on a missing disk or volume: fall back to memfs.
- Shell errors follow CMD wording; `HELP` must list every command (the
  `verify-shell.py` table is the source of truth).

## Conventions

- C11, 4-space indent, 80 columns, `snake_case`, `struct foo` without typedefs.
- Every module: `foo_init()`, status enum `FOO_OK/FOO_EINVAL/...`, and
  `foo_status_string()`; no aborts, callers handle errors.
- Comments explain why, not what. No changelog comments.
- New pure logic goes in `kernel/lib/` with a matching `tests/host/test_*.c`
  added to `HOST_TESTS` in the Makefile.
- New shell command: handler in `shell_cmds.c`/`shell_mem.c`, prototype in
  `shell_cmds.h`, table entry, `HELP` summary, and `scripts/verify-shell.py`
  expectation (count in the check name too).

## Workflow

- One milestone per branch of work; after a milestone is tested, commit it and
  push to `origin main` immediately — never leave a finished milestone local.
- Run `make test` (or at least `make test-host` plus the relevant
  `verify-*`) before committing; QEMU tests are the only way to catch boot and
  paging regressions.
- Do not touch real hardware or host disks: all tests use QEMU with images under
  `build/`.
