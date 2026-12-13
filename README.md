# PavanOS

An independent x86-64 operating system with its own kernel, its own persistent
file system and a Windows CMD-style command shell. No GUI: the system is
text-only, using VGA text mode and a serial console for output.

**Current milestone (6): process management and multitasking.** GRUB loads the
kernel through Multiboot 1, the boot stub switches to 64-bit long mode with a
4 GiB identity map and a direct map, the kernel installs its own IDT, remaps the
PIC, services the PS/2 keyboard on IRQ1 and the PIT on IRQ0, builds a physical
page allocator from the firmware memory map, installs a paging layer with
guarded map/unmap windows, runs a growable kernel heap with
`kmalloc`/`kfree`, and now schedules kernel threads: every task gets a 16 KiB
stack and a process control block, the timer preempts it after a 3 tick slice
and a round-robin scheduler picks the next one. The ATA disk and PavanFS from
milestone 4 still run on top of it, driven by the shell, which is itself the
main kernel thread.

```
PAVANOS
Operating System successfully started!
Kernel: Running
Architecture: x86_64
Interrupts: enabled
Keyboard: ready
Memory: 255 MiB usable, 65407 pages of 4 KiB, 65177 free
Paging: 4 KiB pages, 4 windows, NX enabled
Heap: 68 KiB mapped, 68 KiB free
Tasks: round-robin, 100 Hz timer, 3 tick slice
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
make verify-memory  # boot and exercise the memory subsystem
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

## Memory management

### Boot-time address space

The boot stub builds two 2 MiB-page mappings before `kmain` runs:

| PML4 slot | Virtual range | Purpose |
|---|---|---|
| 0 | `0x0000000000000000` - `0x00000000FFFFFFFF` | identity map of the first 4 GiB: kernel, VGA, stacks, every page the allocator hands out |
| 256 | `0xFFFF800000000000` - `0xFFFF8000FFFFFFFF` | direct map of the same 4 GiB, so `phys_to_virt(p)` works for any physical page |

Both use 2 MiB pages (four 1 GiB page directories), so the kernel costs 16 KiB of
page tables for 4 GiB of reachable memory. Everything else lives in four
dedicated windows:

| Window | Base | Size | Policy |
|---|---|---|---|
| `heap` | `0xFFFFA00000000000` | 256 MiB | map only; pages are never unmapped |
| `dma` | `0xFFFFB00000000000` | 128 MiB | map + unmap, cache disabled |
| `mmio` | `0xFFFFC00000000000` | 256 MiB | map + unmap, cache disabled |
| `test` | `0xFFFFD00000000000` | 128 MiB | map + unmap + demand paging |

`kmain` brings the subsystem up in a fixed order: `pmm_init()` (physical pages),
`vmm_init()` (paging windows and guards), `kheap_init()` (kernel heap),
`dma_init()`, then `isr_set_page_fault_hook(vmm_handle_page_fault)`.

### Physical memory manager

Three layers, each testable on its own:

| File | Responsibility |
|---|---|
| `kernel/lib/memmap.c` | validate and normalise the Multiboot memory map |
| `kernel/lib/physmap.c` | bitmap page allocator, no dependencies at all |
| `kernel/mm/pmm.c` | kernel policy: which pages are reserved, zeroing, statistics |

`memmap_parse()` walks the packed Multiboot 1 entries (variable `size`, no
ordering), rejects entries whose size or stride does not fit the buffer, drops
anything at or above 4 GiB (the kernel cannot address it), clamps a region that
straddles the boundary, sorts by base address and merges neighbours that
describe the same kind of memory. A loader without a memory map falls back to
`mem_lower`/`mem_upper`; a corrupt map that yields no usable entry also falls
back but keeps a `bad_entries` flag for diagnostics.

`physmap` keeps one bit per 4 KiB page (1 = used) in a bitmap owned by the
caller:

```c
int physmap_alloc(struct physmap *map, uint64_t count, uint64_t *first_page);
int physmap_alloc_aligned(struct physmap *map, uint64_t count, uint64_t align,
                          uint64_t *first_page);
int physmap_alloc_below(struct physmap *map, uint64_t count, uint64_t limit,
                        uint64_t *first_page);
