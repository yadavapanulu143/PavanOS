/* ELFEXIT: return a non-zero status to the scheduler. */

#include "runtime.h"

static volatile unsigned long elf_exit_data = 0x45584954ull;

int elf_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    if (elf_exit_data != 0x45584954ull)
        return 2;

    uputs("ELFEXIT: exiting with status 7\n");
    return 7;
}
