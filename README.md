# PavanOS

An independent x86-64 operating system with its own kernel, its own persistent
file system and a Windows CMD-style command shell. No GUI: the system is
text-only, using VGA text mode and a serial console for output.

**Current milestone (20): integration, hardware validation and the PavanOS 1.0 release candidate.**
GRUB loads the kernel through Multiboot 1 on BIOS and Multiboot 2
on UEFI, the boot stub switches to 64-bit long mode with a 4 GiB identity map
and a direct map, the kernel installs its own IDT, remaps the PIC, services the
PS/2 keyboard on IRQ1 and the PIT on IRQ0, builds a physical page allocator
from the firmware memory map, installs a paging layer with guarded map/unmap
windows, runs a growable kernel heap with `kmalloc`/`kfree`, and schedules
tasks: every task gets a 16 KiB stack and a process control block, the timer
preempts it after a 3 tick slice and a round-robin scheduler picks the next
one. Milestone 9 adds ring 3: a user program gets its own PML4, a private data
page and a guarded stack, runs at CPL 3 and calls the kernel through `int
0x80`; a fault in user mode kills that process and nothing else. Milestone 10
gives ring 3 its own file descriptors: `OPEN`, `CREATE`, `FREAD`, `FWRITE`,
`STAT`, `OPENDIR`/`READDIR`, `DELETE`, `MKDIR`/`RMDIR` and `CLOSE` reach
PavanFS through a per-process descriptor table, every path and buffer is
validated against the process address space, and a read-only volume is
refused in the kernel. Milestone 11 adds a static ELF64 loader: `RUN` starts
embedded PEXE and ELF images, `EXEC` loads either format from `C:`, and every
`PT_LOAD` segment is validated, mapped with the right NX/write bits and
entered with a System V `argc`/`argv` stack. Milestone 12 gives ring 3 a
process tree: `SPAWN` starts a child and returns its PID, `WAIT` collects its
exit status (blocking, `WNOHANG` or wait-any), `GETPPID` reports the parent,
and a parent that exits first leaves a running orphan that the kernel reaps
when it finishes. A child that exits before its parent stays a zombie until
`WAIT` releases its slot, and `KILL` on a blocked parent orphans the child
cleanly. Milestone 13 adds a freestanding user-space standard library
(string, memory, formatted output, file streams, directories and process
wrappers), a shared startup shim that accepts `uapp_main(argc, argv)` next to
the legacy entry points, and ten demonstration applications built from that
library; `make verify-libc` runs them over a PavanFS image and across a reboot.
Milestone 14 gives every ring 3 process a private heap: `SYS_HEAP_GROW` maps
pages into a fixed window in `PML4[1]`, and a freestanding boundary-tag
allocator in the user library implements `malloc`, `free`, `calloc`, `realloc`
and `aligned_alloc` on top of it. The seven `HEAP` demos exercise allocation,
zeroing, resizing, fragmentation, coalescing, exhaustion and parent/child
cleanup; `make verify-heap` checks them plus `KILL` and repeated-run reclamation.
Milestone 15 turns `SYS_READ` into a blocking call and adds event-driven wait
queues: a process sleeps on an intrusive FIFO and is woken by the keyboard IRQ,
a timeout or its own exit, instead of polling. `SYS_READ_TIMEOUT` adds bounded
waits, the shell uses the same primitive for its line editor, and the console
owner is killed by the foreground interrupt (Ctrl+C) without leaving a waiter
behind. `make verify-blocking` checks blocking, wake-up latency, idle CPU,
timeouts, multiple waiters, KILL and orphan cleanup.
Milestone 16 adds inter-process communication. `SYS_PIPE` creates a bounded
4 KiB byte stream with separate read and write descriptors, `SYS_MQ_CREATE`
creates a fixed-size message queue, and `SYS_DUP`/`SYS_DUP2` share either kind
of handle. `SYS_SPAWN_FDS` lets a parent pass descriptors to a child at the
same numbers and redirect the child's `SYS_READ`/`SYS_WRITE` to a pipe. A full
pipe blocks its writer, an empty pipe blocks its reader, the last close wakes
the opposite side (EOF or `EPIPE`), and every descriptor is released by the
normal exit, fault, KILL and reaper paths. The shell parses `|` and runs
two-command pipelines, including `DIR | FIND text`. `make verify-ipc` checks
pipes, queues, all four pipeline shapes, blocking, KILL cleanup and repeated
launches.
Milestone 17 adds anonymous mappings, mapping-level protection and explicit
guard-page diagnostics: `SYS_MMAP`, `SYS_MUNMAP`, `SYS_MPROTECT` and
`SYS_VM_INFO` work inside a fixed 64 MiB per-process window, with page-table
pruning and fault reports for guard, protection and NX violations.
Milestone 18 makes the hardware layer explicit and testable: a small static
driver registry matches PCI devices by vendor/device/class/subclass/programming
interface, ACPI discovery validates the RSDP, RSDT/XSDT and MADT without writing
firmware memory, the ATA driver probes both drives on the primary channel and
reports identify data, AHCI/SATA controllers are detected but deliberately not
claimed as supported, and a USB HID boot keyboard is driven through a polled
interrupt IN endpoint. `DEVICES`, `DRIVERS`, `HWINFO`, `ACPI` and `ATA` expose
the result, and `make verify-hw` covers the PC, Q35/AHCI, USB HID and USB
storage paths. The ATA disk and PavanFS from milestone 4, the xHCI driver and
USB mass storage from milestone 7, the hybrid USB image from milestone 8 and
the shell still run on top of it.
Milestone 19 hardens the storage path: PavanFS mount is transactional and
rejects a damaged superblock without losing the previous mount, `CHKDSK`
cross-checks inode and block bitmaps, reference counts, directory names and
block ownership, and `UNMOUNT` refuses while a ring 3 process holds a
descriptor.  File reads and writes reject out-of-range offsets instead of
creating holes, volume discovery reuses partition slices, and ATA/USB
transfers recover from a bounded error with an explicit status.  `make
verify-storage` covers four boots of one image: clean format, persistence,
inode corruption and directory corruption, with `FORMAT C:` as the recovery
path.
Milestone 21 adds a read-only NVMe driver and ACPI power management.  The
driver claims a PCI NVMe controller, maps BAR0, builds one admin and one I/O
queue pair, identifies the controller and namespace 1, and registers the
namespace as a read-only block device that only ever submits NVM Read
commands; a namespace that already holds PavanFS mounts as `C:` and is
readable with `DIR`, `TYPE`, `CHKDSK` and the ring 3 file calls, while `COPY`,
`DEL` and `FORMAT` are refused.  `SHUTDOWN` and `REBOOT` use the FADT PM1
control block and reset register and halt when ACPI describes no such path,
`POWER` shows which path exists, and `NVME` reports the controller, the
namespace geometry and the init stage a failed probe stopped at.
`make verify-nvme` boots a formatted and a blank namespace and proves the
image is byte-identical afterwards.
Milestone 20 is the 1.0 release candidate: the public interfaces are frozen,
the release bundle is built with `make release` (ISO, hybrid USB image,
manifest and SHA-256 checksums), and the full matrix is exercised on
disposable QEMU images.  The candidate also closes four hardening gaps found
during the audit: a four-byte PEXE file can no longer be read past its buffer,
PEXE headers can no longer underflow `file_size` or overflow the image size
limit, an oversized alignment cannot move the user allocator's pointer outside
its arena, and an enormous `SYS_SLEEP` value saturates instead of wrapping to
an immediate wake-up.  `make verify-liveusb` boots a disposable
copy of the USB image twice and proves that files created on the live medium
survive the reboot.

```
PAVANOS
Operating System successfully started!
Kernel: Running
Architecture: x86_64
Interrupts: enabled
Keyboard: ready
Memory: 255 MiB usable, 65407 pages of 4 KiB, 65053 free
Paging: 4 KiB pages, 4 windows, NX enabled
Heap: 68 KiB mapped, 68 KiB free
Tasks: round-robin, 100 Hz timer, 3 tick slice
User mode: ring 3, int 0x80, 100 user programs (63 PEXE, 37 ELF64), per-process page tables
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
    xorriso mtools dosfstools nasm gdb ovmf
```

`qemu-img` (from `qemu-utils`) is used to create the disk image when present;
`truncate` is the fallback. No cross-compiler is required: the host `gcc` targets
`x86_64-linux-gnu` and is used in freestanding mode.

The USB tests need a QEMU that provides `qemu-xhci` and `usb-storage`:

```bash
qemu-system-x86_64 -device help | grep -E 'qemu-xhci|usb-storage'
```

## Build and run

```bash
make             # build build/kernel.elf (validates the Multiboot header)
make iso         # build build/pavanos.iso (GRUB El Torito image)
make disk        # create build/disk.img (16 MiB raw image, zeroed)
make run-disk    # boot with the disk attached (curses + serial)
make run-usb     # boot with an emulated xHCI controller and a 16 MiB stick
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

Flags cover present/writable/global, `PCD`/`PWT` for device memory and `NX`
(the kernel enables `EFER.NXE` at boot); the kernel window API rejects
`VMM_USER`, because user leaves are built by `uspace_map_page()`. Missing
intermediate tables are allocated from the PMM and zeroed on demand; a
large-page entry is reported as an error instead of being silently split.
`vmm_translate()` understands 2 MiB and 1 GiB entries, so it also resolves
addresses in the boot identity map.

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
| `flags` | `IDLE` (runs only when nothing else can), `KERNEL`, `MAIN` (never killed), `USER` (ring 3, own address space) |
| `parent_pid` | the spawning process, `0` for the kernel and for orphans |
| `wait_pid`, `wait_status_ptr`, `wait_flags` | `SYS_WAIT` state while the parent is blocked |
| `exit_status`, `resources_freed` | status for the parent and the release-once guard |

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
  reports: bad inode types, a root that is not a directory, sizes beyond the
  format limit, block pointers out of range, blocks referenced but not marked
  used, blocks claimed twice, leaked blocks, entries pointing at free inodes,
  invalid or duplicate names, orphaned inodes and multiply-linked inodes.  The
  scan is read-only and bounded by the inode and block counts, so a corrupt
  size or pointer is reported instead of being followed.
- `pfs_mount()` is transactional: the superblock, bitmaps, root inode and
  geometry are read into local state first, and the previous mount is kept if
  any check or read fails.  `pfs_unmount()` clears the in-memory mount without
  erasing the volume, so `FORMAT C:` can still prepare the selected disk
  afterwards.
- File reads and writes validate the offset against the inode size before any
  block lookup.  PavanFS has no sparse files, so a write past the end returns
  `EINVAL` instead of silently allocating a hole; zero-length operations are
  no-ops.
- A failed allocation during create, write, rename or move rolls back the
  inode and block bits it just set.  A directory that needs another block
  writes the bitmap before the inode, and frees that block if the inode update
  fails.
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
| `TASKLIST` | Prints the task table (pid, state, CPU ticks, switches, stack, type, parent PID) |
| `START [task]` | Starts a kernel task, or lists the task names |
| `KILL <pid>` | Terminates a task by pid; the idle and main threads are protected |
| `SCHED` | Prints scheduler statistics |
| `RUN [program] [args...]` | Lists the embedded ring 3 programs, or starts a PEXE or ELF64 program with an initial `argc`/`argv` stack |
| `EXEC <path> [args...]` | Loads a PEXE or ELF64 executable from `C:` and starts it in ring 3 |
| `SPAWN <program> [args...]` | Starts an embedded or file-backed program as a child of the shell and prints its PID |
| `USERINFO` | Selectors, TSS, user layout and every user process with its CR3, page count and open descriptor count |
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
| `CHKDSK [/F]` | Runs the read-only PavanFS consistency scan and prints the summary and problem categories; `/F` is refused |
| `PCI [address]` | Lists PCI devices, or shows one device in detail (`PCI 4`, `PCI 00:04.0`) |
| `USB [rescan]` | Lists the xHCI controller, the attached devices and the volumes |
| `USBINFO <n>` | Shows one device: descriptors, endpoints, storage statistics, controller registers |
| `MOUNT [n]` | Lists the volumes, or mounts volume `n` as drive `C:` |
| `UNMOUNT [C:]` | Unmounts drive `C:` after refusing if a ring 3 process has an open handle; the volume stays selected for `FORMAT C:` |
| `VER` | Prints `PavanOS [Version 1.0.0-rc1]` |
| `EXIT` | Leaves the interpreter and idles the kernel |
| `IPC` | Shows active pipes/queues and cumulative IPC counters |
| `FIND "text"` | Prints the lines of a pipeline that contain `text` |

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
make verify-storage   # PavanFS integrity: CHKDSK categories, UNMOUNT, corruption
make verify-memory    # PMM/VMM/heap/DMA: boot report, MEM, MEMTEST, stress, leaks
make verify-sched     # scheduler: timer, tasks, blocking, KILL, reaping, stress
make verify-user      # ring 3: RUN, syscalls, fault isolation, address spaces, leaks
make verify-elf       # ELF64 loader: RUN/EXEC, argv, malformed images, leaks
make verify-process   # parent/child: SPAWN, WAIT, orphans, zombies, leaks
make verify-libc      # user library: strings, formatting, files, spawn, reboot
make verify-heap      # user heap: malloc/calloc/realloc, fragmentation, KILL, leaks
make verify-blocking  # blocking SYS_READ, wait queues, timeouts, Ctrl+C, orphans
make verify-ipc       # pipes, message queues, descriptor inheritance, pipelines
make verify-vm        # user mmap, mprotect, guard pages, NX and page reclaim
make verify-usb       # xHCI + USB stick: enumeration, FORMAT, files, reboot, MOUNT
make verify-hw        # PCI/ACPI/driver registry, ATA, AHCI detection, USB HID
make verify-nvme      # NVMe namespace: read-only mount, reads, refused writes
make verify-power     # ACPI power paths: POWER, a real reboot and power-off
make verify-faults    # fault-injection builds must report and halt, not reboot
make usb-image        # build/pavanos-usb.img: hybrid MBR, GRUB BIOS + UEFI, FAT32
make verify-usb-image # boots that image on BIOS and on UEFI (OVMF)
make verify-liveusb   # Live USB persistence: two boots of a disposable copy
make release          # build/release: ISO, USB image, manifest and SHA-256SUMS
```