int physmap_free(struct physmap *map, uint64_t first, uint64_t count);
```

Allocation is first fit over runs of free pages, so a request for *n* contiguous
pages is satisfied in one pass; alignment must be a power of two. `free` checks
the whole range before clearing any bit, so a double free is rejected as a unit
and counted (`double_frees`) instead of corrupting the bitmap. The kernel keeps
a 128 KiB bitmap in `.bss`, enough for 1 M pages (4 GiB).

`pmm_init()` starts with every page reserved, releases the usable regions, then
reserves, in this order:

| Region | Why |
|---|---|
| `0x0` - `0xFFFFF` (1 MiB) | real-mode IVT, BDA, EBDA, option ROMs, VGA text buffer |
| kernel image (`__kernel_start` - `__kernel_end`) | `.text`, `.rodata`, `.data`, `.bss`: boot page tables, the 16 KiB boot stack, the PMM bitmap, every static buffer |
| Multiboot info structure, memory map, command line, boot loader name | the loader wrote them; `kmain` still reads them |
| Multiboot modules | if GRUB ever loads one |
| page tables allocated later | they come from the PMM, so they are accounted automatically |
| `pmm_reserve(phys, len, name)` | explicit reservations for hardware the kernel knows about (MMIO, ACPI) |

Every page handed out is zeroed before it is returned, so a caller can never
observe firmware or previous-owner data. Allocation failures return `NULL`;
nothing in the PMM aborts or panics.

### Virtual memory manager

`kernel/mm/vmm.c` walks and edits page tables with 4 KiB granularity:

```c
int vmm_map(struct vmm_space *space, uint64_t virt, uint64_t phys, uint64_t flags);
int vmm_unmap(struct vmm_space *space, uint64_t virt);
int vmm_translate(struct vmm_space *space, uint64_t virt, uint64_t *phys);
int vmm_map_range(...);  int vmm_unmap_range(...);
```

Flags cover present/writable/user/global, `PCD`/`PWT` for device memory and `NX`
(the kernel enables `EFER.NXE` at boot). Missing intermediate tables are
allocated from the PMM and zeroed on demand; a large-page entry is reported as
an error instead of being silently split. `vmm_translate()` understands 2 MiB
and 1 GiB entries, so it also resolves addresses in the boot identity map.

Safety is structural rather than advisory. Before touching a page table entry,
`vmm_map()`/`vmm_unmap()` require all of:

1. the virtual address is page aligned,
2. the address is inside a window that has the matching capability
   (`heap` cannot unmap, `dma`/`mmio`/`test` can),
3. the address is not inside a protected range (`low memory`, `kernel image`,
   `direct map`, `identity map`).

Anything else returns `VMM_EPERM` and increments the `refused` counter. Because
the windows start at PML4 slot 320 and the boot mappings are slots 0 and 256,
a driver bug simply cannot unmap the kernel, the boot page tables or the direct
map.

`vmm_map_mmio(phys, size, &virt)` reserves an uncached window range, maps the
device registers with `PCD|PWT|NX` and returns a pointer to the exact register
address; `vmm_unmap_area()` releases both the mapping and the range.

`vmm_lazy_alloc(pages, &base)` reserves virtual space without backing it. The
first touch faults, `vmm_handle_page_fault()` allocates a zeroed page, maps it
and returns `true`, and the CPU retries the faulting instruction. A fault
anywhere else returns `false`, so the kernel still panics with `CR2` as before.
`vmm_lazy_release()` unmaps and frees the whole range again.

### Kernel heap

`kernel/lib/heap.c` is a boundary-tag allocator with 32-byte headers and 16-byte
payload alignment; `kernel/mm/kheap.c` instantiates it inside the heap window:

```c
void *kmalloc(size_t size);            void kfree(void *pointer);
void *kzalloc(size_t size);            void *kmalloc_aligned(size_t size, size_t align);
```

- First fit over an address-ordered block list, split on allocation, immediate
  coalescing on free, so a long run of allocations cannot fragment the arena.
- The arena starts at 64 KiB and grows through a callback that maps fresh pages
  at `base + size`; `heap_reserve()` grows it explicitly.
- `kmalloc_aligned()` splits an unaligned prefix into a free block so the
  payload lands exactly on the requested power-of-two boundary.
- Overflow checks: `size > max`, `size + header` overflow, `calloc` count × size
  overflow, and non-power-of-two alignments are all rejected with `NULL`.
- `kfree()` validates the pointer (inside the arena, valid header, not already
  free) and counts bad frees instead of corrupting the list.
- `heap_validate()` walks the list and reports broken links, adjacent free
  blocks and size mismatches; `MEM` and `MEMTEST` both use it.

### DMA memory for USB controllers

`kernel/mm/dma.c` packages the three things a host controller needs: physical
contiguity, alignment and cache behaviour.

```c
struct dma_buffer {
    void *virt;      /* uncached kernel mapping                     */
    uint64_t phys;   /* physical address handed to the controller   */
    uint64_t size;   /* rounded up to whole pages                   */
    uint64_t align;
    uint32_t pages;
    bool in_use;
};

