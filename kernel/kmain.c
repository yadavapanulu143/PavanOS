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
#include <io.h>
#include <isr.h>
#include <keyboard.h>
#include <memfs.h>
#include <pfs.h>
#include <pic.h>
#include <shell.h>
#include <stdint.h>
#include <vfs.h>

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u

void kmain(uint32_t magic, uint32_t mb_info)
{
    (void)mb_info;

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