Writing the image to a stick and booting it: see **Live USB boot** below.

| Target | Coverage |
|---|---|
| `test-host` | 23597 checks: keyboard translation, ring buffer, tokenizer (including `>`, `>>` and `|`), path resolution, memfs, block layer bounds/errors/partition slices/read-only devices, volume discovery and the Live USB read-only policy (ATA vs USB by bus provenance, MOUNT/FORMAT/direct-write refusal, byte-identical internal disk), PavanFS format/mount/file/dir/rename/move/disk-full/inode-exhaustion/corruption/persistence, memory map parsing (unsorted, padded, truncated, corrupt, >4 GiB, fallback), bitmap allocation (first fit, alignment, exhaustion, double free, largest run), virtual range allocation (coalescing, 2000-step randomised alloc/free), the heap (coalescing, growth, exhaustion, alignment, corruption detection, 4000-step randomised alloc/free), the process table (pid allocation and wraparound, every legal and illegal state transition, slot reuse, name rules, table exhaustion), the scheduler (FIFO queue, three-thread round robin with the fairness bound, slice accounting, sleepers waking on the right tick, blocking, wait-queue wake one/all, timeout versus event wake, killing queued and running tasks, zombie dedup, preemption lock), the intrusive wait queue (FIFO order, single membership, middle removal, destroy, stale entries), the PIT divisor arithmetic, PCI configuration addressing/BAR decoding, and USB descriptor parsing plus the mass storage CBW/CSW/SCSI command set, the user-space string/memory/formatter/conversion library (NULL handling, bounds, overlap, width/precision, truncation, tokenizer reentrancy), the user heap allocator (splitting, coalescing, alignment, aligned reallocation, oversized alignment, growth failure, invalid and double free, overflow, fragmentation), PEXE header validation including `file_size < text_size` and size-limit overflow, the user VM request policy (page rounding, protection legality, overflow, range fit), page-fault error decoding, and the IPC core (pipe ring wrap, reference counts, wake flags, queue bounds and stats) |
| `verify` | Serial banner, VGA text buffer via `pmemsave`, screen dump, PS/2 controller |
| `verify-keyboard` | QEMU `sendkey` scancodes replayed from the COM1 echo |
| `verify-shell` | 31 checks against the in-memory backend: prompt, help, all commands, quoting, errors, `CLS` verified in the VGA buffer, `EXIT` |
| `verify-storage` | 25 checks over four boots of one raw image: clean `CHKDSK`, `CHKDSK /F` refusal, busy `UNMOUNT` with a ring 3 descriptor, unmount/mount persistence, `MEM` page stability, an impossible inode size, a directory entry with a free inode, safe `TYPE`/`DIR`, and `FORMAT` recovery after each corruption |
| `verify-disk` | 45 checks over three boots of one raw image: ATA detection, unformatted volume, `FORMAT`, file create/read/append/copy/rename/delete/move, directory create/remove, CMD error messages, `CHKDSK`, reboot persistence, read-only session leaves the image byte-identical, corrupted superblock detected and recovered |
| `verify-memory` | 32 checks: boot memory/paging/heap lines, `MEM` sections and windows, every `MEMTEST` stage, repeated runs leak nothing, 1000-page stress run, rejected parameters, and PavanFS still consistent afterwards (disposable 16 MiB image) |
| `verify-sched` | 39 checks: scheduler boot line, `TASKLIST` (idle, main thread, boot stack), `SCHED` counters and a timer that really advances, `START` creating tasks whose tick counts grow, the shell staying responsive next to a busy loop, a blocked sleeper, an exiting task being reaped, `KILL` (running, blocked, idle, main, unknown, non-numeric, usage), stacks returned to the PMM, ABI stack alignment at entry, ten-task create/kill stress with no leak, and `HELP`/`MD`/`MEMTEST`/`VER` still working |
| `verify-user` | 37 checks: the boot line, `USERINFO` before and after a run, `RUN` listing and rejection, `SYS_WRITE`/`GETPID`/`YIELD`/`SLEEP`/`EXIT` from ring 3, page fault and `#GP` containment, `SYS_READ` from the keyboard, two live processes with distinct CR3 values, `TASKLIST` task types, `KILL`, and page counts that stay flat across repeated runs, faults and kills |
| `verify-elf` | 23 checks: boot counts, `RUN` listing, ELF64 `argc`/`argv`, exit status, PavanFS I/O from ELF, a ring 3 fault, all nineteen malformed ELF fixtures, file-backed `EXEC` for ELF and PEXE including a four-byte truncated PEXE, missing/directory errors, and flat page counts across repeated runs |
| `verify-process` | 42 checks: boot counts, `SPAWN`/`WAIT`/`GETPPID`, the parent PID in `TASKLIST`, `WNOHANG`/blocking/wait-any, `ECHILD` and `EINVAL`, an ELF64 child with `argv`, three concurrent children, process-table exhaustion with every zombie reclaimed, an orphan that keeps running, file-backed `SPAWN` of PEXE and ELF, bad/missing programs, `KILL` of a blocked parent, and flat page counts |
| `verify-libc` | 26 checks over two boots of one PavanFS image: boot counts (63 PEXE, 37 ELF64), the ten demo programs, `STRINGTEST`/`MEMTEST`/`FORMATTEST`, `ECHO` argv including a quoted argument, `CAT` content and errno text, `COUNT` line/word/byte counts, `COPY` plus `TYPE`/`DIRLIST` verification, `FILETEST`, `SPAWNDEMO` with PEXE and ELF64 children, usage exit statuses, flat page counts across three runs, `CHKDSK`, and reboot persistence |
| `verify-heap` | 39 checks: boot counts (63 PEXE, 37 ELF64), `RUN` listing, all seven `HEAP` demos, `HEAPCHILD` with four waited children plus one orphan, two concurrent `HEAPSTRESS` instances, live heap pages in `USERINFO`, `KILL` of an allocation loop, three repeated runs with flat page counts, and the existing PEXE/ELF64 demos |
| `verify-blocking` | 41 checks: `VER`/`RUN` listing, `BLOCKREAD` blocks before input and wakes with bounded latency, partial reads, zero-length and invalid buffers, repeated reads, `MULTIWAIT` with two waiters and exclusive consumption, `READTIMEOUT` timeouts and event wake, `SCHED` blocks/wakes/timeouts and idle CPU, a child running while its parent is blocked, three `INPUTSTRESS` cycles, Ctrl+C killing a blocked heap holder, an orphaned blocked child, `KILL` of a blocked `WAIT` parent, existing PEXE/ELF64 input, and flat page counts |
| `verify-ipc` | 22 checks: M16 version, `RUN` listing, `PIPEDEMO`, `IPCDEMO`, `MQDEMO`, `PIPESTRESS`, `PIPEBLOCK`, `IPCFAIL`, all four `|` pipeline shapes (`help | pipecat` included), `PIPEIDLE` blocked in a read then `KILL`, active IPC objects back to zero, no user process left, flat page counts after repeated runs, and the existing PEXE/ELF64 images |
| `verify-vm` | 26 checks: M17 version, boot counts, `RUN` listing, `VMTEST`, `MAPTEST`, `UNMAPTEST`, `VMSTRESS` (800 mappings), `MEMISOLATION` with a child, `KILL` of the `VMCHURN` mmap loop, read-only write fault, NX instruction-fetch fault, stack-guard fault, shell survival, repeated runs with a flat free page count, and existing PEXE/ELF64 images |
| `verify-userfs` | 27 checks over two boots of one PavanFS image: `FORMAT`, `FCREATE`, `FREAD`, `FAPPEND`, `FDIR`, `FSTAT`, `FREMOVE`, `FERRORS`, two concurrent `FMULTI` processes, `FHOLD` exiting with an open descriptor, `DEL` invalidating another process's handle, repeated runs leaving pages and blocks unchanged, `CHKDSK`, and reboot persistence |
| `verify-nvme` | 18 checks over two boots of one 16 MiB namespace: the controller is brought up as a read-only block device, `NVME` reports identity/geometry/policy, `MOUNT` lists and mounts it as `C:`, `DIR`/`TYPE`/`CHKDSK` read a real PavanFS volume, `COPY`/`DEL`/`FORMAT` are refused, the read counter advances, the image is byte-identical afterwards, and a blank namespace is reported unformatted and never mounted or formatted |
| `verify-power` | 11 checks: `POWER` reports the shutdown and reset paths, `HELP SHUTDOWN`/`HELP REBOOT`, `REBOOT` replays the boot banner and the shell works afterwards, and `SHUTDOWN` really ends the QEMU process instead of claiming a power-off it did not perform |
| `verify-hw` | 28 checks: PCI and ACPI discovery on PC, `ACPI`/`PCI`/`DRIVERS`/`HWINFO` output, ATA failure reporting, Q35 AHCI detection without claiming a driver, `PCI` detail, `POWER`, `NVME` on a machine without a controller, the NVMe driver registration, USB HID enumeration and typed input, HID report counters, and USB mass-storage driver binding |
| `verify-usb` | 38 checks over four boots: xHCI detection, device enumeration, `USB`/`USBINFO` output, `FORMAT` on a stick, `PAVANFS1` superblock on the image, file create/read/copy, `CHKDSK`, reboot persistence, read-only session leaves the image byte-identical, `MOUNT` switching between the ATA disk and the stick, a controller with no device attached, and live mode keeping the internal ATA disk read-only while the stick owns `C:` |
| `verify-faults` | `#BP` and `#PF` dumps with `CR2`, halting instead of rebooting |
| `verify-usb-image` | one image, two boots: BIOS (GRUB 2 `boot.img`/`core.img` from the MBR) and UEFI (OVMF runs `BOOTX64.EFI`), then a third UEFI boot that counts lit pixels in the firmware framebuffer, because UEFI machines have no VGA text mode |
| `verify-liveusb` | Live USB persistence over two UEFI boots of a disposable copy: live-mode boot, `MD`/`ECHO`/`COPY` on `C:`, `CHKDSK`, then reboot and verify the file, its contents, the nested copy and a clean file system; the original release image is hashed before and after |
| `release` | validates the ISO descriptor and the USB MBR/FAT32/PavanFS layout, copies the ISO, USB image and documentation into `build/release`, and writes `SHA256SUMS` plus `RELEASE-MANIFEST.txt` |

Disk test artifacts: `build/disk-test.img` plus the per-boot serial logs
`build/disk1-serial.log`, `build/disk2-serial.log`, `build/disk3-serial.log`;
the M19 scan uses `build/storage-test.img` and `build/storage1..4-serial.log`.
The USB tests use `build/usb-test.img` (stick) and `build/usb-ata-test.img`
(ATA disk) and never touch a real device.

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
                heap.h, kheap.h, dma.h, proc.h, sched.h, wait_queue.h, thread.h,
                pit.h,
                pci.h, pci_io.h, xhci.h, usb.h, usb_core.h, usb_msc.h,
                usb_storage.h, syscall.h, user.h, user_abi.h, user_fs.h,
                user_exec.h, user_image.h, elf.h, uspace.h, uptr.h
  arch/x86_64/  idt.c, isr_stubs.S, isr.c, pic.c, pci_io.c (0xCF8/0xCFC),
                thread.c (stacks, frames, switch glue), thread_stub.S,
                syscall.c (int 0x80 dispatch), user.c (ring 3 setup,
                iretq frame, fault containment)
  drivers/      vga.c, serial.c, keyboard.c, kb_translate.c, ata.c, pit.c,
                acpi.c (RSDP/RSDT/XSDT discovery), xhci.c (host controller),
                usb_core.c (enumeration), usb_storage.c (Bulk-Only Transport +
                SCSI), usb_hid.c (boot keyboard)
  fs/           block.c (registry), vfs.c (dispatch + paths), pfs.c, memfs.c,
                user_fs.c (ring 3 descriptors), user_exec.c (SPAWN/EXEC)
  mm/           pmm.c (physical policy), vmm.c (paging windows), kheap.c
                (kernel heap), dma.c (DMA buffers), uspace.c (per-process
                address spaces)
  shell/        shell.c (prompt + line editor), shell_cmds.c (commands),
                shell_mem.c (MEM, MEMTEST), shell_sched.c (TASKLIST, KILL,
                START, SCHED and the built-in kernel tasks), shell_pci.c (PCI),
                shell_usb.c (USB, USBINFO, MOUNT), shell_user.c (RUN,
                SPAWN, EXEC, USERINFO)
  lib/          console.c, kstring.c, ascii.c, path.c, shell_parse.c,
                char_queue.c, memmap.c, physmap.c, vrange.c, heap.c, proc.c
                (process table), sched.c (round-robin policy), wait_queue.c
                (intrusive FIFO), pci.c (pure config-space logic), acpi.c
                (table validation and MADT parsing), driver.c (driver registry
                and PCI matching), usb.c (descriptors), usb_msc.c (BOT/SCSI
                encoding), uptr.c (user pointer arithmetic), user_image.c
                (PEXE validation), elf.c (ELF64 validation and load plan)
