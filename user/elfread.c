/* ELFREAD: read a file created by ELFWRITE and print it. */

#include "runtime.h"

static volatile unsigned long elf_read_data = 0x52454144ull;

int elf_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    if (elf_read_data != 0x52454144ull)
        return 2;

    long fd = sys_open("\\ELFWRITE.TXT", USER_O_RDONLY);

    if (fd < 0) {
        uputs("ELFREAD: open failed\n");
        return 1;
    }

    char buffer[256];
    long count = sys_fread(fd, buffer, sizeof(buffer) - 1);

    sys_close(fd);

    if (count < 0) {
        uputs("ELFREAD: read failed\n");
        return 1;
    }

    buffer[count] = '\0';
    uputs("ELFREAD: ");
    uputs(buffer);
    uputs("ELFREAD: OK\n");
    return 0;
}
