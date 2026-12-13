/* SPIN: runs until somebody kills it; used by the KILL test. */

#include "runtime.h"

int main(void)
{
    uputs("SPIN: running until killed\n");

    for (unsigned long i = 0;; i++) {
        if ((i % 1000) == 0)
            sys_yield();
        else
            __asm__ volatile("pause");
    }
}