user/           user.ld, elf.ld, elf_start.S, runtime.h, runtime.c and the
                ring 3 programs (PEXE and ELF64 builds), including the
                process demos CHILDSLEEP, CHILDFAIL, SPAWNTEST, WAITTEST,
                MULTICHILD, ORPHANTEST, REAPTEST and the heap demos
                MALLOCTEST, CALLOCTEST, REALLOCTEST, HEAPSTRESS, HEAPFRAG,
                HEAPFAIL and HEAPCHILD, and the blocking demos BLOCKREAD,
                WAITDEMO, MULTIWAIT, READTIMEOUT, KILLWAIT, INPUTSTRESS,
                SCHEDWAIT and ORPHANREAD
  include/      public library headers: usys.h, ustring.h, umemory.h,
                ustdio.h, ustdlib.h, uheap.h, ufile.h, uprocess.h,
                ustart.h, uapp.h
  lib/          string.c, memory.c, format.c, stdio.c, stdlib.c, heap.c
                (malloc API), uheap.c (boundary-tag allocator), file.c,
                process.c, start.c (shared startup and exit shim)
tests/host/     test_kb_translate, test_char_queue, test_shell_parse,
                test_path, test_memfs, test_block, test_pfs, test_storage,
                test_memmap,
                test_physmap, test_vrange, test_heap, test_proc, test_sched,
                test_pit, test_pci, test_acpi, test_driver, test_usb,
                test_usb_hid, test_uptr, test_user_image, test_elf,
                test_ustring, test_umemory, test_uformat, test_ustdlib,
                test_uheap, test_wait_queue
tests/data/     sample.txt (library demo input) and badpexe.pex
                (four-byte PEXE header used by the EXEC rejection test)
scripts/        qemu_harness.py, mkuser.py (PEXE and ELF tables, malformed
                fixtures), mkfs_pfs.py (formatted images with files),
                verify-boot.py, verify-keyboard.py, verify-shell.py,
                verify-disk.py, verify-storage.py, verify-memory.py,
                verify-sched.py,
                verify-usb.py, verify-user.py, verify-elf.py,
                verify-process.py, verify-libc.py, verify-heap.py,
                verify-blocking.py, verify-hw.py, verify-nvme.py,
                verify-power.py,
                verify-faults.py,
                verify-liveusb.py, make-release.py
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

## USB host controller and mass storage

Milestone 7 makes a physical pendrive usable: PavanOS finds the USB controller
on the PCI bus, enumerates the devices behind it, and mounts the PavanFS volume
on the stick as drive `C:` with the same block layer and file system as the IDE
disk.

```
PCI scan -> xHCI (MMIO, rings, ports) -> USB enumeration (descriptors)
        -> Bulk-Only Transport + SCSI (READ(10)/WRITE(10)) -> block.h -> PavanFS
```

### PCI enumeration (`kernel/include/pci.h`, `kernel/lib/pci.c`, `kernel/arch/x86_64/pci_io.c`)

`pci_enumerate()` walks bus 0 (every function of every slot, following the
multi-function bit) through a `struct pci_bus_ops` backend. The kernel backend
is the legacy CAM mechanism: write `0x80000000 | bus << 16 | slot << 11 |
function << 8 | (offset & 0xFC)` to port `0xCF8` and read port `0xCFC`. QEMU's
`pc` machine has no MMCONFIG window, and CAM works on every PC, so it is used
unconditionally; `PCI` prints which mechanism is in use.

BARs are decoded and sized the standard way: save the register, write all ones,
read back the mask, restore. A 64-bit memory BAR consumes the next register, an
I/O BAR keeps its upper 16 bits set to ones, and the size is `~mask + 1`. The
decoder lives in `kernel/lib/pci.c` with no port I/O, so the host test drives it
with a fake bus of five devices and checks the IDE BAR `0xC001` really decodes to
16 bytes.

`PCI` lists the tree; `PCI 4` or `PCI 00:04.0` prints one device with its
command register, interrupt line, every BAR and the xHCI interface name.

### xHCI driver (`kernel/include/xhci.h`, `kernel/drivers/xhci.c`)

The driver supports one controller, control and bulk endpoints, and no hubs. The
hardware interface is the standard one:

| Structure | Contents |
|---|---|
| Device Context Base Address Array | one 64-bit pointer per slot, slot 0 is the scratchpad array |
| Command ring | 256 TRBs plus a link TRB, producer cycle bit flipped on wrap |
| Event ring | 256 TRBs, `ERSTSZ`/`ERSTBA`/`ERDP` programmed, `EHB` set after every pop |
| Slot context | route 0, speed from `PORTSC`, root port number, context entries |
| Endpoint context | type, max packet, `CERR`, transfer ring dequeue pointer with `DCS` |

Register blocks are read from the capability space (`CAPLENGTH`, `HCSPARAMS1`,
`HCCPARAMS1`, `DBOFF`, `RTSOFF`), the controller is reset through `USBCMD.HCRST`
and polled until `USBSTS.CNR` clears, then `CONFIG`, `DCBAAP`, `CRCR` and the
interrupter are programmed and `USBCMD.RS` starts it. The MMIO window comes from
`vmm_map_mmio()`, so every register access is uncached; every ring, context and
buffer comes from `dma_alloc()`, so the controller gets a physical address below
4 GiB that the CPU also sees.

Two details that cost real debugging time and are worth writing down:

* the interrupter register set starts at `RTSOFF + 0x20` (the runtime space
  begins with `MFINDEX` and reserved space), not at `RTSOFF`;
* a Setup Stage TRB must carry a transfer length of 8 in its status dword, or
  the controller drops the whole control transfer without an event.

Transfers are polled: `USBCMD.INTE` stays clear, so the controller never raises
an interrupt, and `wait_event()` drains the event ring, skipping port status
change events, until the matching completion arrives or a tick-based deadline
passes. The event-ring code is exactly what an interrupt handler would run
(consume, advance `ERDP`, clear `EHB`), so enabling MSI later is a small change
once the kernel has an APIC. Every wait is bounded: a wedged device produces a
timeout and an error, never a hang.

### USB enumeration (`kernel/include/usb_core.h`, `kernel/drivers/usb_core.c`)

For each connected root port: reset the port (`PORTSC.PR`, wait for `PRC` and
`PED`), enable a slot, address the device (slot context with the port speed and
`EP0` max packet), read the device descriptor, the configuration descriptor
header and then the whole configuration blob, `SET_CONFIGURATION`, and finally
`Configure Endpoint` for the bulk pair. The endpoint id (`DCI`) is
`2 * number + 1` for IN and `2 * number` for OUT, which is how the doorbell
targets an endpoint. String descriptors are read as UTF-16LE and reduced to
ASCII for `USBINFO`.

Full-speed devices that report a `bMaxPacketSize0` other than 8 are re-addressed
through `Evaluate Context` before the descriptor read continues.

### Mass storage (`kernel/include/usb_msc.h`, `kernel/drivers/usb_storage.c`)

Bulk-Only Transport with the SCSI transparent command set: `TEST UNIT READY`,
`INQUIRY`, `READ CAPACITY(10)`, `READ(10)`, `WRITE(10)`, `SYNCHRONIZE CACHE(10)`
and `REQUEST SENSE`. Every command is a 31-byte CBW on the bulk OUT endpoint, an
optional data stage, and a 13-byte CSW on the bulk IN endpoint; the tag must
match, and a residue larger than the transfer is a phase error.

Error handling: a stalled endpoint is reset (`Reset Endpoint`, then `Set TR
Dequeue`, then `Clear Feature(ENDPOINT_HALT)`), the sense data is read, and the
command is retried once when the sense key says the failure was transient
(unit attention, aborted command, no sense). Counters for reads, writes, errors
and retries are visible in `USBINFO`.

The volume registers as a `struct block_device` named `usb0`, so PavanFS mounts
it without a single file-system change. Without an ATA disk, the first USB
volume becomes `C:` at boot; with both, `MOUNT` switches.

### Shell commands

```
C:\> usb
xHCI 1.0 at 00:04.0, 32 ports, 8 slots, polled

Port  Speed   Slot  Class          Vendor / Product
1     super   1     mass storage   QEMU / QEMU USB HARDDRIVE

Volumes:
  #  Device    Sectors   Size        Filesystem
  *0  usb0      32768    16 MiB      PavanFS
```

`USBINFO 0` adds the descriptors, the bulk endpoints, the transfer counters and
a controller register dump; `USB RESCAN` re-probes the ports after a device was
plugged or removed; `MOUNT` lists every block device with its file system and
`MOUNT n` switches drive `C:`.

## User mode and process isolation

Milestone 9 puts ring 3 to work. A user program is a flat image that the kernel
embeds at build time, it runs with its own page table, it talks to the kernel
only through `int 0x80`, and it can touch nothing outside its own pages. A
fault in ring 3 kills that one process: the kernel prints a report, switches to
the next task and keeps the shell alive.

### Programs and images

```
user/
  user.ld     text at 0x0000008000000000, data and bss above it, entry _start
  runtime.h   system call numbers and wrappers
  runtime.c   _start, uputs/uputn/uputhex, sys_write, sys_read, sys_exit, ...
  hello.c getpid.c yield.c sleeper.c exiter.c faulter.c privtest.c kwrite.c
  isolate.c spin.c echo.c
```

`scripts/mkuser.py` turns each ELF into a `PEXE` image: `nm` finds `_start`,
`objcopy` extracts `.text` and `.data`, and the result is a 56 byte header
followed by the page aligned text, padded to a page boundary. `mkuser.py table`
then writes `build/user_images.c`, the array of `struct user_image` that the
kernel links in, so a program is available to `RUN` without a file system.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `PEXE` (`0x45584550`) |
| 4 | 2 | version, 1 |
| 6 | 2 | header size, 56 |
| 8 | 8 | entry, absolute virtual address |
| 16 | 8 | load address, must be `0x0000008000000000` |
| 24 | 8 | text size, page aligned, mapped RX |
| 32 | 8 | file size, bytes after the header |
| 40 | 8 | memory size, data region including `.bss` |
| 48 | 4 | flags, must be 0 |
| 52 | 4 | reserved, must be 0 |

`kernel/lib/user_image.c` validates that header against the bytes actually
available (`user_image_validate()` is pure and unit tested on the host), so a
truncated or malformed image is rejected with `USER_EBADIMAGE` instead of being
mapped.

### Address space layout

Every process owns one PML4. The kernel half is copied from the kernel PML4 at
creation time; the sub-tables are shared by pointer, so a mapping the kernel
makes later inside its four windows is visible everywhere. PML4[1] belongs to
the process and holds these regions:

| Range | Contents | Flags |
|---|---|---|
| `0x0000008000000000` | program text | present, user, NX off |
| `0x0000008000100000` | one private data page, zeroed | present, write, user, NX |
| `0x0000008000200000` | top of the stack, four pages below it | present, write, user, NX |
| `0x00000080001FB000` | stack guard, never mapped | - |
| `0x0000008000400000` | user heap, grows upward | present, write, user, NX |
| `0x0000008010000000` | anonymous `mmap` window | user; RW/NX or RX |

Everything below `0x0000008000000000` stays supervisor: the identity map, the
direct map and the kernel windows. `uspace_user_range()` walks the process's
own tables before the kernel touches a user pointer, so a call such as
`SYS_WRITE` can never be tricked into reading kernel memory or into walking off
the end of a mapping.

### Entering ring 3

`thread_spawn_user()` creates a normal PCB with `PROC_FLAG_USER`, and
`user_setup()` builds the address space, maps the image, allocates the private
data page and the four stack pages, writes a zero return address below the
stack top, and lays out an `iretq` frame at the top of the 16 KiB kernel stack:

```
rip = entry      cs = 0x23 (user code, RPL 3)
rsp = stack top  ss = 0x1b (user data, RPL 3)
rflags = 0x202   (IF set, IOPL 0)
```

