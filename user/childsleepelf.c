/* CHILDSLEEPELF: the ELF64 counterpart of CHILDSLEEP. It prints the argv it
 * received from SYS_SPAWN, so the parent can prove argument passing works. */

#include "runtime.h"

int elf_main(int argc, char **argv)
{
    uputs("CHILDSLEEPELF: argc=");
    uputn((unsigned long)argc);
    uputs("\n");

    for (int i = 0; i < argc; i++) {
        uputs("CHILDSLEEPELF: argv[");
        uputn((unsigned long)i);
        uputs("]=");
        uputs(argv[i] != 0 ? argv[i] : "(null)");
        uputs("\n");
    }

    sys_sleep(200);

    uputs("CHILDSLEEPELF: exiting 0\n");
    return 0;
}
