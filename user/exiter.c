/* EXIT: terminates with a status code the kernel reports. */

#include "runtime.h"

int main(void)
{
    uputs("EXIT: calling SYS_EXIT with status 7\n");
    sys_exit(7);

    return 0;                          /* not reached */
}
