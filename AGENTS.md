# PavanOS — repository notes

Independent x86-64 hobby OS: own kernel, own file system (PavanFS), Windows
CMD-style shell, text mode only (VGA + COM1). No GUI, no third-party kernel code.

## Build and test

```bash
make iso            # build/kernel.elf + build/pavanos.iso (GRUB El Torito)
make test           # host unit tests + every QEMU verification (slow, ~20 min)
make test-host      # host unit tests only (fast)
make verify         # boot banner (VGA + serial)
make verify-keyboard
make verify-shell   # shell against the memfs fallback
make verify-disk    # ATA + PavanFS over three boots of one image
make verify-storage # PavanFS integrity: CHKDSK, UNMOUNT, corruption recovery
make verify-memory  # PMM/VMM/heap/DMA, MEM + MEMTEST, stress, leaks
make verify-sched   # scheduler: timer, TASKLIST/START/KILL/SCHED, reaping
make verify-usb     # xHCI + USB stick: enumeration, FORMAT, files, MOUNT
make verify-user    # ring 3: RUN, syscalls, fault isolation, no page leaks
make verify-userfs  # ring 3 file I/O over a persistent PavanFS image
make verify-elf     # ELF64 loader: RUN/EXEC, argv, malformed images, leaks
make verify-process # parent/child: SPAWN, WAIT, orphans, zombies, leaks
make verify-libc    # user library: strings, formatting, files, spawn, reboot
make verify-heap    # user heap: malloc/calloc/realloc, fragmentation, KILL
make verify-blocking # blocking SYS_READ, wait queues, timeouts, Ctrl+C
make verify-ipc      # pipes, message queues, descriptor inheritance, pipelines
make verify-vm       # user mmap/munmap/mprotect, guard pages, page reclaim
make verify-hw       # PCI/ACPI/driver registry, ATA, AHCI detection, USB HID
make verify-nvme     # NVMe namespace: read-only mount, reads, refused writes
make verify-power    # POWER, a real reboot and a real ACPI S5 power-off
make verify-faults  # fault injection (#BP, #PF) must panic and halt
make verify-usb-image # USB image on BIOS and UEFI (OVMF)
make verify-liveusb # two UEFI boots of a disposable copy, persistence
make release        # build/release: ISO, USB image, manifest, SHA256SUMS
make run-disk       # interactive boot with a disk image
make run-usb        # interactive boot with a USB stick (qemu-xhci)
```

Everything is freestanding: `-ffreestanding -mno-red-zone -mcmodel=small
-mgeneral-regs-only`, no libc, no SSE. Host tests compile the same sources with
the host gcc, so kernel modules must not depend on kernel-only headers.

## Workspace layout (OpenHands panel)

The Cloud UI builds the Files tree, the Changes list and the commit log from
the **runtime workspace root** (`/workspace`), not from the conversation's
`working_dir`. A conversation created with a subdirectory working dir
(`/workspace/project`) therefore leaves the panel empty even though the repo is
fine: `/workspace` has no `.git`.

Keep the repository at `/workspace`:

- `git rev-parse --show-toplevel` must print `/workspace`.
- Never nest the checkout in a subdirectory of the root.
- `scripts/ensure-workspace-layout.sh` fixes a nested checkout (moves it to the
  root, keeps the old path as a symlink to `/tmp/pavanos-cwd` so the
  conversation's shell keeps a valid cwd, and excludes that link from git).
  Run it at the start of a session if `git status` fails from `/workspace`.

## Layout

```
boot/            Multiboot 1 header, page tables, long mode, linker script
kernel/kmain.c   boot sequence: console, IDT/PIC/keyboard, memory, threads,
                 timer, disk, shell
kernel/arch/     idt.c, isr_stubs.S, isr.c, pic.c, thread.c, thread_stub.S,
                 syscall.c (int 0x80), user.c (ring 3 setup, iretq, faults)
kernel/drivers/  vga, serial, keyboard, kb_translate, ata (polled PIO, both
                 primary-channel drives), pit, acpi (RSDP/RSDT/XSDT discovery),
                 xhci (host controller), usb_core (enumeration),
                 usb_storage (Bulk-Only Transport + SCSI), usb_hid (boot
                 keyboard over a polled interrupt IN endpoint)
kernel/fs/       block registry, vfs dispatch, pfs (disk), memfs (fallback),
                 user_fs (ring 3 file syscalls, descriptor table and hooks),
                 user_exec (SPAWN/EXEC image loading)
kernel/mm/       pmm (physical policy), vmm (paging), kheap, dma, uspace
                 (per-process address spaces)
kernel/lib/      pure helpers: kstring, ascii, path, shell_parse, char_queue,
                 memmap, physmap, vrange, heap, proc, sched, wait_queue,
                 pf (page-fault error decode), vm_policy (user VM requests),
                 ipc (pipes and message queues), pci (config space),
                 acpi (RSDP/RSDT/XSDT/MADT validation), driver (registry and
                 PCI matching), usb (descriptors), usb_msc (CBW/CSW/SCSI),
                 uptr (user pointer arithmetic), user_image (PEXE header),
                 elf (ELF64 validation and load plan), fdtable (per-process
                 descriptors) (host-testable)
kernel/shell/    shell.c (line editor), shell_cmds.c, shell_mem.c (MEM/MEMTEST),
                 shell_sched.c (TASKLIST/KILL/START/SCHED + built-in tasks),
                 shell_pci.c (PCI), shell_storage.c (CHKDSK/FORMAT/MOUNT/
                 UNMOUNT), shell_usb.c (USB/USBINFO/MOUNT),
                 shell_hw.c (ACPI/ATA/DEVICES/DRIVERS/HWINFO),
                 shell_user.c (RUN/EXEC/USERINFO)
user/            user.ld, elf.ld, elf_start.S, runtime.c/h (syscall wrappers)
                 and the ring 3 programs
                 (PEXE images and ELF64 programs are built by
                 scripts/mkuser.py and linked in as user_images.c and
                 elf_images.c)
user/include/    public library headers: usys.h, ustring.h, umemory.h,
                 ustdio.h, ustdlib.h, uheap.h, uvm.h, uipc.h, ufile.h,
                 uprocess.h, ustart.h, uapp.h
user/lib/        string, memory, format (printf core), stdio (console),
                 stdlib (conversions, uerrstr, abort), heap (malloc/free
                 wrappers), uheap (boundary-tag allocator), uvm (anonymous
                 mappings and protection), ipc (pipes, queues and descriptor
                 inheritance), file (streams,
                 directories), process (spawn/wait wrappers) and start
                 (shared entry/exit shim)
tests/host/      one test binary per kernel/lib, kernel/fs or user/lib module
tests/data/      sample.txt for the library demo image and
                 badpexe.pex for the short-header rejection test
scripts/         qemu_harness.py, mkuser.py (PEXE/ELF tables and malformed
                 fixtures), mkfs_pfs.py (formatted images with files), and
                 verify-*.py driven by QEMU serial/sendkey (verify-storage.py
                 for CHKDSK categories, UNMOUNT and corruption recovery,
                 verify-vm.py for mmap/mprotect/guard-page coverage,
                 verify-hw.py for PCI/ACPI/driver/ATA/AHCI/USB-HID coverage)
```

## Invariants

- M18 driver registry: descriptors are static and copied into a fixed
  `DRIVER_MAX` table.  `driver_probe_all()` binds one PCI device per driver,
  runs a probe at most once and records `matched` (no probe), `active` or
  `failed`; never advertise an unimplemented driver as active.  AHCI is
  matched but intentionally has no probe.
- Power is ACPI-driven and never guessed: `SHUTDOWN` writes S5 SLP_TYP
  candidates (5, then 0 for QEMU/Bochs, because `\_S5` lives in the DSDT and
  there is no AML interpreter) to the FADT PM1a/PM1b control block, `REBOOT`
  uses the FADT reset register when the FADT is long enough to declare one and
  falls back to port 0xCF9.  A machine that answers neither halts and says so;
  never report a power-off that did not happen.  The FADT offsets are the
  ACPI 6.x ones (Flags 112, RESET_REG 116, RESET_VALUE 128) and
  `tests/host/test_acpi.c` pins them.
- ACPI is read-only discovery: `kernel/lib/acpi.c` validates the RSDP v1/v2
  checksums and length, the RSDT/XSDT header and every table checksum.  The
  MADT header is 44 bytes (36-byte table header + local-APIC address + flags);
  entries carry their own length and truncation is rejected.  Never write
  firmware memory, execute AML or program power management.
- ATA probes both drives on the primary channel, registers each usable drive
  as its own `block_device` (`ata0`, `ata1`) and uses LBA28 PIO only.  Keep
  identify strings byte-swapped per word, bound requests to 256 sectors and
  the drive's sector count, and return `BLOCK_ENODEV`/`BLOCK_ETIMEOUT` for a
  floating bus or a stuck `BSY`.  No AHCI/SATA driver is present.
- USB HID uses a boot-protocol keyboard report on a polled interrupt IN
  endpoint.  `usb_find_interrupt_in()` selects endpoint type 3 with the IN
  bit; `xhci_ep_configure()` adds the interrupt ring and type 7 context.
  Never poll GET_REPORT: QEMU NAKs it while idle, turning every poll into a
  timeout and leaving a stale TRB.  `usb_hid_poll()` takes the preemption lock
  because both the background `USBHID` task and the shell call it.
- New hardware commands (`ACPI`, `ATA`, `DEVICES`, `DISKS`, `DRIVERS`,
  `HWINFO`, `NVME`, `POWER`) live in `shell_hw.c`; `HELP` has 44 entries and
  `scripts/verify-shell.py` is the source of truth for the summaries.
  `verify-hw.py` boots PC, Q35, USB HID and USB storage configurations and
  never touches a physical disk; `verify-nvme.py` and `verify-power.py` cover
  the NVMe namespace and the ACPI power paths.

- NVMe is read-only by construction: `kernel/drivers/nvme.c` submits NVM Read
  only, the block device's `write` returns `BLOCK_EPERM`, and there is no
  format, flush-to-media or firmware path.  Never add a write command without
  turning `read_only` off, because `FORMAT C:` and every ring 3 write trust
  that flag.  Every register access is a 32-bit aligned 32-bit access (the
  64-bit fields are two halves): a `memcpy`-based 64-bit access compiles to
  narrower stores, which QEMU rejects as `mmio_wr_toosmall` and leaves the
  controller waiting forever.  Queues, data buffers and PRP lists come from
  `dma_alloc()`, all waits are polled with the `NVME_POLL_LIMIT` bound, and a
  failed probe records the stage in `ctrl.info.stage` so `HWINFO` and `NVME`
  can name it.  A namespace whose logical block size is not 512 bytes is
  reported but never registered.
- Power transitions go through `kernel/drivers/power.c` and only use values
  `acpi_init()` validated: S5 is the FADT PM1 control block with the ACPI 6
  `SLP_TYP`/`SLP_EN` encoding, reset is the FADT reset register, and the
  chipset port `0xCF9` is a last resort for reset only.  `power_prepare()`
  kills user processes and unmounts before the transition.  `SHUTDOWN` must
  never print a success message when the machine is still running: it reports
  the halt instead, and `verify-power.py` fails when QEMU survives S5.
- `FORMAT C:` refuses a read-only volume *before* the `Proceed with Format`
  prompt: asking for confirmation would suggest the answer could change it.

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
- Scheduling invariants: a running thread is never in the ready queue, the idle
  thread is never queued (it is the fallback of `sched_pick()`), and a thread is
  only freed by the reaper while it is not `sched.current` (you cannot release
  the stack you are standing on).
- Context switch protocol: `interrupt_dispatch()` returns the next thread's saved
  `rsp` (0 = stay). Never change `%rsp` inside the C handlers, and keep
  `struct interrupt_frame` in sync with `isr_common`'s push order.
- New thread frames must leave `RSP % 16 == 8` at the entry point with a return
  address in place; `thread_entry_stub` records the value in `entry_align` and
  `SCHED` reports it (it must always read `misaligned 0`).
- `kprintf` raises the preemption lock; never call it from a context that must
  not block, and never take the lock around a `thread_yield()`.
- Boot must never panic on a missing disk, USB controller or volume: fall back
  to memfs.
- USB: every ring, context and buffer comes from `dma_alloc()`; the controller
  only ever sees physical addresses. MMIO only through `vmm_map_mmio()`.
- USB control transfers need the Setup Stage TRB status dword set to 8 (packet
  length) and `IDT` set; the interrupter register block starts at
  `RTSOFF + 0x20`. Both failures are silent (no event, no error).
- xHCI waits are polled and bounded (`wait_event` has a tick deadline); a driver
  path must never spin forever on hardware.
- The block device that drive `C:` refers to is `block_current_volume()`;
  `FORMAT`, `MOUNT`, `UNMOUNT` and the VFS all go through it. Never hard-code
  the ATA index.
- PavanFS mount is transactional: read the superblock, bitmaps, root inode and
  geometry into local state and only then commit `super`, `device_index` and
  `mounted`. A failed mount must leave the previous mount intact.
- `pfs_check()` is read-only and bounded by the inode/block counts. It validates
  the checksum, reserved bitmap bits, inode sizes, block pointers, duplicate
  and leaked blocks, directory names/entries, reference counts and reachability.
  It must never follow a corrupt size or pointer. `CHKDSK /F` is deliberately
  refused; `FORMAT C:` is the recovery path.
- PavanFS has no sparse files: `pfs_read`/`pfs_write` reject an offset beyond
  the inode size with `EINVAL`. Zero length is a no-op, and every allocation
  failure during create/write/rename/move rolls back the bits it set.
- `UNMOUNT` must refuse while `user_fs_open_count()` is nonzero. It clears the
  VFS backend and shell cwd but leaves the volume selected for `FORMAT C:`.
- `block_add_partition()` reuses an existing slice with the same parent and
  geometry, so a rescan keeps the mounted `block_device` and its name/read-only
  flags stable. Slices forward `flush` to their parent and cannot nest.
- Shell errors follow CMD wording; `HELP` must list every command (the
  `verify-shell.py` table is the source of truth).
- User processes: PML4[1] is the only slot a process owns; the kernel half is
  copied from the kernel PML4 at creation. Never map below
  `0x0000008000000000` for a process and never trust a user pointer without
  `uspace_user_range()`.
- User address layout: text at `0x0000008000000000`, one private data page at
  `0x0000008000100000`, four stack pages ending at `0x0000008000200000`, one
  unmapped stack guard at `0x00000080001FB000`, heap at
  `0x0000008000400000` (16 MiB), anonymous mmap at `0x0000008010000000`
  (64 MiB). Keep the regions disjoint and never map the guard page.
- `SYS_MMAP`/`SYS_MUNMAP`/`SYS_MPROTECT` only accept the anonymous mmap
  window. `SYS_MMAP` requires `USER_PROT_READ`, rejects W+X, requires a
  page-aligned exact address when non-zero, and reserves `flags == 0`.
  `SYS_MUNMAP`/`SYS_MPROTECT` require a complete live mapping, never a hole or
  a range spanning two mappings. There is no physical-address or arbitrary
  kernel-virtual mapping call.
- `uspace_map_page()` rejects writable pages without `USPACE_NX` and refuses
  the stack guard. `uspace_protect_pages()` only changes leaf flags and must
  `invlpg` when the space is active. `uspace_unmap_pages()` pre-checks every
  page before freeing anything, then prunes empty PT/PD/PDPT pages.
- `prune_tables()` must pass the **physical** address of a page-table page to
  `pmm_free_pages()`. The direct-map pointer from `phys_to_virt()` silently
  drops the page, which leaked one page table per mmap-using process.
- `SYS_VM_INFO` copies `struct user_vm_info` through `copy_to_user()` after
  `uspace_user_range()` validates the whole destination. The struct is public
  ABI; keep `kernel/include/user_abi.h` and `user/include/uvm.h` in sync.
- Page-fault error decoding lives in `kernel/lib/pf.c`. Ring 3 faults report
  vector, RIP, CR2, protection/not-present, read/write/instruction and user/
  supervisor access, plus the stack-guard class. A fault while reporting a
  fault halts instead of recursing; the process exits with `-(int)vector`.
- `user/lib/uvm.c` is a thin wrapper over the three syscalls; it must not add a
  second allocator or a hosted libc dependency. `malloc` remains the M14
  boundary-tag allocator.
- `pmm_alloc_pages()`/`pmm_free_pages()` speak *physical* addresses (the low
  4 GiB are identity mapped); `phys_to_virt()` is only for touching the direct
  map. Passing a direct-map pointer to `pmm_free_pages()` silently drops the
  page, which is how the user address spaces leaked once.
- Anything that ends a process (SYS_EXIT, a ring 3 fault, KILL) must go through
  `thread_exit_current()` or `sched_add_zombie()`; a terminated process that is
  not queued as a zombie never gets its address space, stack or PCB back.
- Process tree rules: every end of a process orphans its children
  (`proc_orphan_children()`, parent pid 0); a child with a user parent stays a
  zombie until `SYS_WAIT` collects it, a child of the kernel is released by the
  reaper as soon as it exits. Resources are released exactly once
  (`resources_freed`) and the PCB only after `SYS_WAIT`, so `thread_finish()`
  must never free a zombie that still has a waiting parent.
- `SYS_WAIT` blocks by setting `wait_pid` and yielding; `sched_waiter_for()` in
  the exit path finds the parent and `sched_wake()` clears the wait state. A
  blocked waiter is never in the ready queue, and `SYS_WAIT` must re-check for
  a terminated child after the wake because the status is written by the
  waiter, not the exiting child.
- Wait queues are intrusive: a process has one `wait_queue` link, so it can be
  in exactly one queue. `wait_queue_add()` refuses a second membership,
  `wait_queue_remove()` must work from the middle, and every path that frees a
  PCB (`proc_clear()`, `sched_kill()`, `thread_finish()`) detaches it first.
- `SYS_READ` blocks on `keyboard_waiters` when no byte is pending. The IRQ
  wakes one waiter; a process that is not the console owner must not consume
  keys. `SYS_READ_TIMEOUT` uses an absolute PIT deadline and returns
  `-EAGAIN` when `sched_wake_sleepers()` marks `wait_timed_out`. Do not turn a
  timeout back into a polling loop: `thread_block_on_queue()` is the only
  blocking primitive.
- `sched_wake()` clears `wake_tick` but keeps `wait_deadline`, so a spurious
  wake can re-block with the original absolute deadline. A stale queue entry
  (process no longer `PROC_BLOCKED`) must be skipped, never enqueued twice.
- The console owner is `keyboard_console_owner()`; Ctrl+C kills it through
  `thread_kill_from_irq()` and wakes the shell. A killed owner must not leave
  a queue entry, a zombie or an address space behind.
- User images: text is RX, data and stack are RW/NX, the page below the stack
  stays unmapped, and `user_setup()`/`user_setup_elf()` are the only places
  that build a ring 3 frame (`cs 0x23`, `ss 0x1b`, `rflags 0x202`,
  `RSP % 16 == 8`).  PEXE validation must reject `file_size < text_size` and
  check `text_size + mem_size` without overflow before the loader allocates or
  copies anything.
- User heap: `SYS_HEAP_GROW` only maps at `USER_HEAP_BASE + heap_pages * page`
  in the caller's PML4[1]; never accept a user address or a physical address
  there.  The allocator must reject alignments larger than the heap window and
  must not split an aligned raw block through the caller's prefix in
  `realloc`.
- Sleep/deadline arithmetic saturates: `SYS_SLEEP` and `sched_block_ticks()`
  must never let `now + ticks` wrap into an immediate wake-up.
- Release packaging is `make release`; the script validates the ISO descriptor
  and the USB MBR/FAT32/PavanFS layout, copies only build artifacts plus
  documentation, and writes `build/release/SHA256SUMS` and
  `RELEASE-MANIFEST.txt`.  Never commit build media; never claim
  bit-for-bit reproducibility because GRUB/FAT timestamps vary.
- User heap: `SYS_HEAP_GROW` is the only way a process grows the M14 heap. It
  maps zeroed anonymous pages at `USER_HEAP_BASE + heap_pages * PAGE_SIZE`,
  never a caller-chosen address, caps at `USER_HEAP_MAX_PAGES` (16 MiB), and
  rolls every page back on failure. `mmap` is a separate 64 MiB window; do not
  turn `SYS_HEAP_GROW` into an arbitrary mapper. `proc->heap_pages` is the
  accounting source;
  `uspace_destroy()` frees the pages with the rest of PML4[1], so an exit, a
  fault, KILL or a reaped zombie returns them to the PMM.
- `user/lib/uheap.c` is a first-fit boundary-tag allocator. Headers are 64
  bytes, payloads are 16-byte aligned, `free()` coalesces both neighbours,
  and `realloc()` grows in place only into the following free block. A failed
  grow must leave the original block intact. `uheap_check()` must pass after
  every demo phase. `aligned_alloc` rejects an alignment larger than
  `heap->max_bytes`; `realloc` on an aligned pointer moves the payload instead
  of splitting through its prefix.
- The allocator ignores invalid and double frees (it only bumps counters) and
  refuses zero-size `malloc`, `calloc` overflow and `realloc(ptr, 0)`; keep
  those contracts when changing the API. `malloc` lives in `user/lib/heap.c`
  over one static `struct uheap`; do not add a second global allocator or a
  hosted libc dependency. The heap never shrinks, so a process keeps its peak
  mapping until exit.
- IPC objects live in fixed tables (`IPC_MAX_PIPES` 16, `IPC_MAX_QUEUES` 8)
  and never map kernel memory into a process. A pipe has separate read and
  write reference counts; `ipc_pipe_create()` returns an object with zero
  references, and every descriptor install (`SYS_PIPE`, `fd_seed`, `dup`)
  retains exactly the endpoint it names. Closing the last writer wakes every
  reader (EOF), closing the last reader wakes every writer (`EPIPE`), and the
  object is freed only when both counts reach zero.
- `SYS_PIPE_WRITE` is restartable and keeps `process->wait_progress` across the
  rewind, so a partial write is never duplicated. `SYS_PIPE_READ` and the
  message-queue calls re-check the object after every wake; never spin on a
  pipe or queue.
- `SYS_SPAWN_FDS` copies a `struct user_spawn_fds` from user memory, validates
  every descriptor and both redirections, and only then installs seeds in the
  child. A redirected `stdin_fd` must be an inherited readable pipe and
  `stdout_fd` an inherited writable pipe, or the spawn fails with `EINVAL`.
  `apply_seeds()` retains each inherited object; `discard_process()` releases
  them when a later setup step fails.
- `process->stdin_fd`/`stdout_fd` are the only redirection state. `SYS_READ`
  and `SYS_WRITE` consult them before the console; `-1` keeps the console.
  Do not special-case descriptor 0 or 1 anywhere else.
- `user_fs_release()` releases every IPC reference on exit, fault, KILL and
  reaping. A blocked process is removed from its wait queue by the kill path
  before its PCB is freed. Do not free a pipe or queue while a process is
  still queued on it. The release path runs under the preemption lock; the
  shell-side ring helpers do the same because the shell is a kernel thread
  with interrupts enabled. A syscall is an interrupt gate and needs no extra
  lock. Wake both endpoints before dropping the last reference, so a wait
  queue is never cleared while a process is still linked into it.
- `kernel/lib/shell_parse.c` emits `|` as its own token. The shell supports
  exactly two commands: program/program uses a real pipe, builtin/builtin
  captures into the 8 KiB pipeline buffer and `FIND` consumes it, and the two
  mixed forms bridge the capture buffer through a real pipe. `RUN`/`SPAWN`
  are asynchronous and are not pipeline stages.
- A new IPC demo goes in `USER_PROGS` (PEXE) or `ELF_PROGS` (ELF64, needed when
  the program reads `argv`) and gets a check in `scripts/verify-ipc.py`. A
  new `kernel/lib` module needs a `tests/host/test_*.c` in `HOST_TESTS`;
  `test_ipc` covers the ring arithmetic, reference counts and queue bounds.

- ELF loading accepts static `ET_EXEC` x86-64 little-endian images only.
  Reject `PT_INTERP`, `PT_DYNAMIC` and `PT_TLS`, W+X segments, unreadable
  segments, page-misaligned/congruence errors, overlapping `PT_LOAD` ranges
  and an entry point outside file-backed executable bytes. Empty `PT_LOAD`
  records are ignored. Every segment stays below `USPACE_DATA_ADDR`.
- The ELF initial stack is `argc`, `argv[]`, NULL, NULL `envp`, `AT_NULL`, then
  the argument strings; `RSP` is 16-byte aligned at `_start`. `EXEC` copies the
  file into kernel memory before `thread_spawn_elf()` and frees it afterwards.
- PavanFS files are limited to 13 direct blocks (6656 bytes), so a
  file-backed ELF image must stay within that limit; `EXEC` also caps the
  in-memory copy at 64 KiB.
- File system syscalls go through `user_fs_dispatch()` only. A descriptor is
  validated by `fd_get()` on every operation, not just at open; a stale handle
  must fail with `EBADF`, never reach the VFS.
- User paths are copied out with `copy_user_string()` (one byte at a time after
  `uspace_user_range()`) and data buffers are validated as a whole range before
  the kernel touches them. Never pass a user pointer to the VFS directly.
- A removed node invalidates every process's handle to it through the VFS
  remove hook; a backend change (`FORMAT`, `MOUNT`) closes every user handle
  through the backend hook. The reaper calls `user_fs_release()`.
- Read-only volumes are enforced by `device_read_only()` inside PFS, not by
  the shell. `VFS_EPERM` maps to `EROFS` for ring 3.
- The VFS guard disables preemption. A file syscall takes it once around the
  whole operation, so a path lookup and the descriptor allocation that follows
  are atomic against a concurrent remove or FORMAT. A driver path reachable
  from the VFS must not sleep while `sched_preempt_allowed()` is false:
  `delay_ms()` in xhci.c busy-waits then. Sleeping there blocks the only
  runnable thread while the lock keeps the scheduler from returning to it
  (this hung `FORMAT C:` on a USB stick).

- User library (`user/lib/`): every function must tolerate `NULL` and a zero
  length, and no module may call a libc function it does not implement (all
  user objects are built with `-fno-builtin`, so gcc cannot rewrite a loop
  into a call to itself). The library is linked into every PEXE and ELF64
  image: no SSE, no floating point, no kernel-only headers.
- `user/lib/start.c` is the only startup shim: it resolves
  `uapp_main(argc, argv)`, legacy `main(void)` and legacy `elf_main(argc,
  argv)` through weak references and exits 127 when none is defined. Do not
  add another `_start`; `elf_start.S` calls `__uapp_start` and the PEXE
  build gets its `_start` from the same file.
- Streams and directory handles come from fixed per-process pools (8 `FILE`,
  4 `UDIR`). `fopen("w")` is delete-then-create because the ABI has no
  truncate, and there is no `fseek`: add `SYS_LSEEK`/`SYS_TRUNCATE` to the
  kernel before promising them, and never fake a seek by reopening (that
  truncates in `w` mode and loses the descriptor offset).
- `getchar()` blocks in `SYS_READ`; `getchar_timeout(ms)` uses
  `SYS_READ_TIMEOUT` and returns `-SYS_EAGAIN` on expiry. Both are in
  `user/lib/stdio.c`; do not busy-wait or read the keyboard from a second
  place.
- Console output from the library is unbuffered on purpose: a ring 3 fault
  must not lose printed text, and `printf`, `puts` and the legacy `uputs`
  must stay in order. Do not add a static output buffer.
- A new library module needs a `tests/host/test_u*.c` built with
  `USER_TEST_CFLAGS` (it compiles the real `user/lib` source) and listed in
  `HOST_TESTS`. A new demo program goes in `USER_PROGS` (PEXE, no argv) or
  `ELF_PROGS` (ELF64, receives argv) and gets a check in the matching
  `scripts/verify-*.py` (`verify-libc.py` for the library, `verify-heap.py`
  for the allocator, `verify-blocking.py` for blocking and wait queues).

## Conventions

- C11, 4-space indent, 80 columns, `snake_case`, `struct foo` without typedefs.
- Every module: `foo_init()`, status enum `FOO_OK/FOO_EINVAL/...`, and
  `foo_status_string()`; no aborts, callers handle errors.
- Comments explain why, not what. No changelog comments.
- New pure logic goes in `kernel/lib/` with a matching `tests/host/test_*.c`
  added to `HOST_TESTS` in the Makefile; new ring 3 library logic goes in
  `user/lib/` with a matching `tests/host/test_u*.c`.
- New shell command: handler in `shell_cmds.c`/`shell_mem.c`/`shell_sched.c`/
  `shell_pci.c`/`shell_usb.c`, prototype in `shell_cmds.h`, table entry, `HELP`
  summary, and `scripts/verify-shell.py` expectation (count in the check name
  too).
- Shell output must not use `%*s` or `%-Ns`: `kprintf` pads numbers only. Pad
  text with `console_putc()` loops (see `shell_usb.c`).
- New kernel task for `START`: entry function plus a row in `kernel_tasks[]` in
  `shell_sched.c`; keep it silent (the shell owns the console) and make it
  yield, sleep or exit so the test can observe it.

## Workflow

- **Permanent instruction from the maintainer: commit and push to `main` after
  every milestone, and never leave one local.**  Work directly on `main`:
  `git checkout main && git add -A && git commit && git push origin main`.
  Do not create a work branch and do not open a pull request unless asked.  If
  a branch or PR was already made, push the work to `main` and delete the
  branch (local and remote).  Do not wait to be asked to push.
- Run `make test` (or at least `make test-host` plus the relevant
  `verify-*`) before committing; QEMU tests are the only way to catch boot and
  paging regressions.
- Do not touch real hardware or host disks: all tests use QEMU with images under
  `build/`.
