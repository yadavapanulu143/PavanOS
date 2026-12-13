/* KWRITE: writes to the kernel image through its identity mapping.
 *
 * 0x100000 is mapped in every address space, but only for ring 0, so this is
 * a protection violation (page fault with the U/S bit) and the process dies.
 */

#include "runtime.h"

int main(void)
{
    uputs("KWRITE: writing to kernel memory at 0x100000\n");

    volatile long *kernel = (volatile long *)0x100000UL;
    *kernel = 0;

    uputs("KWRITE: still alive, this line must not appear\n");
    return 1;
}