int dma_alloc(uint64_t size, uint64_t align, struct dma_buffer *out);
int dma_free(struct dma_buffer *buffer);
uint64_t dma_virt_to_phys(const void *virt);
```

`dma_alloc()` reserves physically contiguous pages with the requested alignment
(8 bytes to 64 KiB, power of two), maps them `PCD|PWT|NX` in the DMA window,
zeroes them so a device never reads stale memory, and reports both addresses.
`dma_free()` unmaps the range, returns the pages and clears the descriptor, so a
double free is detected. Every failure path unwinds what it allocated.

### Diagnostics

| Command | Output |
|---|---|
| `MEM` | usable/free/used pages, largest run, allocation counters, memory map source, mapped pages, page-table pages, refusals, resolved faults, heap blocks and fragmentation, DMA buffers, the four windows with their capabilities, and every reserved region |
| `MEMTEST [pages]` | in-guest self test: page allocation with patterns and zeroing, 32-page contiguous and 64 KiB aligned allocation, heap allocate/free/reuse/coalesce, aligned heap allocation, virtual map/translate/unmap with guard refusals, demand paging, DMA buffers, then a leak check that accounts for page tables and heap growth |

`MEMTEST` runs against the real allocators, verifies every byte it writes, and
checks that physical memory returns to its starting state.

## Process management and multitasking

Milestone 6 makes the kernel multitasking. Every unit of execution is a kernel
thread with its own stack, the PIT interrupts 100 times a second and a
round-robin scheduler preempts the running thread when its slice expires. There
is still a single address space and no user mode: this milestone is about
reliable kernel threads, not about ring 3.

### Process control block

`kernel/include/proc.h` defines the PCB (`struct process`) and the process
table. The table is a fixed array of 64 slots, so creating a task never needs
the heap and cannot fail halfway through an allocation.

| Field | Meaning |
|---|---|
| `pid` | `0` idle thread, `1` main kernel thread (the shell), `2+` created tasks |
| `state` | `FREE`, `READY`, `RUNNING`, `BLOCKED`, `TERMINATED` |
| `name` | up to 15 printable characters, shown by `TASKLIST` |
| `stack_base`, `stack_size` | 16 KiB kernel stack, `0` when the thread uses the boot stack |
| `rsp` | saved kernel stack pointer while the thread is not running |
| `wake_tick` | scheduler tick at which a blocked thread becomes runnable |
| `cpu_ticks`, `switches` | per-thread accounting shown by `TASKLIST` |
| `entry_align` | `RSP % 16` observed at thread entry, must be `8` |
| `flags` | `IDLE` (runs only when nothing else can), `KERNEL`, `MAIN` (never killed) |

`kernel/lib/proc.c` is pure policy-free bookkeeping, so it is unit tested on the
host. The state machine is strict:

```
FREE --create--> READY --schedule--> RUNNING --slice--> READY
                    |                  |    \--block--> BLOCKED --wake--> READY
                    |                  |                  \--kill--> TERMINATED
                    \--kill----------> TERMINATED <--exit--/