The first switch to that task therefore returns to ring 3 through `iretq`, and
from then on the process is scheduled exactly like a kernel thread. The TSS
`rsp0` points at the kernel stack, so every interrupt from ring 3 lands on a
fresh kernel stack instead of the user one.

### The system call ABI

`int 0x80` uses an IDT gate with `DPL 3` (`IDT_FLAG_DPL3`). Arguments are in
`rdi`, `rsi`, `rdx`; the result comes back in `rax`; the dispatch is in
`kernel/arch/x86_64/syscall.c` and rejects any caller that is not a user
process.

| Number | Call | Arguments | Returns |
|---|---|---|---|
| 1 | `SYS_WRITE` | buffer, length | bytes written, or `-EFAULT` |
| 2 | `SYS_READ` | buffer, length | bytes read; blocks until input |
| 3 | `SYS_EXIT` | status | does not return |
| 4 | `SYS_YIELD` | - | `0`, after the scheduler ran |
| 5 | `SYS_SLEEP` | milliseconds | `0` after the delay |
| 6 | `SYS_GETPID` | - | the caller's pid |
| 7 | `SYS_OPEN` | path, flags | descriptor, or `-ENOENT` |
| 8 | `SYS_READ_FILE` | - | `-ENOSYS` (reserved) |
| 9 | `SYS_CLOSE` | descriptor | `0`, or `-EBADF` |
| 10 | `SYS_FREAD` | fd, buffer, length | bytes read |
| 11 | `SYS_FWRITE` | fd, buffer, length | bytes written |
| 12 | `SYS_CREATE` | path | descriptor |
| 13 | `SYS_DELETE` | path | `0` |
| 14 | `SYS_STAT` | path, `user_stat *` | `0` |
| 15 | `SYS_MKDIR` | path | `0` |
| 16 | `SYS_OPENDIR` | path | directory descriptor |
| 17 | `SYS_READDIR` | dirfd, `user_dirent *` | `1` entry, `0` end |
| 18 | `SYS_CLOSEDIR` | dirfd | `0` |
| 19 | `SYS_RMDIR` | path | `0` |
| 20 | `SYS_SPAWN` | name/path, argv, argc | child pid |
| 21 | `SYS_WAIT` | pid, status, flags | child pid, `0` (WNOHANG) |
| 22 | `SYS_GETPPID` | - | parent pid, `0` if orphaned |
| 23 | `SYS_HEAP_GROW` | pages | new heap size in pages |
| 24 | `SYS_READ_TIMEOUT` | buffer, length, ms | bytes, `-EAGAIN` on timeout |
| 25 | `SYS_PIPE` | `int[2]` | `0`, read fd then write fd |
| 26 | `SYS_PIPE_READ` | fd, buffer, length | bytes, `0` at EOF |
| 27 | `SYS_PIPE_WRITE` | fd, buffer, length | bytes, `-EPIPE` without readers |
| 28 | `SYS_DUP` | fd | lowest free descriptor |
| 29 | `SYS_DUP2` | fd, newfd | `newfd` |
| 30 | `SYS_MQ_CREATE` | - | queue descriptor |
| 31 | `SYS_MQ_SEND` | fd, message, length | `0`, blocks while full |
| 32 | `SYS_MQ_RECV` | fd, buffer, capacity | message length, blocks while empty |
| 33 | `SYS_SPAWN_FDS` | name/path, argv, argc, `r10` seed table | child pid |

`SYS_EXIT`, `SYS_YIELD`, `SYS_SLEEP` and the fault path return the scheduler's
decision instead of a value: the saved interrupt frame *is* the process state,
and the return value is already stored in `frame->rax`.

`SYS_READ` hands the console to the calling process until it exits
(`keyboard_read_for()`), so keystrokes are not split between the shell's line
editor and a running program. If no byte is pending, the process blocks on the
keyboard wait queue instead of polling; the IRQ wakes exactly one waiter and
the console owner is the only process allowed to consume keys. `SYS_READ_TIMEOUT`
takes the same path with an absolute PIT deadline and returns `-EAGAIN` when
the deadline expires. When the process is reaped the console returns to the
shell.

### Wait queues

`kernel/lib/wait_queue.c` is an intrusive FIFO: `struct process` owns one
`wait_queue` link, so a process can be in at most one queue and no allocation
is needed on the wake path. `wait_queue_add()` refuses a second membership,
`wait_queue_remove()` unlinks from the middle, and `wait_queue_destroy()`
detaches every member when a queue disappears.

A blocked process is `PROC_BLOCKED`, not in the ready queue, with a
`wake_tick` deadline (0 means no timeout) and a `wait_deadline` that survives a
spurious wake for a retry. `sched_wake()` removes the process from its queue,
clears `wake_tick`, keeps `wait_deadline`, and enqueues it as `PROC_READY`.
`sched_wake_one()` skips stale entries that are no longer blocked, so a
duplicate wake cannot enqueue a process twice. `sched_wake_sleepers()` marks a
timed-out queue member with `wait_timed_out` and counts it in
`sched.stats.timeouts`; the caller turns that into `-EAGAIN`.

The keyboard driver owns `keyboard_waiters` and a single console owner
(`console_reader`, -1 for the shell). `keyboard_read_for()` makes the caller
the owner, copies any queued bytes, and otherwise blocks on the queue until
the IRQ, a timeout or a kill removes it. Ctrl+C kills the owner through
`thread_kill_from_irq()` (or just wakes the shell when the shell owns the
console), and every exit path detaches the process from its queue before the
PCB is released. `SCHED` reports `blocks`, `wakes` and `timeouts`, so a script
can tell a blocked process from a busy loop.

### Fault isolation

An exception taken in ring 3 is not a kernel bug, so `user_fault()` treats it
as a process death:

```
C:\>run faulter
FAULT: writing to unmapped address 0x1000

[7] USER FAULT: vector 14 (page fault), RIP=0x8000000047, error=0x7
[7] faulting address 0x1000
[7] FAULTER terminated (exit code -14), kernel continues
```

The report names the vector, the faulting `RIP`, the error code and, for a page
fault, `CR2`. The exit code is the negated vector, so a script can tell a page
fault (`-14`) from a general protection fault (`-13`). The process is queued as
a zombie like any other exit, and the reaper frees its page tables, its private
pages and its kernel stack. Faults taken in ring 0 still halt the kernel with
the usual dump.

The three demonstration programs cover the interesting cases: `faulter` writes
to `0x1000`, `kwrite` writes to the kernel image at `0x100000`, and `privtest`
executes `cli` at CPL 3, which raises `#GP` because `IOPL` is 0.

### Shell commands

| Command | Behaviour |
|---|---|
| `RUN [program] [args...]` | Lists the embedded PEXE and ELF64 programs with their sizes, or starts one in ring 3 |
| `EXEC <path> [args...]` | Loads a PEXE or ELF64 file from `C:` and starts it in ring 3 |
| `USERINFO` | Selectors, user layout, TSS, the calling task and every user process with its state, CR3 and page counts |

```
C:\> run
  ECHO      4152 bytes
  EXITER    4152 bytes
  FAPPEND   8248 bytes
  FAULTER   4152 bytes
  FCREATE   8248 bytes
  FDIR      8248 bytes
  FERRORS   8248 bytes
  FHOLD     8248 bytes
  FMULTI    8248 bytes
  FREAD     8248 bytes
  FREMOVE   8248 bytes
  FSTAT     4152 bytes
  GETPID    4152 bytes
  HELLO     4152 bytes
  ISOLATE   4152 bytes
  KWRITE    4152 bytes
  PRIVTEST  4152 bytes
  SLEEPER   4152 bytes
  SPIN      4152 bytes
  YIELD     4152 bytes

C:\> userinfo
Privilege: ring 0 kernel, ring 3 user via int 0x80
Selectors: kernel CS 0x8 DS 0x10, user CS 0x23 DS 0x1b
TSS selector 0x28, RSP0 0x000000000018d000 (0 while the CPU runs in ring 0)
Current task: PID 1 KERNEL (ring 0)
User layout: code 0x0000008000000000, data 0x0000008000100000, stack 0x0000008000200000
PID  Name      State      CR3               Entry              Pages FDs
  2  SPIN      READY      0x000000000018d000 0x0000008000000000      6   0
```

`TASKLIST` marks these tasks with a `user` type, `KILL` terminates them from
the shell, and the same reaper that handles a normal exit frees their memory.

## ELF64 executables

Milestone 11 loads static `ET_EXEC` ELF64 images. `kernel/lib/elf.c` is pure
logic, so the host tests exercise every rejection path without booting. The
parser accepts only x86-64, little-endian, version 1 executables and rejects
`PT_INTERP`, `PT_DYNAMIC` and `PT_TLS`; there is no dynamic linker yet.

Each `PT_LOAD` segment must be readable, must not be both writable and
executable, must stay between `0x0000008000000000` and
`0x0000008000100000`, must be page-congruent with its file offset and must not
overlap another segment. The entry point must lie inside the file-backed part
of an executable segment. Empty `PT_LOAD` records emitted by some linkers are
ignored.

`user_setup_elf()` maps each segment with `uspace_alloc_pages()` (RX, RW/NX or
R/NX), copies `p_filesz` bytes and zeroes the rest of `p_memsz`, then builds a
System V initial stack: `argc`, `argv[]`, a NULL terminator, an empty `envp`,
`AT_NULL`, and the argument strings. `RSP` is 16-byte aligned at `_start`.
`user/elf_start.S` loads `argc`/`argv` and calls `elf_main()`, and the existing
`SYS_EXIT` path returns the status to the scheduler.

`RUN` can start either an embedded PEXE or an embedded ELF image. `EXEC` reads
a file from `C:` (up to 64 KiB), checks the magic, copies it into kernel memory
and spawns it before freeing the buffer. The image is therefore independent of
later file writes, and the PavanFS file path works with the same 13-block
limit as every other file.

## Process trees

Milestone 12 gives a ring 3 process a parent and an exit status. The PCB keeps
`parent_pid`, the saved `user_entry`/`user_stack_top`, the user page list and
the wait state (`wait_pid`, `wait_status_ptr`, `wait_flags`). A process is
freed by the reaper only after its resources have been released exactly once
(`resources_freed`), so `SYS_EXIT`, a ring 3 fault and `KILL` share one
teardown path.

| Number | Name | Arguments | Result |
|---|---|---|---|
| 20 | `SYS_SPAWN` | `rdi` name/path, `rsi` argv, `rdx` argc | child pid |
| 21 | `SYS_WAIT` | `rdi` pid (`-1` = any child), `rsi` status pointer, `rdx` flags | reaped pid, `0` for `WNOHANG`, `-ECHILD` |
| 22 | `SYS_GETPPID` | - | parent pid, `0` for an orphan |

`SPAWN` copies the name out of user memory and starts the embedded PEXE/ELF
image with the caller as parent. The child starts blocked on a fresh 16 KiB
kernel stack and enters ring 3 with the same alignment rule as `RUN`.

`WAIT` looks for a terminated child of the caller; with `WNOHANG` it returns
`0` when there is none, otherwise the caller blocks with `wait_pid` set and
`sched_waiter_for()` wakes it when its child terminates (the pid or
`PROC_WAIT_ANY` matches). The status word is written to the caller's pointer
only after `uspace_user_range()` validation. `ECHILD` covers a pid that is not
a child and a child that was already collected; `EINVAL` covers a pid that can
never exist.

A child that exits first stays `TERMINATED` in the table: the reaper releases
its address space, kernel stack and file descriptors but keeps the PCB until
`WAIT` collects the status. When a parent exits or is killed,
`proc_orphan_children()` sets every child's `parent_pid` to 0, so the child
keeps running and the reaper releases it when it finishes; a kernel thread
never waits, so it can never hold a zombie.

`TASKLIST` shows the parent PID next to the task type, `KILL` terminates a
blocked parent without touching its children, and `SPAWN` maps the kernel
status codes back to `ENOENT`, `ENOEXEC`, `ENOMEM` and `ENOSPC` for the shell.

| Program | What it checks |
|---|---|
| `CHILDSLEEP` | prints its pid and parent pid, sleeps and exits 0 |
| `CHILDFAIL` | exits with status 3 |
| `SPAWNTEST` | spawn, `WNOHANG`, blocking `WAIT`, the child's parent |
| `WAITTEST` | wait-any, ELF child argv, `ECHILD`, double wait, bad pid |
| `MULTICHILD` | three concurrent children reaped exactly once |
| `ORPHANTEST` | exits before its child, which keeps running |
| `REAPTEST` | eight spawn/wait cycles, then table exhaustion and zombie reaping |

`make verify-process` boots with a PavanFS image holding `CHILDSLEEP.PEX`,
`ELFARGS.ELF` and a non-executable file, runs every demo, checks the page
count after each phase and kills a parent blocked in `WAIT`.

## User-space standard library

Milestone 13 turns `user/` into a small application environment. The library is
freestanding C11 (no hosted libc), compiled into every PEXE and ELF64 image,
and uses only the `int 0x80` ABI from milestones 9-12.

### Building an application

```c
#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    printf("%d argument(s)\n", argc - 1);
    return 0;
}
```

