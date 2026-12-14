/* ORPHANTEST: the parent exits while the child is still running. The child
 * must keep running with no parent and be reaped by the kernel when it
 * exits. */

#include "runtime.h"

int main(void)
{
    uputs("ORPHANTEST: pid ");
    uputn((unsigned long)sys_getpid());
    uputs(" ppid ");
    uputn((unsigned long)sys_getppid());
    uputs("\n");

    long child = sys_spawn("CHILDSLEEP", 0, 0);

    if (child < 0) {
        uputs("ORPHANTEST: spawn failed\n");
        return 1;
    }

    uputs("ORPHANTEST: child PID ");
    uputn((unsigned long)child);
    uputs("\n");
    uputs("ORPHANTEST: exiting, the child keeps running\n");
    return 0;
}
