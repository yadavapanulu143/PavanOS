/*
 * PavanOS kernel entry point.
 *
 * Called by boot/boot.S in 64-bit long mode with:
 *   magic   - Multiboot 1 bootloader magic
 *   mb_info - physical address of the Multiboot information structure
 */

#include <console.h>
#include <io.h>
#include <isr.h>
#include <keyboard.h>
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

    vfs_init();
    shell_run();

    /* EXIT returns here: keep servicing interrupts but do nothing else. */
    for (;;)
        __asm__ volatile("sti; hlt");
}
