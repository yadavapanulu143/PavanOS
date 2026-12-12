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
#include <stdint.h>

#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u

/*
 * Milestone 2 diagnostic: echo buffered keystrokes so the keyboard path can be
 * exercised before the shell exists. Milestone 3 replaces this with a prompt.
 */
static void keyboard_echo(void)
{
    int c;

    while ((c = keyboard_read_char()) >= 0) {
        if (c == '\b')
            kprintf("\b \b");
        else if (c == '\n')
            kprintf("\n");
        else if (c >= 0x20 && c < 0x7F)
            kprintf("%c", c);
    }
}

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

    for (;;) {
        keyboard_echo();
        __asm__ volatile("sti; hlt");
    }
}
