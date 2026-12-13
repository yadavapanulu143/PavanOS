/* GETPID: asks the kernel for the caller's process id. */

#include "runtime.h"

int main(void)
{
    long pid = sys_getpid();

    uputs("GETPID: my pid is ");
    uputn(pid);
    uputs("\n");

    return (int)(pid > 0 ? 0 : 1);
}
