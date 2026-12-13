/* SLEEP: blocks in the kernel and resumes after the requested delay. */

#include "runtime.h"

int main(void)
{
    uputs("SLEEP: before sleeping 200 ms\n");
    sys_sleep(200);
    uputs("SLEEP: woke up\n");

    return 0;
}
