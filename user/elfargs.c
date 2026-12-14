/* ELFARGS: print the initial argc/argv stack. */

#include "runtime.h"

static volatile unsigned long elf_args_data = 0x41524756ull;

int elf_main(int argc, char **argv)
{
    if (elf_args_data != 0x41524756ull) {
        uputs("ELFARGS: data segment was not loaded\n");
        return 1;
    }

    uputs("ELFARGS: argc=");
    uputn(argc);
    uputs("\n");

    for (int i = 0; i < argc; i++) {
        uputs("ARGV[");
        uputn(i);
        uputs("]=");
        uputs(argv[i] != 0 ? argv[i] : "(null)");
        uputs("\n");
    }

    uputs("ELFARGS: OK\n");
    return 0;
}
