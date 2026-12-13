/* PRIVTEST: executes a privileged instruction from ring 3.
 *
 * CLI is not allowed at CPL 3, so the CPU raises #GP(0) before the
 * instruction has any effect.  The kernel kills this process only.
 */

#include "runtime.h"

int main(void)
{
    uputs("PRIVTEST: executing cli at CPL 3\n");
    __asm__ volatile("cli");

    uputs("PRIVTEST: still alive, this line must not appear\n");
    return 1;
}
