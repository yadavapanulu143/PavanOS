/* CHILDFAIL: exits immediately with status 3, for WAIT status checks. */

#include "runtime.h"

int main(void)
{
    uputs("CHILDFAIL: pid ");
    uputn((unsigned long)sys_getpid());
    uputs(" exiting 3\n");
    return 3;
}
