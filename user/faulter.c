/* FAULT: touches an address that is not mapped in this process.
 *
 * The page fault is raised in ring 3, so the kernel kills this process and
 * keeps running; the shell is still there afterwards.
 */

#include "runtime.h"

int main(void)
{
    uputs("FAULT: writing to unmapped address 0x1000\n");

    volatile long *nowhere = (volatile long *)0x1000UL;
    *nowhere = 0xDEAD;

    uputs("FAULT: still alive, this line must not appear\n");
    return 1;
}
