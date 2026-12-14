/* WAITTEST: exercise every SYS_WAIT rule.
 *
 * - WNOHANG on a running child returns 0
 * - a blocking wait returns the pid and the status
 * - wait-any collects a different child
 * - a pid that is not a child fails with ECHILD
 * - waiting twice for the same child fails with ECHILD
 * - an ELF64 child receives argv and exits normally
 */

#include "runtime.h"

static void report(const char *what, long value)
{
    uputs("WAITTEST: ");
    uputs(what);
    uputs(" ");
    if (value < 0) {
        uputs("-");
        uputn((unsigned long)(-value));
    } else {
        uputn((unsigned long)value);
    }
    uputs("\n");
}

int main(void)
{
    uputs("WAITTEST: pid ");
    uputn((unsigned long)sys_getpid());
    uputs(" ppid ");
    uputn((unsigned long)sys_getppid());
    uputs("\n");

    long child = sys_spawn("CHILDSLEEP", 0, 0);

    if (child < 0) {
        report("spawn failed", child);
        return 1;
    }

    report("child PID", child);

    int status = -1;
    long got = sys_waitpid(child, &status, USER_WNOHANG);

    if (got != 0) {
        report("WNOHANG returned", got);
        return 1;
    }

    uputs("WAITTEST: WNOHANG returned 0\n");

    got = sys_waitpid(child, &status, 0);

    if (got != child || status != 0) {
        report("blocking wait returned", got);
        return 1;
    }

    report("blocking wait returned", got);
    report("status", status);

    long failing = sys_spawn("CHILDFAIL", 0, 0);

    if (failing < 0) {
        report("spawn failed", failing);
        return 1;
    }

    got = sys_waitpid(USER_WAIT_ANY, &status, 0);

    if (got != failing || status != 3) {
        report("wait-any returned", got);
        return 1;
    }

    report("wait-any returned", got);
    report("status", status);

    const char *argv[] = { "CHILDSLEEPELF", "alpha", "beta" };
    long elf = sys_spawn("CHILDSLEEPELF", argv, 3);

    if (elf < 0) {
        report("ELF spawn failed", elf);
        return 1;
    }

    got = sys_waitpid(elf, &status, 0);

    if (got != elf || status != 0) {
        report("ELF wait returned", got);
        return 1;
    }

    report("ELF wait returned", got);
    report("ELF status", status);

    got = sys_waitpid(1, &status, 0);

    if (got != -SYS_ECHILD) {
        report("non-child wait returned", got);
        return 1;
    }

    report("non-child wait returned", got);

    got = sys_waitpid(child, &status, 0);

    if (got != -SYS_ECHILD) {
        report("double wait returned", got);
        return 1;
    }

    report("double wait returned", got);

    got = sys_waitpid(0, &status, 0);

    if (got != -SYS_EINVAL) {
        report("bad pid returned", got);
        return 1;
    }

    report("bad pid returned", got);

    uputs("WAITTEST: OK\n");
    return 0;
}
