/* ISOLATE: proves that the private data page is per process.
 *
 * Every user process maps a writable page at USER_DATA_ADDR, but each one is
 * backed by a different physical page.  Run this program twice: each instance
 * writes its own pid and reads it back unchanged, so neither can observe the
 * other's value at the same virtual address.
 */

#include "runtime.h"

int main(void)
{
    long pid = sys_getpid();
    volatile long *cell = USER_DATA_ADDR;
    long before = *cell;

    *cell = pid;
    sys_sleep(150);                    /* let the other instance run */

    long after = *cell;

    uputs("ISOLATE: pid ");
    uputn(pid);
    uputs(" wrote ");
    uputn(pid);
    uputs(", read ");
    uputn(after);
    uputs(", previous value ");
    uputn(before);
    uputs("\n");

    if (after != pid) {
        uputs("ISOLATE: FAILED, another process changed my page\n");
        return 1;
    }

    uputs("ISOLATE: OK, private page unchanged\n");
    return 0;
}
