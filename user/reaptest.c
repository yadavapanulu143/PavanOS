/* REAPTEST: repeated spawn/wait cycles must not leak a PCB, a kernel stack or
 * user pages. The second phase fills the process table with zombie children
 * and proves the kernel reports the exhaustion and that WAIT releases every
 * slot again. */

#include "runtime.h"

#define REAP_CYCLES 8
#define REAP_MAX 64

int main(void)
{
    uputs("REAPTEST: pid ");
    uputn((unsigned long)sys_getpid());
    uputs("\n");

    for (int i = 0; i < REAP_CYCLES; i++) {
        long child = sys_spawn("CHILDFAIL", 0, 0);

        if (child < 0) {
            uputs("REAPTEST: spawn failed\n");
            return 1;
        }

        int status = 0;
        long got = sys_waitpid(child, &status, 0);

        if (got != child || status != 3) {
            uputs("REAPTEST: bad reap\n");
            return 1;
        }
    }

    uputs("REAPTEST: 8 children reaped\n");

    long pids[REAP_MAX];
    int spawned = 0;
    int full = 0;

    while (spawned < REAP_MAX) {
        long child = sys_spawn("CHILDFAIL", 0, 0);

        if (child == -SYS_ENOSPC) {
            full = 1;
            break;
        }

        if (child < 0) {
            uputs("REAPTEST: unexpected spawn error\n");
            return 1;
        }

        pids[spawned++] = child;
    }

    if (!full) {
        uputs("REAPTEST: table never filled\n");
        return 1;
    }

    uputs("REAPTEST: table full reported\n");

    for (int i = 0; i < spawned; i++) {
        int status = 0;
        long got = sys_waitpid(pids[i], &status, 0);

        if (got != pids[i] || status != 3) {
            uputs("REAPTEST: bad zombie reap\n");
            return 1;
        }
    }

    uputs("REAPTEST: all zombies reaped\n");
    uputs("REAPTEST: OK\n");
    return 0;
}
