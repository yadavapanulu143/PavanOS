/*
 * PavanOS kernel entry point.
 *
 * Called by boot/boot.S in 64-bit long mode with:
 *   magic   - Multiboot 1 bootloader magic
 *   mb_info - physical address of the Multiboot information structure
 */

#include <console.h>
#include <io.h>
#include <stdint.h>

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

    cpu_halt_forever();
}
