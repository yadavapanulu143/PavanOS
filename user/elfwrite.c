/* ELFWRITE: use the existing file syscalls from an ELF64 process. */

#include "runtime.h"

static volatile unsigned long elf_write_data = 0x57524954ull;

int elf_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    if (elf_write_data != 0x57524954ull)
        return 2;

    (void)sys_delete("\\ELFWRITE.TXT");

    long fd = sys_create("\\ELFWRITE.TXT");

    if (fd < 0) {
        uputs("ELFWRITE: create failed\n");
        return 1;
    }

    const char message[] = "written by ELF64\n";

    if (sys_fwrite(fd, message, sizeof(message) - 1) !=
        (long)(sizeof(message) - 1)) {
        sys_close(fd);
        uputs("ELFWRITE: write failed\n");
        return 1;
    }

    if (sys_close(fd) < 0) {
        uputs("ELFWRITE: close failed\n");
        return 1;
    }

    uputs("ELFWRITE: OK\n");
    return 0;
}
