/* ELFHELLO: prove an ELF64 PT_LOAD image runs in ring 3. */

#include "runtime.h"

static volatile unsigned long elf_hello_data = 0x454c463634ull;
static volatile unsigned char elf_hello_bss[4096] __attribute__((used));

int elf_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    for (unsigned long i = 0; i < sizeof(elf_hello_bss); i++) {
        if (elf_hello_bss[i] != 0) {
            uputs("ELFHELLO: BSS was not zero\n");
            return 1;
        }
    }

    if (elf_hello_data != 0x454c463634ull) {
        uputs("ELFHELLO: data segment was not loaded\n");
        return 1;
    }

    uputs("ELFHELLO: hello from ELF64\n");
    return 0;
}