TERMINATED --reap--> FREE
```

`proc_set_state()` rejects every other transition with `PROC_EBADSTATE`, which
turns a scheduler bug into an error code instead of a corrupted queue.
`proc_release()` is the one exception: it destroys a slot from any state because
it serves the reaper and failed-creation cleanup.

PIDs are handed out in order and never reused while the slot is alive; the
allocator skips a pid that is still in use after the counter wraps. The idle
thread takes pid 0 and the boot context pid 1 before any task is created.

### Kernel thread model

A thread is a stack plus a saved `struct interrupt_frame`. `thread_spawn()`
allocates four contiguous pages from the PMM (16 KiB, direct-mapped), writes a
canary at the bottom of the stack, builds the initial frame and puts the thread
on the ready queue. Nothing is copied from the creator, so a thread starts with
a completely clean context.

The initial frame is a normal interrupt frame with `rip` pointing at
`thread_entry_stub`, `cs`/`ss` set to the kernel selectors, `rflags` = `IF`, and
`rdi` pointing at the `struct thread_start` inside the PCB (entry point and
argument). The frame's `rsp` slot holds the stack top minus 8 and the return
address is stored there, so the entry point sees exactly what the System V ABI
requires: `RSP % 16 == 8` with a return address in place. The stub records that
alignment in `entry_align`, calls the entry point and terminates the thread if
the entry point ever returns.

`SCHED` reports the recorded alignment for every thread it has started, which is
how the QEMU test proves the ABI requirement (`aligned 4, misaligned 0`).

### Context switching

Switching happens on the interrupt return path, so preemption and voluntary
yields are the same code:

1. `isr_common` builds the frame, then calls `interrupt_dispatch(frame)`.
2. The scheduler decides who runs next and, for a switch, stores
   `current->rsp = frame` (the outgoing frame stays on the outgoing thread's
   stack) and returns the incoming thread's saved `rsp`.
3. `isr_common` loads that value into `%rsp` and falls through to the normal
   epilogue: pop the 15 general purpose registers, skip vector/error code,
   `iretq`.

Nothing is copied: the interrupted registers already live on the thread's own
stack, so resuming a thread is exactly "return from the interrupt that
preempted it". `thread_yield()` is a software interrupt (`int $0x30`, vector 48,
DPL 0), which is why a voluntary yield uses the same path.

The kernel keeps one address space, so page tables, the direct map, the heap
window and every driver mapping survive a switch untouched. Only `%rsp` changes.

### Timer interrupt

`kernel/drivers/pit.c` programs channel 0 of the 8253/8254 in mode 3 (square
wave) at 100 Hz, which is divisor 11932 from the 1.193182 MHz base. IRQ0 is
unmasked and routed to `pit_tick()` (the tick counter) and then to the scheduler
hook.

`interrupt_dispatch()` acknowledges the PIC **before** calling the handler,
because a handler may switch to another thread and the PIC must be free to
deliver the next interrupt meanwhile. Interrupt gates keep `IF` clear, so a
second interrupt stays pending until the handler returns - possibly on another
thread's stack.

The tick does four things: advance the scheduler clock, charge one tick to the
running thread, wake blocked threads whose `wake_tick` has arrived, and preempt
when the slice is used up and somebody else is ready.

### Scheduling algorithm

Round robin with a 3 tick slice (30 ms at 100 Hz):

- Every runnable thread sits in a FIFO ready queue exactly once.
- A running thread is *not* in the queue. When its slice expires, or when it
  yields, it is appended to the tail and the head is dispatched, which gives
  every runnable thread the same share of the CPU.
- `sched_pick()` skips entries that were killed while queued, and falls back to
  the idle thread when the queue is empty. The idle thread is never queued, so
  it only runs when nothing else can.
- `thread_sleep(n)` marks the thread `BLOCKED` with `wake_tick = now + n` and
  yields immediately; the timer makes it runnable again.
- `SCHED_TICK` with a single runnable thread renews the slice instead of
  rotating, so a lone task is never charged a pointless switch.

The policy lives in `kernel/lib/sched.c` and knows nothing about the CPU, so
`tests/host/test_sched.c` can run the real algorithm - including a 60 tick
three-thread round robin and the fairness check - without QEMU.

### Preventing unsafe switches

A switch is refused when:

- the scheduler has not started yet (early boot),
- the interrupted context had interrupts disabled (`RFLAGS.IF == 0`, i.e. a
  critical section),
- preemption is disabled by the console lock (`kprintf` must not be cut in half
  by another thread's output, so it raises a preemption depth counter that the
  timer respects - interrupts stay enabled),
- the decision keeps the current thread.

The clock and the slice still advance in those cases, so no tick is lost. A
voluntary yield is always honoured, because the thread itself gave up the CPU.

### Process lifecycle

1. **Create** - `thread_spawn()` reserves a PCB slot and a stack, builds the
   frame and appends the thread to the ready queue. `START` in the shell does
   this for a named kernel task.
2. **Run** - the scheduler switches into the thread on the next tick or when a
   yield happens. `TASKLIST` shows it as `RUNNING`.
3. **Block** - `thread_sleep()` sets `BLOCKED` and yields; the timer wakes it.
4. **Exit or kill** - a thread that returns from its entry point, calls
   `thread_exit()` or is terminated by `KILL` becomes `TERMINATED`. It is moved
   to the zombie list and yields; the scheduler never runs it again.
5. **Reap** - on the next scheduling decision, on a different stack, the reaper
   frees the stack pages back to the PMM and returns the PCB slot to the pool.
   Freeing is deferred because a thread cannot release the stack it is standing
   on. `MEM` free page counts prove that the pages come back.

`KILL` refuses pid 0 (idle) and pid 1 (the shell) with `Access is denied.`,
because terminating either one leaves the machine without a usable console.

### Shell commands

| Command | Behaviour |
|---|---|
| `TASKLIST` | Prints the task table: name, pid, state, CPU ticks, switches, stack size, `*` for the running thread |
| `KILL <pid>` | Terminates a task by pid; `Access is denied.` for the idle and main threads |
| `START [task]` | Starts a kernel task (`COUNT`, `ONCE`, `SLEEP`, `YIELD`), or lists the available task names |
| `SCHED` | Prints the policy, timer rate, uptime, switch counts, task states, idle share, stack alignment and reaper statistics |

The built-in tasks are silent on purpose - the shell owns the console:

| Task | Behaviour |
|---|---|
| `COUNT` | Busy loop that never yields, so it is only preempted |
| `YIELD` | Calls `thread_yield()` on every iteration |
| `SLEEP` | Blocks for 25 ticks, then repeats |
| `ONCE` | Increments a counter, exits, and is reaped |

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
| `MEM` | Prints the physical, paging, heap, DMA, window and reservation report |
| `MEMTEST [pages]` | Runs the in-guest memory self test (default 200 pages) |
| `TASKLIST` | Prints the task table (pid, state, CPU ticks, switches, stack) |
| `START [task]` | Starts a kernel task, or lists the task names |
| `KILL <pid>` | Terminates a task by pid; the idle and main threads are protected |
| `SCHED` | Prints scheduler statistics |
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
| `VER` | Prints `PavanOS [Version 0.6.0]` |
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
make verify-memory    # PMM/VMM/heap/DMA: boot report, MEM, MEMTEST, stress, leaks
make verify-sched     # scheduler: timer, tasks, blocking, KILL, reaping, stress
make verify-faults    # fault-injection builds must report and halt, not reboot
```