Add the source to `USER_PROGS` (PEXE) or `ELF_PROGS` (ELF64) in the Makefile.
`make` links `runtime.o`, the library objects and the startup shim; the image
lands in `build/user/<name>.pex` or `build/elf/<name>.elf`. ELF64 is the
recommended format because only it receives `argc`/`argv`.

The startup shim (`user/lib/start.c`) accepts `uapp_main(argc, argv)`, legacy
`main(void)` (PEXE) and legacy `elf_main(argc, argv)` (ELF64). Weak references
mean an image that defines none of them exits 127 instead of falling into the
data segment. `uatexit()` handlers run in reverse order from `uexit()`, which
then calls `SYS_EXIT`; `abort()` skips them and exits 134.

### Modules

| Header | Contents |
|---|---|
| `<usys.h>` | raw `sys_*` wrappers (numbers and return values unchanged) |
| `<ustring.h>` | `strlen`, `strnlen`, `strcmp`, `strncmp`, `strcasecmp`, `strncasecmp`, `strcpy`, `strncpy`, `strcat`, `strncat`, `strchr`, `strrchr`, `strstr`, `strtok_r` |
| `<umemory.h>` | `memcpy`, `memmove`, `memset`, `memcmp`, `memchr` |
| `<ustdio.h>` | `putchar`, `puts`, `printf`, `snprintf`, `vsnprintf`, `uvformat`, `getchar`, `getchar_timeout`, `uread_timeout`, `ugets` |
| `<ustdlib.h>` | `atoi`, `strtol`, `strtoul`, `itoa`, `utoa`, `abs`, `uerrstr`, `abort`, `malloc`, `free`, `calloc`, `realloc`, `aligned_alloc` |
| `<uheap.h>` | `struct uheap`, `uheap_init`, `uheap_alloc`, `uheap_calloc`, `uheap_realloc`, `uheap_aligned_alloc`, `uheap_free`, `uheap_check` and the raw grow callback |
| `<ufile.h>` | `FILE`, `fopen`, `fclose`, `fread`, `fwrite`, `fgetc`, `fputc`, `fgets`, `fputs`, `feof`, `ferror`, `clearerr`, `ftell`, `fflush`, `remove`, `mkdir`, `ustat`, `ufile_errno`, `opendir`, `readdir`, `closedir` |
| `<uprocess.h>` | `ugetpid`, `ugetppid`, `uspawn`, `uwaitpid`, `uwait`, `usleep_ms`, `uyield`, `UWAIT_NOHANG` |
| `<uvm.h>` | `umap`, `umunmap`, `uprotect`, `uvm_info`, `UPROT_*`, `struct user_vm_info` |
| `<ustart.h>` | `uapp_main`, `uatexit`, `uexit` |
| `<uapp.h>` | umbrella header for applications |

Contract notes:

- every string and memory function treats `NULL` as the empty string and
  never writes through a `NULL` destination; a zero length never touches a
  pointer;
- `snprintf` follows C99: it NUL-terminates when `size > 0`, never writes more
  than `size - 1` bytes, and returns the length the full output would have had;
- the formatter supports `%s %c %d %i %u %x %X %p %%`, the `-` and `0` flags,
  width (including `*`), precision for strings and integers and the
  `h`/`hh`/`l`/`ll`/`z`/`t`/`j` length modifiers. An unknown conversion is
  printed literally, so a bad format string cannot walk off the argument list;
- console output is unbuffered: a process that faults does not lose text it
  already printed, and `printf`/`puts`/`uputs` cannot reorder each other;
- `fopen` modes are `r`, `w`, `a`, `r+`, `w+`, `a+` (a trailing `b` is
  ignored). `w` is delete-then-create because the ABI has no truncate call.
  `ftell` reports the sequential offset; there is no `fseek` (see
  Limitations);
- streams and directory handles come from fixed pools (8 `FILE`, 4 `UDIR` per
  process) so a program cannot exhaust its heap by opening files;
- `ufile_errno()` returns the negated `SYS_*` code of the last failed file
  operation.

### Demonstration programs

| Program | What it shows |
|---|---|
| `ECHO` | prints argv, or echoes one console line (the milestone 9 behaviour) |
| `CAT` | `fopen`/`fread`/`fwrite` streaming and error text |
| `COPY` | source and destination streams, truncation, byte count |
| `COUNT` | `fgetc` loop: lines, words, bytes |
| `DIRLIST` | `opendir`/`readdir`/`closedir` |
| `SPAWNDEMO` | `uspawn`/`uwaitpid`/`UWAIT_NOHANG` for a PEXE and an ELF64 child |
| `MEMTEST` | memory library, including overlapping `memmove` |
| `STRINGTEST` | string library, `strtok_r` reentrancy, `itoa`/`atoi` |
| `FORMATTEST` | width, zero padding, precision, truncation, `%p`, `%%` |
| `FILETEST` | create/write/read/append/truncate/stat/remove and error paths |

`make verify-libc` boots with a PavanFS image holding `SAMPLE.TXT`, runs every
demo, checks the page count stays flat across three runs and reboots to prove
the copied file survived.

### Limitations

The library does not pretend the kernel has features it lacks:

- no `fseek`/`rewind` and no sparse files: the ABI has no seek call. A future
  `SYS_LSEEK` (descriptor, offset, whence) would remove the limitation without
  changing the descriptor layout;
- no truncate: `fopen("w")` deletes the file first, which also invalidates
  other processes' handles to it (documented VFS behaviour). A future
  `SYS_TRUNCATE` would make the overwrite atomic;
- streams and directory handles still come from fixed pools (8 `FILE`, 4
  `UDIR` per process) even though milestone 14 adds a heap; making them
  heap-backed is possible but not required by the ABI;
- no stdio buffering and no `FILE` locking: a process owns its streams, and
  the console is shared through the kernel's single-reader rule;
- PEXE images receive `argc = 0, argv = NULL` because the flat format has no
  initial stack; build ELF64 when arguments matter.

## User heap and dynamic memory

Milestone 14 gives every ring 3 process a private heap. The kernel exposes one
narrow call, `SYS_HEAP_GROW`, and the user library implements the C allocation
API on top of it.

### Address layout

The heap lives in `PML4[1]`, above the image and stack, in a window that no
segment may claim:

| Region | Base | Size |
|---|---|---|
| text (RX) | `0x0000008000000000` | up to 1 MiB |
| data (RW/NX) | `0x0000008000100000` | one page |
| stack (RW/NX) | `0x0000008000200000` | 4 pages, guard page below |
| **user heap** | **`0x0000008000400000`** | up to `USER_HEAP_MAX_SIZE` (16 MiB) |

`USER_HEAP_BASE` and `USER_HEAP_MAX_SIZE` live in
`kernel/include/user_abi.h` and are visible to both sides. The heap starts
empty: the first `malloc` asks the kernel for pages. Pages are always mapped
RW, NX and user-accessible, and only into the caller's page tables. There is no
way to ask for a fixed virtual or physical address, so a process cannot map
over its own text, the kernel or another process's memory.

### Kernel interface

`SYS_HEAP_GROW` (`rax = 23`, `rdi = pages`) appends `pages` 4 KiB pages to the
calling process's heap and returns the new total page count. The kernel:

- rejects `pages == 0`, `pages > USER_HEAP_MAX_PAGES` and any request that
  would pass `USER_HEAP_MAX_SIZE`;
- allocates zeroed pages with `pmm_alloc_pages()`;
- maps them with `uspace_map_page()` at `USER_HEAP_BASE + heap_pages * 4096`;
- rolls the whole call back on a mapping failure and returns `-ENOMEM`;
- updates `proc->heap_pages` only after every page is mapped.

`USERINFO` prints the live heap page count, and `uspace_destroy()` frees the
pages together with the rest of the address space, so an exit, a fault, `KILL`
or a reaped zombie returns them to the PMM.

### Allocator

`user/lib/uheap.c` is a first-fit boundary-tag allocator; `user/lib/heap.c`
wraps one static instance in `malloc`/`free`/`calloc`/`realloc`/
`aligned_alloc`. Each block starts with a 64-byte header holding its total
size, the previous block's size, the requested size, a magic value, the state
and free-list links.

- alignment is 16 bytes, the maximum fundamental alignment on x86-64;
- `free()` merges with the previous and next block, so a fully released heap
  collapses back to one block;
- `calloc()` checks `count * size` for overflow and zeroes the result;
- `realloc()` grows in place into the next free block when possible, shrinks
  in place, and otherwise allocates a new block and copies `min(old, new)`
  bytes. A failed `realloc` leaves the original block untouched;
- `aligned_alloc()` accepts a power-of-two alignment no larger than the heap
  window and stores a small prefix before the returned pointer so `free()` can
  find the real block; `realloc()` on such a pointer moves the payload through
  a fresh allocation instead of splitting through the prefix;
- `malloc(0)` returns `NULL`; `realloc(ptr, 0)` frees and returns `NULL`;
  `free(NULL)` is a no-op;
- a pointer that is not a live allocation (outside the heap, inside a block or
  already free) is counted in `invalid_frees`/`double_frees` and ignored
  instead of corrupting the free list;
- when no free block fits, the allocator asks for at least
  `UHEAP_MIN_GROW_PAGES` (8) pages, rounded up to the request, and grows in
  32 KiB steps up to 16 MiB.

`uheap_check()` walks the whole arena and the free list; the host test uses it
after every phase.

Console input from the library is blocking: `getchar()` and `ugets()` sleep in
`SYS_READ` until a byte or line arrives, so they no longer spin with
`SYS_YIELD`. `getchar_timeout(ms)` and `uread_timeout(buffer, length, ms)` use
`SYS_READ_TIMEOUT` and return `-SYS_EAGAIN` when the PIT deadline expires; a
zero timeout probes without blocking. All four functions go through the same
per-process console ownership and wait queue, so a second reader stays blocked
until the owner exits.

### API

```c
#include <ustdlib.h>

void *malloc(size_t size);
void free(void *ptr);
void *calloc(size_t count, size_t size);
void *realloc(void *ptr, size_t size);
void *aligned_alloc(size_t alignment, size_t size);
```

`<uheap.h>` exposes the same operations on an explicit `struct uheap`, plus
`uheap_check()`, `uheap_used()`, `uheap_committed()`, `uheap_peak()` and
`uheap_contains()`. Applications normally use the standard names.

### Demonstration programs

| Program | What it shows |
|---|---|
| `MALLOCTEST` | zero-size refusal, alignment, non-overlap, out-of-order free, 100-block batch, `aligned_alloc` |
| `CALLOCTEST` | zeroing, recycled-block zeroing, overflow refusal |
| `REALLOCTEST` | grow, shrink, prefix preservation, `realloc(NULL, n)`, `realloc(ptr, 0)`, failed realloc |
| `HEAPSTRESS` | six rounds of 128 allocations, pattern checks, reallocation and release |
| `HEAPFRAG` | hole reuse, survivor integrity, coalescing into one large block, split |
| `HEAPFAIL` | overflow sizes, heap exhaustion, recovery, failed realloc |
| `HEAPCHILD` | parent heap across four children, plus one orphan left running |

`HEAPCHURN` is a test fixture: it allocates and releases forever so
`verify-heap.py` can `KILL` it and check that every page came back.

`make verify-heap` boots the ISO, runs every demo, checks the free page count
after each one, runs two `HEAPSTRESS` instances concurrently, inspects the live
heap count in `USERINFO`, kills `HEAPCHURN`, repeats runs and re-runs an
existing PEXE and ELF64 program.

### Blocking demos

| Program | What it shows |
|---|---|
| `BLOCKREAD` | one `ugets()` that sleeps until a line arrives, then prints it |
| `WAITDEMO` | zero-length and invalid-buffer probes, then two blocking reads |
| `MULTIWAIT` | two `BLOCKREAD` children; only the console owner consumes a line |
| `READTIMEOUT` | two 300 ms timeouts, a key wake, then a normal line |
| `KILLWAIT` | holds 64 KiB of heap while blocked, killed by Ctrl+C |
| `INPUTSTRESS` | eight one-byte blocking reads and wake-ups |
| `SCHEDWAIT` | a child runs while the parent is blocked on input |
| `ORPHANREAD` | the parent exits while its blocked child keeps reading |

`make verify-blocking` drives all eight plus `SPAWN`/`WAIT`/`KILL` paths and
checks that the free page count is unchanged after every scenario.

### Limitations

- the heap only grows: `free()` coalesces but does not return pages, so a
  process keeps its peak mapping until it exits. `SYS_HEAP_SHRINK` is the
  obvious next call;
- the maximum is 16 MiB per process; anonymous mappings use the separate
  64 MiB `mmap` window described below, but there is no `sbrk`, no heap
  shrink and no per-allocation `mprotect` (only mapping-level protection);
- the allocator is not thread safe because a PavanOS process has one thread;
- fragmentation is not compacted, only coalesced;
- `aligned_alloc` accepts power-of-two alignments only, up to the 16 MiB heap
  size; a larger alignment returns `NULL`.  It does not implement
  `posix_memalign` or `memalign`.

