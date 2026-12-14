/* ELFFAULT: deliberately write to an unmapped user address. */

#include "runtime.h"

int elf_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    volatile unsigned long *bad = (volatile unsigned long *)0;
    *bad = 1;

    uputs("ELFFAULT: not reached\n");
    return 0;
}