| Target | Coverage |
|---|---|
| `test-host` | 17622 checks: keyboard translation, ring buffer, tokenizer (including `>`/`>>`), path resolution, memfs, block layer bounds/errors, PavanFS format/mount/file/dir/rename/move/disk-full/inode-exhaustion/corruption/persistence, memory map parsing (unsorted, padded, truncated, corrupt, >4 GiB, fallback), bitmap allocation (first fit, alignment, exhaustion, double free, largest run), virtual range allocation (coalescing, 2000-step randomised alloc/free), the heap (coalescing, growth, exhaustion, alignment, corruption detection, 4000-step randomised alloc/free), the process table (pid allocation and wraparound, every legal and illegal state transition, slot reuse, name rules, table exhaustion), the scheduler (FIFO queue, three-thread round robin with the fairness bound, slice accounting, sleepers waking on the right tick, blocking, killing queued and running tasks, zombie dedup, preemption lock) and the PIT divisor arithmetic |
| `verify` | Serial banner, VGA text buffer via `pmemsave`, screen dump, PS/2 controller |
| `verify-keyboard` | QEMU `sendkey` scancodes replayed from the COM1 echo |
| `verify-shell` | 31 checks against the in-memory backend: prompt, help, all commands, quoting, errors, `CLS` verified in the VGA buffer, `EXIT` |
| `verify-disk` | 45 checks over three boots of one raw image: ATA detection, unformatted volume, `FORMAT`, file create/read/append/copy/rename/delete/move, directory create/remove, CMD error messages, `CHKDSK`, reboot persistence, read-only session leaves the image byte-identical, corrupted superblock detected and recovered |
| `verify-memory` | 30 checks: boot memory/paging/heap lines, `MEM` sections and windows, every `MEMTEST` stage, repeated runs leak nothing, 1000-page stress run, rejected parameters, and PavanFS still consistent afterwards (disposable 16 MiB image) |
| `verify-sched` | 37 checks: scheduler boot line, `TASKLIST` (idle, main thread, boot stack), `SCHED` counters and a timer that really advances, `START` creating tasks whose tick counts grow, the shell staying responsive next to a busy loop, a blocked sleeper, an exiting task being reaped, `KILL` (running, blocked, idle, main, unknown, non-numeric, usage), stacks returned to the PMM, ABI stack alignment at entry, ten-task create/kill stress with no leak, and `HELP`/`MD`/`MEMTEST`/`VER` still working |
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
  kmain.c       console, IDT, PIC, keyboard, memory init, ATA probe,
                PavanFS mount, shell
  include/      io.h, vga.h, serial.h, console.h, kstring.h, version.h,
                idt.h, isr.h, pic.h, keyboard.h, kb_translate.h, char_queue.h,
                shell.h, shell_cmds.h, shell_parse.h, path.h, ascii.h,
                block.h, ata.h, vfs.h, vfs_backend.h, pfs.h, memfs.h,
                multiboot.h, memmap.h, physmap.h, pmm.h, vmm.h, vrange.h,
                heap.h, kheap.h, dma.h, proc.h, sched.h, thread.h, pit.h
  arch/x86_64/  idt.c, isr_stubs.S, isr.c, pic.c, thread.c (stacks, frames,
                switch glue), thread_stub.S (thread entry)
  drivers/      vga.c, serial.c, keyboard.c, kb_translate.c, ata.c, pit.c
  fs/           block.c (registry), vfs.c (dispatch + paths), pfs.c, memfs.c
  mm/           pmm.c (physical policy), vmm.c (paging windows), kheap.c
                (kernel heap), dma.c (DMA buffers)
  shell/        shell.c (prompt + line editor), shell_cmds.c (commands),
                shell_mem.c (MEM, MEMTEST), shell_sched.c (TASKLIST, KILL,
                START, SCHED and the built-in kernel tasks)
  lib/          console.c, kstring.c, ascii.c, path.c, shell_parse.c,
                char_queue.c, memmap.c, physmap.c, vrange.c, heap.c, proc.c
                (process table), sched.c (round-robin policy)
