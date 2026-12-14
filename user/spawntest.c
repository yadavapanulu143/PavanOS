/* SPAWNTEST: start a child with SYS_SPAWN, report both pids, block in WAIT
 * and check the status the child returned. */

#include "runtime.h"

int main(void)
{
    uputs("SPAWNTEST: pid ");
    uputn((unsigned long)sys_getpid());
    uputs(" ppid ");
    uputn((unsigned long)sys_getppid());
    uputs("\n");

    long child = sys_spawn("CHILDSLEEP", 0, 0);

    if (child < 0) {
        uputs("SPAWNTEST: spawn failed ");
        uputn((unsigned long)(-child));
        uputs("\n");
        return 1;
    }

    uputs("SPAWNTEST: child PID ");
    uputn((unsigned long)child);
    uputs("\n");
    uputs("SPAWNTEST: waiting\n");

    int status = -1;
    long got = sys_waitpid(child, &status, 0);

    if (got != child || status != 0) {
        uputs("SPAWNTEST: wait mismatch\n");
        return 1;
    }

    uputs("SPAWNTEST: wait returned ");
    uputn((unsigned long)got);
    uputs(" status ");
    uputn((unsigned long)status);
    uputs("\n");
    uputs("SPAWNTEST: OK\n");
    return 0;
}
