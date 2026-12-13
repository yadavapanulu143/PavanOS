/* ECHO: reads keyboard input through SYS_READ and echoes it. */

#include "runtime.h"

int main(void)
{
    char buffer[64];

    uputs("ECHO: type a line, end with Enter\n");

    unsigned long total = 0;

    while (total < sizeof(buffer) - 1) {
        long got = sys_read(buffer + total, 1);

        if (got <= 0) {
            sys_yield();               /* nothing yet: let others run */
            continue;
        }

        char c = buffer[total++];

        uputc(c);

        if (c == '\n')
            break;
    }

    uputs("ECHO: done\n");
    return 0;
}