tests/host/     test_kb_translate, test_char_queue, test_shell_parse,
                test_path, test_memfs, test_block, test_pfs, test_memmap,
                test_physmap, test_vrange, test_heap, test_proc, test_sched,
                test_pit
scripts/        qemu_harness.py, verify-boot.py, verify-keyboard.py,
                verify-shell.py, verify-disk.py, verify-memory.py,
                verify-sched.py, verify-faults.py
```

## Boot flow

1. GRUB reads the Multiboot 1 header and loads the segments, then jumps to
   `_start` in 32-bit protected mode.
2. `_start` zeroes `.bss`, builds PML4[0] (identity map) and PML4[256] (direct
   map at `0xFFFF800000000000`), each backed by four 1 GiB page directories of
   2 MiB pages covering the first 4 GiB, then sets `CR4.PAE`, `CR3`, `EFER.LME`
   and `CR0.PG`.
3. A far jump loads the 64-bit code segment; the stub passes the Multiboot magic
   and info pointer to `kmain`.
4. `kmain` initialises the console, IDT, PIC and keyboard, enables interrupts,
   then builds the memory subsystem: `pmm_init()` (bitmap from the Multiboot
   map, kernel/low memory/loader structures reserved), `vmm_init()` (windows,
   NX, protected ranges), `kheap_init()` (64 KiB heap that grows on demand),
   `dma_init()`, and installs the page-fault hook.
5. `thread_init()` builds the process table and the idle thread and installs the
   scheduler hook; `pit_init(100)` programs the timer and IRQ0 is unmasked.
6. `thread_start()` adopts the boot context as the main kernel thread (pid 1)
   and enables preemption, so the shell below runs as a thread that any task can
   be scheduled next to.
7. It probes the ATA disk, mounts PavanFS (or falls back to memfs) and runs the
   shell.

## Interrupt architecture

- **IDT**: 49 gates: vectors 0-31 for exceptions, 32-47 for remapped IRQs, 48
  for the yield software interrupt (`int $0x30`, DPL 0).
- **Stubs**: every vector pushes a dummy error code where needed and the vector
  number, then the shared prologue saves all 15 GPRs, calls
  `interrupt_dispatch()` and `iretq`s back. The return value of the dispatcher is
  a stack pointer: non-zero means "switch to that thread's saved frame before
  returning", which is how preemption and yields share one path.
- **Exceptions**: vector, name, error code, `RIP`, `CS`, `RFLAGS`, `RSP`, `SS`
  and `CR2` for page faults, then interrupts off and halt.
- **PIC**: remapped to `0x20`/`0x28`; IRQ0 (timer) and IRQ1 (keyboard) are
  unmasked. The ATA driver polls and leaves the IDE interrupt line masked
  (`nIEN`). Interrupts are acknowledged before the handler runs, because a
  handler may switch to another thread.

## Keyboard driver

PS/2 set 1, US layout, Shift/Ctrl/Alt/Caps Lock, letters, digits, symbols,
space, Enter, Backspace, Tab. `kb_translate()` is a pure function so it is unit
tested on the host. Characters go through a 256-byte ring buffer filled from
IRQ1; the shell consumes them with `keyboard_read_char()`.

## Live USB architecture (planned)

The long-term goal is a bootable PavanOS pendrive: boot from USB, run without
installing anything, leave the internal Windows disk untouched, and keep files on
the pendrive across reboots. Nothing in this milestone touches real hardware;
milestone 5 only makes sure the memory architecture can support it.

### What exists today

```
BIOS/UEFI -> GRUB (El Torito ISO) -> Multiboot 1 -> boot/boot.S -> kmain
disk: ATA PIO primary master (LBA28) -> block.h -> PavanFS
```

### BIOS boot from USB

A BIOS firmware treats the pendrive as `INT 13h` drive `0x80` (hard disk) or as
a superfloppy. Two viable images:

1. **Hybrid ISO** - `grub-mkrescue` already emits an El Torito image with an
   `isohybrid` MBR, so the same file can be written to a pendrive with `dd` and
   booted by BIOS firmware. This needs no kernel change at all.
2. **USB image with an MBR** - one active partition, GRUB `boot.img` in the MBR,
   `core.img` in the post-MBR gap, `/boot/grub` plus `/boot/kernel.elf` in the
   partition. This is the layout to build once USB mass storage works, because
   it can also hold the persistent PavanFS volume.

The kernel side is ready for both: it loads at 1 MiB, needs no BIOS calls after
`kmain` starts, and reads the whole memory map from Multiboot 1. The Multiboot
`boot_device` field (currently unused) identifies the BIOS drive the kernel was
loaded from, which is how the kernel will know which device holds the volume.

### UEFI boot from USB

UEFI firmware has no BIOS disk services: it reads a FAT32 EFI System Partition
and runs `\EFI\BOOT\BOOTX64.EFI`. Two options, in order of effort:

1. **GRUB EFI + Multiboot2** - ship `BOOTX64.EFI` (GRUB), `grubx64.efi` and a
   `grub.cfg` with `multiboot2 /boot/kernel.elf`. This needs a Multiboot2 header
   in the kernel and a Multiboot2 info parser. The memory-map parser is already
   written against a normalised `struct memmap`, so Multiboot2 becomes another
   front end that fills the same structure.
2. **A native UEFI loader** - a small `BOOTX64.EFI` that opens
   `\boot\kernel.elf` through the Simple File System protocol, reads it into
   `AllocatePages` memory, calls `ExitBootServices`, installs identity page
   tables and jumps to `kmain`. The UEFI memory map maps directly onto
   `struct memmap` (`EFI_CONVENTIONAL_MEMORY` -> available, everything else ->
   reserved), and `pmm_init()` needs a variant that takes that array instead of
   a Multiboot structure.

### USB storage

The pendrive is a USB mass storage device behind an xHCI (USB 3) or EHCI (USB 2)
controller, not an IDE disk. The driver work that follows milestone 5:

1. **PCI enumeration** - find the controller, read its BARs.
2. **Register access** - `vmm_map_mmio(bar, size, &regs)` gives an uncached
   mapping; the identity map is cacheable and must not be used for registers.
3. **Controller memory** - xHCI needs a device context base array, a command
   ring, event ring and segment table, all page aligned, physically contiguous
   and reachable by the controller: `dma_alloc(size, 64)` for every one of them.
4. **USB mass storage** - bulk-only transport (CBW/CSW) with SCSI `READ(10)` and
   `WRITE(10)`, or UAS for USB 3 devices; transfer buffers come from
   `dma_alloc()`, and their physical addresses are what the controller gets.
5. **Block device** - the driver registers a `struct block_device`, so PavanFS
   mounts the pendrive with no file-system change at all.
6. **Boot device selection** - mount the volume on the device the kernel booted
   from (Multiboot `boot_device`, or the EFI device path), and never probe or
   write the internal ATA disk unless the user explicitly targets it.

What milestone 5 already provides for this:

| Requirement | Facility |
|---|---|
| physically contiguous memory | `pmm_alloc_pages()` / `pmm_alloc_pages_aligned()` |
| correctly aligned DMA buffers | `dma_alloc(size, align)`, 8 B - 64 KiB |
| physical address translation | `vmm_translate()`, `dma_virt_to_phys()`, direct map |
| reserved memory regions | `pmm_reserve()`, `pmm_reserved_regions()` |
| safe allocate/release | `dma_alloc()`/`dma_free()`, unwinding failure paths, stats |
| MMIO windows | `vmm_map_mmio()` with `PCD`/`PWT` |
| cache discipline | uncached mappings plus explicit `block_flush()` |

### Persistence and safety

PavanFS already writes through and flushes, so a pendrive volume survives an
unclean unplug the same way it survives `Ctrl+C` in QEMU. The remaining work is
identifying the boot device, binding the USB driver to it, and keeping every
write on that device. All development stays in QEMU, with
`-device qemu-xhci -drive if=none,id=usb0 -device usb-storage,drive=usb0`, so no
real disk is ever written by the test suite.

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
- Memory: one address space for everything (kernel and shell share it), no
  user mode, no copy-on-write, no swap, no page reclaim, no NUMA. The kernel can
  address 4 GiB of physical memory (2 MiB boot pages); RAM above that is
  reported and ignored.
- Page-table pages and heap pages are never returned to the PMM (the heap grows
  and keeps its pages), and at most 8 demand-paged regions and 64 free virtual
  ranges per window can exist at once.
- Processes are kernel threads: one address space, ring 0 only, no user mode,
  no `fork`/`exec`, no signals, no per-process memory protection. Every task can
  reach every byte of the kernel.
- The process table is a fixed array of 64 slots, stacks are a fixed 16 KiB
  (four pages) and there is no stack guard page - an overflow is detected after
  the fact by the canary at the bottom of the stack (`SCHED` reports it), not
  prevented.
- Round robin only: no priorities, no deadline scheduling, no CPU affinity, no
  load balancing. A task that spins forever is only stopped by the preemption
  slice, and every task has the same weight.
- Single CPU. The APs stay in the firmware's halt loop, and the scheduler is
  written for one CPU: there are no locks, only interrupt masking and a
  preemption depth counter. Nothing is SMP safe yet.
- No `join`/`wait`, no exit codes visible from the shell, no task arguments, no
  named task instances (`START COUNT` twice gives two `COUNT` rows), and a task
  cannot create another task.
- `thread_sleep()` is the only blocking primitive, so there is no I/O wait, no
  semaphore, no mutex and no message queue. The shell never blocks, it polls the
  keyboard ring buffer and halts between keystrokes.
- No floating point in kernel threads: the build uses `-mgeneral-regs-only`, and
  no FPU/SSE state is saved on a context switch.
- `MEMTEST` covers the allocators, not concurrency.
- Serial input is still output-only, and there is no networking or USB support
  yet.

## Next milestone

Not started; milestone 6 must be approved first. Natural candidates: user mode
(ring 3 with a per-process address space, `int 0x80`/`syscall` entry and a
loader for flat binaries), which builds directly on the PCB and the scheduler,
or the Live USB work (xHCI, USB mass storage) that the memory and task layers
were prepared for.