## Inter-process communication

Milestone 16 adds two anonymous IPC objects and the descriptor plumbing that
lets a parent hand them to a child.

### Kernel objects

`kernel/lib/ipc.c` owns fixed tables, so no IPC operation allocates:

| Object | Limit | Storage | Semantics |
|---|---|---|---|
| Pipe | 16 live pipes | 4096-byte ring | Byte stream, separate read/write reference counts |
| Message queue | 8 live queues | 8 messages x 256 bytes | Datagrams, one descriptor can send and receive |

A pipe descriptor carries one reference for one endpoint. `SYS_PIPE` creates
the object with zero references, allocates a read descriptor and a write
descriptor, and retains each side once. `SYS_DUP`/`SYS_DUP2` copy the
descriptor and take another reference. Closing the last writer wakes every
reader, which then sees EOF; closing the last reader wakes every writer, which
then gets `-EPIPE` (or the bytes it already wrote). The object returns to the
table when both reference counts reach zero. A queue has one reference count
and is freed when the last descriptor closes.

The kernel never maps an IPC buffer into a user address space. Data crosses
the boundary through `uspace_user_range()`-validated copies in
`kernel/arch/x86_64/syscall.c`; the ring and message arrays live in kernel
memory. There is no arbitrary physical-memory mapping and no way for a process
to name another process's object.

### Descriptor inheritance

`SYS_SPAWN_FDS` takes an extra `r10` pointer to:

```c
struct user_spawn_fds {
    uint32_t count;
    int32_t fds[USER_SPAWN_FD_MAX];
    int32_t stdin_fd;
    int32_t stdout_fd;
};
```

`user_exec_dispatch_fds()` validates the whole structure, every descriptor and
the two redirections before it copies anything into the child. The child gets
the same descriptor numbers, with its own reference to each object; the parent
may close its copies immediately. `stdin_fd` must name an inherited readable
pipe and `stdout_fd` an inherited writable pipe, or the spawn fails with
`-EINVAL`. The child's `SYS_READ` and `SYS_WRITE` consult `stdin_fd` and
`stdout_fd`; `-1` keeps the console.

### Blocking and cleanup

A reader blocks on the pipe's reader wait queue while the pipe is empty and a
writer exists. A writer blocks on the writer queue while the ring is full. A
syscall runs through an interrupt gate, so a ring update cannot be preempted;
the shell-side pipeline helpers take the preemption lock for the same reason.
`wait_progress` records how many bytes a restarted write already copied, so a
large write is never duplicated. Queue sends block while the queue is full and
receives block while it is empty. A zero-length pipe read returns `0`; a
zero-length pipe write returns `0`; a zero-length queue send or receive is
`-EMSGSIZE`.

Every process exit path releases the descriptor table through
`user_fs_release()`. That drops IPC references, wakes the opposite endpoint and
frees the object when the last reference goes away. A process killed while
blocked on a pipe is detached from the wait queue by the normal kill path, so
`KILL` returns the pipe and its pages instead of leaking them.

### Shell pipelines

`kernel/lib/shell_parse.c` turns `|` into its own argument token. The shell
runs exactly two commands:

- program | program: a real kernel pipe, both children spawned with inherited
  descriptors;
- builtin | builtin: the first builtin's console output is captured into an
  8 KiB buffer and passed to `FIND`;
- builtin | program: the captured buffer is written through a real pipe to the
  child's standard input;
- program | builtin: the shell drains the pipe into the capture buffer and
  `FIND` filters it.

`FIND "text"` prints matching lines. `RUN` and `SPAWN` are asynchronous and are
not pipeline stages; use the embedded program name directly, for example
`pipeproducer | pipecat`.

### User API

`<uipc.h>` is the public layer:

```c
int upipe(int fds[2]);
long pipe_read(int fd, void *buffer, size_t length);
long pipe_write_some(int fd, const void *buffer, size_t length);
long pipe_write(int fd, const void *buffer, size_t length);
int pipe_close(int fd);
int pipe_dup(int fd);
int pipe_dup2(int fd, int newfd);

int mq_create(void);
int mq_send(int fd, const void *message, size_t length);
long mq_receive(int fd, void *message, size_t capacity);
int mq_close(int fd);

long uspawn_fds(const char *program, const char *const *argv,
                const int *fds, int fd_count, int stdin_fd, int stdout_fd);
```

`pipe_write()` loops over `SYS_PIPE_WRITE` until the whole buffer is written;
`pipe_write_some()` exposes the first partial count. The raw wrappers
(`sys_pipe*`, `sys_dup*`, `sys_mq*`, `sys_spawn_fds`) live in `<usys.h>`.

## Advanced virtual memory and protection

Milestone 17 adds anonymous mappings, mapping-level protection and explicit
guard-page diagnostics without changing the M14 heap allocator. The heap still
serves `malloc`; `mmap` serves large or separately protected regions.

### Design

The kernel exposes a fixed per-process window, not an arbitrary virtual-address
mapper. A user request names a length and optional exact address inside
`USER_MMAP_BASE..USER_MMAP_BASE + USER_MMAP_MAX_SIZE`; the kernel chooses the
physical pages with `pmm_alloc_pages()`, zeroes them and maps them only into the
caller's PML4. A process can never supply a physical address, a kernel virtual
address or an address belonging to another process.

The window is disjoint from the image, private data page, stack and heap:

| Region | Base | Limit |
|---|---|---|
| program text | `0x0000008000000000` | below the data page |
| private data | `0x0000008000100000` | one page |
| stack | `0x00000080001FC000` | four pages, top at `0x0000008000200000` |
| stack guard | `0x00000080001FB000` | one unmapped page |
| user heap | `0x0000008000400000` | `USER_HEAP_MAX_SIZE` (16 MiB) |
| anonymous mmap | `0x0000008010000000` | `USER_MMAP_MAX_SIZE` (64 MiB) |

`USER_MMAP_BASE`, `USER_MMAP_MAX_PAGES` and the `USER_PROT_*` bits live in
`kernel/include/user_abi.h`; `kernel/include/uspace.h` repeats them as
`USPACE_MMAP_*` and adds compile-time assertions that the regions cannot
overlap.

### Kernel interface

| Call | Arguments | Result |
|---|---|---|
| `SYS_MMAP` (34) | `rdi=addr`, `rsi=length`, `rdx=prot`, `r10=flags` | mapping address, or `-SYS_*` |
| `SYS_MUNMAP` (35) | `rdi=addr`, `rsi=length` | 0, or `-SYS_*` |
| `SYS_MPROTECT` (36) | `rdi=addr`, `rsi=length`, `rdx=prot` | 0, or `-SYS_*` |
| `SYS_VM_INFO` (37) | `rdi=struct user_vm_info *` | 0, or `-SYS_EFAULT` |

`SYS_MMAP` treats a non-zero address as an exact fixed request; zero lets the
kernel choose. `flags` is reserved and must be zero. `length` is rounded up to
4 KiB pages. `prot` must contain `USER_PROT_READ`; `USER_PROT_WRITE` and
`USER_PROT_EXEC` are mutually exclusive. The kernel rejects zero length,
overflow, a page count above `USER_MMAP_MAX_PAGES`, an unaligned fixed address,
a fixed range outside the window and a range overlapping an existing mapping.
`SYS_MUNMAP` and `SYS_MPROTECT` accept only a complete live mapping created by
`SYS_MMAP`; a hole, a stale range or a range that spans two mappings is
rejected.

`SYS_VM_INFO` returns the public `struct user_vm_info`: heap and mmap bases and
page counts, free and largest-free mmap bytes, live mapping count, stack and
guard addresses, total user and page-table pages, and cumulative map/unmap/
protect counters. The structure is copied with `copy_to_user()` after
`uspace_user_range()` validates the destination.

The old `SYS_HEAP_GROW` interface is unchanged. Heap pages are always RW/NX;
mmap pages are RW/NX or RX, never RWX. `uspace_map_page()` rejects a writable
page without `USPACE_NX`; the kernel `vmm_map()` path rejects `VMM_USER` so no
user page can be built through the kernel window API.

### User API

`<uvm.h>` is the public allocator-independent mapping API:

```c
#include <uvm.h>

void *umap(void *addr, size_t length, int prot); /* NULL on failure */
int   umunmap(void *addr, size_t length);        /* 0 or negative SYS_* */
int   uprotect(void *addr, size_t length, int prot);
int   uvm_info(struct user_vm_info *info);
```

`UPROT_READ`, `UPROT_WRITE` and `UPROT_EXEC` alias the ABI bits. A non-NULL
address is fixed; NULL asks the kernel to choose. The library does not add a
hosted libc dependency or a second heap: `malloc` remains the M14 allocator.
Use `malloc` for small objects and `umap` for a page-aligned region with its
own protection or lifetime.

### Page tables, protection and cleanup

The user half uses 4 KiB leaf PTEs. `uspace_map_page()` allocates intermediate
tables with the user bit set, rejects supervisor-only intermediate entries,
and refuses to map the stack guard. `uspace_protect_pages()` changes only the
leaf flags and invalidates the current TLB entries with `invlpg`. `munmap`
requires every page in the range to be mapped, frees the physical pages,
zeroes the PTEs and prunes empty PT/PD/PDPT pages. Pruning frees the *physical*
table address; passing the direct-map pointer would silently drop the page.

Every process's `struct uspace` owns its PML4, page tables and all mapped
pages. `uspace_destroy()` is the single release path used by normal exit,
`SYS_EXIT` with an error, a ring 3 fault, `KILL` and reaping a zombie. It frees
the user pages, every page-table page and the PML4, then `kfree()`s the
descriptor. Parent exit does not share the mapping with children: a child has
its own PML4, so orphan cleanup and `WAIT` cannot double-free a parent's heap.

### Fault diagnostics

`kernel/lib/pf.c` decodes the page-fault error code into present/write/user,
reserved, instruction-fetch, protection-key, shadow-stack and SGX bits. A ring 3
fault prints the vector, RIP, CR2, decoded access (`protection violation,
write, user access` or `not present, instruction fetch, user access`) and an
address class. The stack guard is reported as `stack guard page (stack
overflow)`; kernel/supervisor addresses are reported separately. The process
exits with `-(int)vector` (so a page fault is `-14`) and the kernel continues.
A fault while reporting another fault halts instead of recursing.

### Demonstration programs

| Program | What it shows |
|---|---|
| `VMTEST` | map, zero fill, write/read, protect, unmap, invalid requests, counters |
| `MAPTEST` | exact fixed mappings, overlap rejection, zero fill, unmap |
| `UNMAPTEST` | middle unmap, hole rejection, reuse, double-unmap rejection |
| `VMSTRESS` | 100 rounds of 8 map/fill/unmap cycles, 800 mappings, baseline restored |
| `PROTECTTEST` | a read-only page must fault on a ring 3 write |
| `NXFAULT` | executing an NX page must fault on instruction fetch |
| `GUARDTEST` | writing the stack guard must fault as a stack overflow |
| `MEMISOLATION` | parent and child map the same virtual address, different physical pages |
| `MEMCHILD` | the child half of `MEMISOLATION` |
| `VMCHURN` | test fixture: map/fill/unmap forever so `KILL` cleanup can be checked |

`make verify-vm` boots the ISO, runs the successful demos, checks each fault
report and the shell's survival, repeats `VMTEST`/`VMSTRESS` and verifies that
the free page count is unchanged, then runs an existing PEXE and ELF64 image.

### Limitations

- the heap still only grows; `SYS_HEAP_SHRINK` and `mremap` do not exist;
- anonymous mappings only: no file-backed, shared or device mappings, no
  `fork` inheritance and no demand paging beyond the existing test window;
- `mprotect` is limited to the mmap window, so a user cannot change text,
  stack or heap permissions;
- the mmap window is 64 MiB per process and the heap is 16 MiB; both are
  virtual limits, while physical memory is the real limit;
- there is no `MAP_FIXED_NOREPLACE`/`MAP_ANONYMOUS` flag word; a non-zero
  address is the fixed form and `flags` must be zero;
- no guard page is inserted at the end of the heap or between two mmap
  regions; the stack guard is the explicit one;
- page-table pruning reclaims empty tables, but the process keeps its PML4
  until exit;
- the kernel stack still has a canary, not a guard page.

## User file system access

Milestone 10 gives a ring 3 process its own file descriptors. The kernel entry
point is `kernel/fs/user_fs.c`; `int 0x80` sends numbers 7..19 there before the
console calls. `kernel/include/user_abi.h` is shared by the kernel and
`user/runtime.c`, so a change to a structure, a constant or an error code is a
compile error on both sides instead of a silent ABI mismatch.

### System calls

