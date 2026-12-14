/* CHILDSLEEP: stays alive long enough for a parent (or TASKLIST) to observe
 * it, then exits with status 0. */

#include "runtime.h"

#define CHILDSLEEP_MS 3000

int main(void)
{
    uputs("CHILDSLEEP: pid ");
    uputn((unsigned long)sys_getpid());
    uputs(" ppid ");
    uputn((unsigned long)sys_getppid());
    uputs(" sleeping\n");

    sys_sleep(CHILDSLEEP_MS);

    uputs("CHILDSLEEP: exiting 0\n");
    return 0;
}
