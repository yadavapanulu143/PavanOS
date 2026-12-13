/* YIELD: gives the CPU up repeatedly, then reports. */

#include "runtime.h"

#define YIELDS 5

int main(void)
{
    uputs("YIELD: starting\n");

    for (int i = 0; i < YIELDS; i++) {
        uputc('.');
        sys_yield();
    }

    uputs("\nYIELD: ");
    uputn(YIELDS);
    uputs(" yields done\n");

    return 0;
}
