/*
 * PavanOS kernel entry point.
 *
 * Called by boot/boot.S in 64-bit long mode with:
 *   magic   - Multiboot 1 bootloader magic
 *   mb_info - physical address of the Multiboot information structure
 */

#include <ata.h>
#include <block.h>
#include <console.h>
#include <dma.h>
#include <heap.h>
#include <io.h>
#include <isr.h>
#include <keyboard.h>
#include <kheap.h>
#include <memfs.h>
#include <multiboot.h>
#include <pfs.h>
#include <pic.h>
#include <pit.h>
#include <pmm.h>
#include <shell.h>
#include <stdint.h>
#include <thread.h>
#include <vfs.h>
#include <vmm.h>

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u

static void memory_init(uint32_t mb_info)
{
    int rc = pmm_init(mb_info);

    if (rc != PMM_OK) {
        kprintf("Memory: %s\n", pmm_status_string(rc));
        kprintf("  System halted: the kernel needs the Multiboot memory map.\n");
        cpu_halt_forever();
    }

    struct pmm_stats pmm;
    pmm_get_stats(&pmm);

    kprintf("Memory: %u MiB usable, %u pages of 4 KiB, %u free\n",
            (unsigned)(pmm.usable_bytes / (1024u * 1024u)),
            (unsigned)pmm.usable_pages, (unsigned)pmm.free_pages);

    rc = vmm_init();

    if (rc != VMM_OK) {
        kprintf("Paging: %s\n", vmm_status_string(rc));
        cpu_halt_forever();
    }

    isr_set_page_fault_hook(vmm_handle_page_fault);

    struct vmm_stats vm;
    vmm_get_stats(&vm);

    kprintf("Paging: 4 KiB pages, %u windows, NX %s\n", vm.windows,
            vm.nx ? "enabled" : "disabled");

    if (kheap_init() != 0) {
        kprintf("Heap: initialisation failed\n");
        cpu_halt_forever();
    }

    struct heap_stats heap;
    kheap_get_stats(&heap);

    kprintf("Heap: %u KiB mapped, %u KiB free\n",
            (unsigned)(heap.total_bytes / 1024u),
            (unsigned)(heap.free_bytes / 1024u));

    dma_init();
}

void kmain(uint32_t magic, uint32_t mb_info)
{
    console_init();

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC) {
        kprintf("PAVANOS\n");
        kprintf("boot error: bad Multiboot magic 0x%x\n", magic);
        cpu_halt_forever();
    }

    kprintf("PAVANOS\n");
    kprintf("Operating System successfully started!\n");
    kprintf("Kernel: Running\n");
    kprintf("Architecture: x86_64\n");

    isr_init();
    pic_remap(PIC_MASTER_OFFSET, PIC_SLAVE_OFFSET);
    pic_set_mask_all();
    irq_register(1, keyboard_handler);
    keyboard_init();

    kprintf("Interrupts: enabled\n");
    kprintf("Keyboard: ready\n");

    memory_init(mb_info);

    /* Multitasking: process table, idle thread and the round-robin scheduler.
     * The timer is programmed but stays masked until interrupts are on. */
    if (thread_init() != THREAD_OK) {
        kprintf("Tasks: scheduler initialisation failed\n");
        cpu_halt_forever();
    }

    if (pit_init(THREAD_TIMER_HZ) != PIT_OK) {
        kprintf("Tasks: timer initialisation failed\n");
        cpu_halt_forever();
    }

    irq_register(0, pit_tick);
    pic_clear_mask(0);

    kprintf("Tasks: round-robin, %u Hz timer, %u tick slice\n",
            pit_frequency(), (unsigned)SCHED_SLICE_TICKS);

#if PAVANOS_FAULT_TEST == 3
    kprintf("Fault test: raising breakpoint\n");
    __asm__ volatile("int $3");
#elif PAVANOS_FAULT_TEST == 14
    kprintf("Fault test: reading an unmapped address\n");
    {
        volatile uint64_t *unmapped = (volatile uint64_t *)(uintptr_t)0x00007F0000000000ull;
        kprintf("Fault test: unexpected value %p\n", (void *)(uintptr_t)*unmapped);
    }
#endif

    __asm__ volatile("sti");

    /* Adopt the boot context as the main kernel thread and start preemption. */
    thread_start();

    /* Storage: probe the ATA disk, then mount PavanFS on it. Without a disk the
     * shell falls back to the metadata-only in-memory backend. */
    int disk = ata_init();

    if (disk >= 0) {
        struct block_device *dev = block_device_at(disk);

        kprintf("Disk: ATA PIO %s, %u sectors (%u KiB)\n",
                ata_model(), ata_sector_count(), ata_sector_count() / 2);

        vfs_set_backend(pfs_backend());

        if (pfs_mount(dev) == VFS_OK) {
            kprintf("Filesystem: %s, %u KiB free of %u KiB\n",
                    vfs_backend_name(), pfs_free_bytes() / 1024,
                    pfs_total_bytes() / 1024);
        } else {
            kprintf("Filesystem: %s not formatted (run FORMAT C:)\n",
                    vfs_backend_name());
        }
    } else {
        kprintf("Disk: none (%s)\n", block_status_string(disk));
        vfs_set_backend(&memfs_backend);
        vfs_init();
        kprintf("Filesystem: %s (not persistent)\n", vfs_backend_name());
    }

    shell_run();

    /* EXIT returns here: keep servicing interrupts but do nothing else. */
    for (;;)
        __asm__ volatile("sti; hlt");
}
