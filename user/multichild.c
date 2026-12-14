/* MULTICHILD: three concurrent children, collected with wait-any. Each pid
 * must be returned exactly once with status 0. */

#include "runtime.h"

#define MULTI_COUNT 3

int main(void)
{
    long pids[MULTI_COUNT];
    int seen[MULTI_COUNT] = { 0, 0, 0 };

    uputs("MULTICHILD: pid ");
    uputn((unsigned long)sys_getpid());
    uputs("\n");

    for (int i = 0; i < MULTI_COUNT; i++) {
        pids[i] = sys_spawn("CHILDSLEEP", 0, 0);

        if (pids[i] < 0) {
            uputs("MULTICHILD: spawn failed\n");
            return 1;
        }
    }

    uputs("MULTICHILD: child PIDs");
    for (int i = 0; i < MULTI_COUNT; i++) {
        uputs(" ");
        uputn((unsigned long)pids[i]);
    }
    uputs("\n");

    for (int i = 0; i < MULTI_COUNT; i++) {
        int status = -1;
        long got = sys_waitpid(USER_WAIT_ANY, &status, 0);
        int match = -1;

        for (int j = 0; j < MULTI_COUNT; j++) {
            if (pids[j] == got)
                match = j;
        }

        if (match < 0 || seen[match] || status != 0) {
            uputs("MULTICHILD: bad reap\n");
            return 1;
        }

        seen[match] = 1;
        uputs("MULTICHILD: reaped ");
        uputn((unsigned long)got);
        uputs(" status ");
        uputn((unsigned long)status);
        uputs("\n");
    }

    uputs("MULTICHILD: all children reaped\n");
    uputs("MULTICHILD: OK\n");
    return 0;
}