| Number | Name | Arguments | Result |
|---|---|---|---|
| 7 | `SYS_OPEN` | `rdi` path, `rsi` flags | file descriptor |
| 8 | `SYS_READ_FILE` | reserved | `-ENOSYS` |
| 9 | `SYS_CLOSE` | `rdi` descriptor | `0` |
| 10 | `SYS_FREAD` | `rdi` descriptor, `rsi` buffer, `rdx` length | bytes read |
| 11 | `SYS_FWRITE` | `rdi` descriptor, `rsi` buffer, `rdx` length | bytes written |
| 12 | `SYS_CREATE` | `rdi` path | file descriptor |
| 13 | `SYS_DELETE` | `rdi` path | `0` |
| 14 | `SYS_STAT` | `rdi` path, `rsi` `struct user_stat *` | `0` |
| 15 | `SYS_MKDIR` | `rdi` path | `0` |
| 16 | `SYS_OPENDIR` | `rdi` path | directory descriptor |
| 17 | `SYS_READDIR` | `rdi` descriptor, `rsi` `struct user_dirent *` | `1`, `0` at end |
| 18 | `SYS_CLOSEDIR` | `rdi` descriptor | `0` |
| 19 | `SYS_RMDIR` | `rdi` path | `0` |

`USER_O_RDONLY`, `USER_O_WRONLY`, `USER_O_RDWR` and `USER_O_APPEND` are the
only accepted flags. One call moves at most `SYS_FILE_IO_MAX` (4096) bytes and
a path is at most `USER_PATH_MAX` (128) characters. Errors are negative POSIX
numbers (`-ENOENT`, `-EBADF`, `-EFAULT`, `-EROFS`, ...); `uerrstr()` in the
runtime turns them into text.

### Descriptor table

`struct fd_table` is embedded in the PCB (`kernel/include/fdtable.h`,
`kernel/lib/fdtable.c`) and holds `FD_MAX` (16) entries. Each entry stores the
VFS node, the kind (`FD_KIND_FILE`, `FD_KIND_DIR`, `FD_KIND_PIPE` or
`FD_KIND_MQ`), the access bits, the current offset, the directory cursor, the
`O_APPEND` flag and, for IPC, the internal object index. `fd_alloc()`
takes the first free slot, `fd_get()` validates the index on every operation,
and `fd_close_all()` releases the whole table.

The offset belongs to the descriptor, so two `OPEN`s of one file read
independently. `O_APPEND` computes the offset from the current file size on
every write instead of trusting the stored offset.

### Validating user memory

The kernel never dereferences a user pointer directly:

- `copy_user_string()` accepts a path one byte at a time, calling
  `uspace_user_range()` for every address before reading it. A kernel address,
  an unmapped page or a missing terminator fails with `-EFAULT` or
  `-ENAMETOOLONG` before the VFS is reached.
- `SYS_FREAD`, `SYS_FWRITE`, `SYS_STAT` and `SYS_READDIR` validate the whole
  destination or source range first (`uspace_user_range()` checks the
  canonical form, the user half and the present/writable bits).
- Paths are normalised with the same `path_resolve()` the shell uses, relative
  to the root of `C:`. There is no per-process working directory yet.

### Lifecycle and stale handles

A descriptor must never outlive the object it names:

- The reaper calls `user_fs_release()` before `user_release()`, so a process
  that exits with a file open returns its descriptors, address space and stack.
- `vfs_remove()` and `vfs_rmdir()` call the remove hook, which clears every
  process's handle to the removed node. A later `SYS_FREAD` on that handle
  returns `-EBADF`; it never reaches a freed inode.
- `FORMAT` and `MOUNT` change the backend, and the backend hook closes every
  user handle in every live process.
- `USERINFO` now prints the open descriptor count next to the page count.

### Serialising the VFS

The shell and ring 3 both call the VFS. `vfs_set_guard()` installs
`sched_preempt_disable`/`sched_preempt_enable`, and every public VFS function
wraps its work in `VFS_GUARDED()`, so a syscall cannot be preempted halfway
through a PFS operation. Each file syscall takes the guard once around the
whole operation, so a path lookup and the descriptor allocation that follows
cannot be split by a concurrent `DEL` or `FORMAT`. `FORMAT` and `MOUNT` take
the same guard around the format or mount call and the backend switch. Because
the guard disables preemption, a USB transfer reached from a guarded call
polls in place instead of sleeping (`delay_ms()` in `xhci.c`); sleeping would
block the only runnable thread while the lock keeps the scheduler from
returning to it.

### Read-only volumes

`pfs.c` asks `device_read_only()` in `create_node`, `destroy_node`,
`move_node`, `write_node` and `pfs_format`. A read-only device returns
`VFS_EPERM`, which the shell prints as an error and ring 3 receives as
`-EROFS`. This is the kernel's own check, independent of the shell's warning
and of the live USB policy.

### Programs

Nine new ring 3 programs exercise the ABI from the other side:

| Program | What it checks |
|---|---|
| `FCREATE` | create, write, stat, a 4 KiB buffer and a rejected 4097-byte write |
| `FREAD` | two descriptors of one file read independently |
| `FAPPEND` | `O_APPEND` appends without truncating |
| `FDIR` | `OPENDIR`/`READDIR`/`CLOSEDIR` list the root |
| `FSTAT` | metadata and `ENOENT` for a missing file |
| `FREMOVE` | create and remove a directory and a file |
| `FERRORS` | bad descriptors, kernel pointers, read-only descriptors, empty I/O |
| `FMULTI` | two processes write and read their own pid-named file at the same time |
| `FHOLD` | exit with an open descriptor, and `DEL` invalidating it from the shell |

`user/runtime.c` provides the wrappers (`sys_open()`, `sys_fread()`,
`sys_mkdir()`, ...) plus `ustrlen()`, `ustrcmp()`, `uitoa()`, `ureadline()` and
`uerrstr()`, so the programs do not need a hosted libc.

`make verify-userfs` formats a 16 MiB image, runs every program, checks two
concurrent processes, checks page and block counts across repeated runs, then
reboots and verifies the files and their contents.

## Live USB boot

Milestone 8 boots PavanOS from a pendrive written by Rufus, on BIOS and on UEFI
machines. `make usb-image` produces a single 56 MiB file,
`build/pavanos-usb.img`, with three independent layers:

| Layer | Where | What it does |
|---|---|---|
| MBR + GRUB BIOS | sector 0, sectors 1..N | `boot.img` in the MBR with the partition table kept, `core.img` written straight after it, blocklist patched by `grub-mkimage` |
| FAT32 ESP | partition 1 | `\EFI\BOOT\BOOTX64.EFI` (GRUB EFI, `multiboot2`), `grub/grub.cfg`, `boot/grub-usb.cfg`, the kernel and the PavanFS image |
| PavanFS data | partition 2 | an empty, formatted PavanFS volume the shell can mount as `C:` |

`scripts/mkimage.py` does the work with no loop devices and no root: it writes
the partition table itself, builds `core.img` with `grub-mkimage`, copies
`boot.img` over sector 0 while keeping bytes 446..509, formats partition 1 with
`mkfs.vfat`/`mcopy` (mtools reads the file directly), and formats partition 2
with `scripts/mkfs_pfs.py`.

### Writing the stick with Rufus

1. `make usb-image` and use **`build/pavanos-usb.img`** (56 MiB,
   58720256 bytes). That file is
   the only artifact Rufus needs; do not point Rufus at `build/pavanos.iso`.
2. In Rufus select that file, the target pendrive, and the **DD image** mode.
   Rufus usually offers "DD image" automatically for this file; if it asks,
   choose DD (not ISO). DD mode copies the file byte for byte, which is what
   keeps the MBR, the GRUB core image, the FAT32 ESP and the PavanFS partition
   in place.
3. Start the write. **Every byte on the selected pendrive is erased**, including
   any other partition on it; Rufus also warns about this.

The image written to the stick contains:

| Region | Size | Contents |
|---|---|---|
| Sector 0 | 512 bytes | MBR with GRUB `boot.img` and the partition table |
| Sectors 1..573 | 292624 bytes | GRUB `core.img` (BIOS boot) |
| Partition 1 (`usb0p1`, LBA 8192) | 36 MiB FAT32 (73728 sectors) | ESP: `\EFI\BOOT\BOOTX64.EFI`, `grub/grub.cfg`, `boot/grub-usb.cfg`, kernel, PavanFS image |
| Partition 2 (`usb0p2`, LBA 81920) | 16 MiB (32768 sectors) | empty, formatted PavanFS volume, becomes `C:` |

### Booting the stick

* **BIOS/legacy**: open the firmware boot menu (usually `F12`, `F11`, `F9` or
  `Esc` at power-on) and pick the USB-HDD entry, or set USB-HDD first in the
  boot order. GRUB starts from `boot.img`/`core.img` in the MBR and hands over
  Multiboot 1 in VGA text mode.
* **UEFI**: pick the same pendrive in the UEFI boot menu. The firmware runs
  `\EFI\BOOT\BOOTX64.EFI`, GRUB switches to a GOP mode and hands over
  Multiboot 2 with a linear framebuffer, so PavanOS works on UEFI-only laptops
  without VGA text mode.
* **Secure Boot must be off.** The EFI binary is unsigned, so firmware with
  Secure Boot enabled refuses to run it.

`BOOTINFO` and the boot banner report which path ran (`BIOS firmware,
Multiboot 1` or `UEFI firmware, Multiboot 2`) and which console backend is in
use (`vga text` or `framebuffer`).

### Persistence

The stick keeps its data between boots: `C:` is partition 2 (`usb0p2`), a
PavanFS volume, so files written there survive a reboot, and an unclean unplug
loses nothing that was already written (PavanFS has no write-back cache).
`FORMAT C:` re-creates it. Partition 1 is the ESP: `MOUNT` lists it as
`usb/ro` and it is never mounted or written, so the firmware payloads stay
intact. The PavanFS image also lives in the ESP for the loader, but the shell
always uses the dedicated partition.

### UEFI: no VGA text mode

A UEFI machine has no `0xB8000` text buffer, so the console cannot be VGA text
there. Three changes make the kernel usable on such a laptop:

* the Multiboot2 header in `boot/boot.S` carries a framebuffer request tag
  (type 5, `1024x768x32`), 8-byte aligned, so GRUB sets up a GOP mode and hands
  the kernel a linear framebuffer instead of leaving it with nothing;
* `boot/grub-usb.cfg` sets `gfxmode`/`gfxpayload=keep` on EFI and keeps plain
  text on BIOS, and finds its root by label (`PAVANOS`) with `(hd0,msdos1)` as
  the fallback;
* `kernel/kmain.c` defers every message until the console is ready, and
  `kernel/drivers/fbcon.c` draws into the framebuffer (`vmm_map_mmio` for the
  window, a bitmap font, software scroll); the serial port keeps working
  unchanged, so the tests read the same log on both firmwares.

`Boot:` in the banner reports which path ran: `BIOS firmware, Multiboot 1` or
`UEFI firmware, Multiboot 2`.

### Live mode

When a USB volume is present the kernel treats the session as live: the
internal ATA disks are marked read-only before anything can write to them
(`volumes_probe()`), the formatted stick becomes `C:`, and `MOUNT 0` on the
internal disk answers `ata0 is read-only: live USB mode never writes to internal
disks.` Nothing on the host machine's disk is touched, which is the point of a
live USB.

The flag lives on the block device itself and is inherited by every partition
slice, so the refusal happens in three places: `MOUNT`/`FORMAT C:` never see
those volumes as writable, the slice inherits `read_only`, and `block_write()`
returns `BLOCK_EPERM` before the ATA driver is reached. `DISKS` prints
`ata0 read-only` and `MOUNT` prints the partitions as `ata/ro`. `test_volumes`
covers the whole matrix on the host (bus provenance, MOUNT refusal, direct
block write on device and slice, `pfs_format` refusal, byte-identical image,
writable USB volume); the QEMU audit repeats it against a real disk image.

`scripts/verify-usb-image.py` boots the image twice with QEMU: as an IDE disk
with SeaBIOS, and as a stick behind `qemu-xhci` with OVMF; a third UEFI boot
counts lit pixels in the framebuffer to prove the console really drew there.

## Hardware compatibility and device drivers

Milestone 18 keeps the kernel's hardware assumptions explicit instead of
letting every driver probe the bus on its own.  There is no dynamic loader and
no firmware runtime: the registry, ACPI tables and device probes are static,
bounded and read-only where possible.

### Driver registry

`kernel/include/driver.h` and `kernel/lib/driver.c` hold a fixed table of
driver descriptors (`DRIVER_MAX` = 16).  A descriptor names the bus, an
optional PCI match (vendor, device, class, subclass, programming interface,
with a mask) and an optional probe callback.  `driver_probe_all()` walks the
PCI table once, binds the first matching device and records one of
`registered`, `matched` (a device matched but no probe exists), `active` or
`failed`.  `DRIVERS` prints the table with the bound address and detail.
`driver_bind()` records a result for platform, USB and ACPI drivers that
initialise themselves.

The registry owns no heap memory and never frees a descriptor.  A probe is
run at most once per boot, so a failed probe cannot leave a dangling pointer
or retry forever.

### ACPI discovery

`kernel/drivers/acpi.c` finds the RSDP from the Multiboot 2 ACPI tag when the
loader supplies one, otherwise from the EBDA or the `0xE0000..0xFFFFF` BIOS
window.  `kernel/lib/acpi.c` is pure and host-testable: it validates the RSDP
v1/v2 checksums and length, the RSDT/XSDT header and every table checksum,
then parses the MADT.  The MADT header is 44 bytes (the standard 36-byte table
header plus the local-APIC address and flags), and entries are walked with
their own length; a truncated entry or table is rejected.

Only `FACP`, `APIC`, `HPET`, `WAET` and similar table headers are retained as
references.  ACPI memory is never written, no AML is executed and no power
management operation is performed.  `ACPI` shows the RSDP, root signature,
table list, OEM ID and MADT CPU/I/O-APIC/override counts; `HWINFO` shows a
compact summary.

### ATA PIO

The legacy primary channel now probes both master and slave.  Each usable
drive is registered as its own `struct block_device` (`ata0`, `ata1`) with
its own identify data: model, serial, firmware, sector count and LBA/LBA48/DMA
capability.  Reads and writes remain LBA28 PIO, bounded to 256 sectors per
request and to the drive's sector count; a floating bus or a drive that never
releases `BSY` returns `BLOCK_ENODEV`/`BLOCK_ETIMEOUT` instead of hanging.
`ATA` prints the identify data and the last error register.  The block layer,
PavanFS and Live USB read-only policy are unchanged.

AHCI/SATA is detected through PCI class `0x01`, subclass `0x06`, programming
interface `0x01`.  The registry reports it as `matched, no probe`; no AHCI
driver is claimed.  This is deliberate: a partial AHCI implementation would
risk corrupting a disk that the PIO path cannot see.

### USB HID keyboard

`kernel/drivers/usb_hid.c` handles a boot-protocol keyboard.  Enumeration
selects the HID interface, finds its interrupt IN endpoint and configures it
with `xhci_ep_configure()`.  The xHCI driver keeps a separate interrupt ring,
queues one normal TRB and polls its completion from a background `USBHID`
task (the shell also polls on its wait path); a device that NAKs while idle
simply leaves the transfer pending.  The first
report is translated from the 8-byte boot layout into characters and injected
through `keyboard_inject_char()`, so the shell line editor, `SYS_READ` waiters
and the console-owner rules stay in one place.

GET_REPORT on the control endpoint is not used: QEMU (and some real devices)
NAK it while no key is pressed, which turns idle polling into a one-second
timeout and leaves a stale transfer behind.  The HID path never calls into
storage; `USBINFO` shows the HID state, report/key/error counters and the
controller registers.

### Shell diagnostics

| Command | Output |
|---|---|
| `ACPI` | RSDP, OEM ID, RSDT/XSDT, table signatures, MADT counts |
| `ATA` | Primary-channel drives, model, serial, firmware, LBA and last error |
| `DEVICES` | PCI table, block devices, ATA, USB devices, HID count, AHCI count |
| `DRIVERS` | Registered drivers, bus, state, bound PCI address and detail |
| `HWINFO` | Firmware, PCI/ACPI, ATA, USB, storage, AHCI and keyboard summary |

### Tests

`tests/host/test_driver.c` covers PCI matching, registration limits and
duplicate names; `test_acpi.c` covers RSDP/RSDT/XSDT/MADT checksums, truncation,
bad signatures and malformed entries; `test_usb_hid.c` covers the boot report
translator; `test_usb.c` covers interrupt endpoint discovery.
`make verify-hw` boots four QEMU configurations: a plain PC, Q35 with AHCI,
xHCI plus a USB keyboard (typing through the HID path), and xHCI plus a
disposable USB mass-storage image.  The ATA and USB images live under
`build/`; no physical disk is touched.

### Limitations

- ACPI is discovery only: no AML interpreter, no `_OSI`, no power management,
  no interrupt-controller programming and no hotplug.
- The driver registry matches one PCI device per driver; multiple controllers
  of the same class are not enumerated as separate instances.
- ATA supports one channel and two drives, LBA28 only; no secondary channel,
  ATAPI, DMA, interrupt-driven I/O or AHCI/SATA driver.
- USB HID supports the boot keyboard report only; no report descriptors, no
  mouse, no consumer keys, no NKRO and no hub.  A background `USBHID` task
  polls the interrupt endpoint, so both the shell and a ring 3 `SYS_READ`
  receive keys.
- USB interrupt transfers are polled; there is no MSI/interrupt-controller
  support, so a device that never completes a transfer stays pending (the
  endpoint is reset after a bounded timeout).

## Safety

Every test runs in QEMU with an image file (`build/usb-test.img`), never a real
device: `-device qemu-xhci -drive if=none,id=stick,file=... -device
usb-storage,drive=stick`. Writes go through PavanFS's write-through path, so a
stick survives an unclean unplug the same way it survives closing the QEMU
window.

## Known limitations

- ATA supports one IDE channel and both drives, LBA28 only; no secondary bus,
  no ATAPI, no DMA, no interrupts from the disk and no AHCI/SATA driver.  AHCI
  controllers are detected and reported as unsupported.
- PavanFS v1: 128 inodes, 6656-byte files, 208 entries per directory, 16 MiB
  volumes, single volume `C:`, no timestamps, no permissions, no sparse files,
  no symbolic links, no journal. Directories never shrink (removed entries are
  reused, and `RD` frees the blocks).
- `CHKDSK` reports problems but does not repair them; the documented recovery
  path is to copy data off and run `FORMAT C:`.  It validates the superblock
  checksum, bitmaps, inode sizes, block ownership, directory names, reference
  counts and reachability, but it cannot recover a file whose data blocks were
  overwritten.
- `MD` creates one level at a time; the parent must already exist.
- No wildcards (`*`), no `DEL /S`, no `XCOPY`, no batch files, no environment
  variables. Redirection exists only for `ECHO`.
- `COPY`/`MOVE` overwrite an existing destination file without asking.
- No write-back cache, so every write costs a disk flush; fine for a shell, slow
  for bulk data.
- Memory: the shell and the kernel threads share the kernel address space, and
  there is no copy-on-write, no swap, no page reclaim and no NUMA. The kernel
  can address 4 GiB of physical memory (2 MiB boot pages); RAM above that is
  reported and ignored.
- Kernel heap pages are never returned to the PMM (the heap grows and keeps its
  pages).  User page tables are pruned by `munmap` and all user pages are freed
  at process exit; at most 8 demand-paged regions and 64 free virtual ranges
  per window can exist at once.
- User mode has no `fork`/`execve` pair: `SPAWN` starts a fresh image and
  `WAIT` collects it, but there are no signals, no shared memory, no threads
  inside a process and no `KILL` from ring 3. Programs can be embedded (PEXE or
  ELF64) or loaded from `C:` with the shell's `EXEC`; there is no dynamic
  linker, no shared library and no loader for a running process.
- The user half is 512 GiB at a fixed base with a fixed layout: the
  program's `PT_LOAD` segments below the private data page, then one private
  data page, a four page stack, a 16 MiB heap and a 64 MiB anonymous mmap
  window. There is no `brk`, no shared mapping, no file-backed mapping and no
  way to choose an address outside the mmap window; the heap
  grows upward only and never shrinks until the process exits.
- `SYS_READ` blocks on the keyboard wait queue; when `stdin_fd` names a pipe
  it blocks on that pipe instead. `SYS_READ_TIMEOUT` adds an absolute PIT
  deadline with tick granularity (10 ms at 100 Hz). There is no
  `poll`/`select`, no file wait queue, and only the console owner may consume
  keys. Ctrl+C is the only foreground signal and it only terminates the
  console owner.
- Kernel threads still run in ring 0 with the kernel address space; only
  processes created by `RUN`, `EXEC` or `SPAWN` are isolated, and `SPAWN` can
  only load an embedded or `C:` image, never an arbitrary in-memory one.
- The process table is a fixed array of 64 slots, kernel stacks are a fixed
  16 KiB (four pages) and there is no guard page under a kernel stack - an
  overflow is detected after the fact by the canary at the bottom of the stack
  (`SCHED` reports it), not prevented. User stacks do have an unmapped guard
  page below them.
- Round robin only: no priorities, no deadline scheduling, no CPU affinity, no
  load balancing. A task that spins forever is only stopped by the preemption
  slice, and every task has the same weight.
- Single CPU. The APs stay in the firmware's halt loop, and the scheduler is
  written for one CPU: there are no locks, only interrupt masking and a
  preemption depth counter. Nothing is SMP safe yet.
- No `join`/`wait`, no exit codes visible from the shell, no task arguments, no
  named task instances (`START COUNT` twice gives two `COUNT` rows), and a task
  cannot create another task.
- IPC is anonymous and local: a pipe or queue has no name, no `fork`, no
  `mmap` sharing and no descriptor passing over a socket. A queue holds at most
  8 messages of 256 bytes, a pipe 4 KiB, and the kernel has 16 pipes and 8
  queues in total. A blocked queue sender is not woken when every receiver
  closes; the descriptor must be closed or the peer must receive.
- The shell supports exactly two commands in a pipeline. A builtin on one side
  is captured through an 8 KiB buffer and only `FIND` consumes that input;
  `RUN`/`SPAWN` are asynchronous and are not pipeline stages.
- The user heap only grows: `free()` coalesces but never unmaps pages, so a
  process keeps its peak mapping (up to 16 MiB) until it exits. There is no
  `sbrk`, no `SYS_HEAP_SHRINK`, no `mremap` and no guard page at the heap end;
  the stack has an explicit guard page.
- `malloc` is first-fit and single-threaded; it coalesces but does not compact,
  so a pathological alloc/free pattern can fragment the heap below its peak.
  `aligned_alloc` accepts power-of-two alignments up to the 16 MiB heap size.
- No floating point in kernel threads: the build uses `-mgeneral-regs-only`, and
  no FPU/SSE state is saved on a context switch.
- `MEMTEST` covers the allocators, not concurrency.
- Serial input is still output-only, and there is no networking.
- USB: one xHCI controller, root ports only (no hubs, so no devices behind a
  hub), control, bulk and one interrupt IN endpoint (used by the HID keyboard),
  no isochronous transfers, no streams, no UAS, no EHCI/UHCI companion
  controllers. Transfers are polled, so a device that stops answering costs a
  timeout (1 s) per request, and the controller interrupt is not enabled yet.
- USB storage: Bulk-Only Transport only, one LUN, SCSI block commands only (no
  `MODE SENSE`, no `START STOP UNIT`, so the drive is never spun down), one
  command at a time, and a surprise removal leaves the block device in place
  failing every request with `BLOCK_ENODEV` instead of unmounting the volume.
- USB storage is limited by PavanFS: 16 MiB per volume, 512-byte sectors, one
  volume mounted as `C:` at a time.
- Live USB: UEFI boots through GRUB EFI (`BOOTX64.EFI`), not a native loader
  that calls `ExitBootServices` itself, so Secure Boot must be off (the image
  is unsigned); the BIOS path needs a machine that boots USB-HDD via the MBR.
  No `UEFI` runtime services are used after `ExitBootServices`, and the
  framebuffer console assumes a 32-bit GOP mode.
- Live mode marks every internal ATA disk read-only as soon as a USB volume is
  present, so a normal boot from the internal disk with a stick plugged in also
  loses write access to that disk until the stick is removed and the machine
  rebooted.
- ACPI is read-only discovery; the kernel does not execute AML, program the
  interrupt controller from MADT, or support suspend/resume.  The USB HID
  keyboard is boot-protocol only and its interrupt endpoint is polled.
- Volumes are discovered from the MBR at boot only, so a partition table
  written after boot needs a reboot. FAT partitions (the `36 MiB` ESP of the
  USB image, `usb0p1`) are listed but read-only: PavanFS cannot use them and
  must not overwrite the firmware payload.
- Release media are not bit-for-bit reproducible: GRUB standalone images and
  the FAT32 metadata carry timestamps and tool-version-dependent layout.
  `make release` therefore publishes exact SHA-256 checksums in
  `build/release/SHA256SUMS`; compare those, not a rebuild.
- `aligned_alloc` accepts a power-of-two alignment no larger than the heap
  window (16 MiB).  A larger alignment returns `NULL` instead of trying to
  place a pointer outside the arena.  There is still no `posix_memalign`,
  `memalign` or `reallocarray` alias.
- The Live USB image is unsigned, so UEFI Secure Boot must be disabled.  The
  image is an MBR disk with a FAT32 boot partition and a PavanFS data
  partition; GPT-only firmware or a machine that refuses legacy USB-HDD
  booting needs a BIOS/UEFI compatibility setting.
- The 1.0 release remains single-CPU, has no networking, no signals, no
  `fork`/`execve`, no shared memory, no file-backed mappings and no swap.  The
  user heap grows to a 16 MiB ceiling and is reclaimed only when the process
  exits.

## Next milestone

Milestone 20 completes the 1.0 release candidate.  Do not begin Milestone 21
without explicit approval.  Natural candidates for the 1.x line: an
AHCI/SATA driver with real hardware tests, ACPI interrupt and power-management
support, a USB HID mouse and report-descriptor parser, `SYS_LSEEK` and
`SYS_TRUNCATE`, heap shrinking and `mremap`, file-backed mappings, signals,
or a non-blocking `poll`/`select` over console, pipe and queue descriptors.
