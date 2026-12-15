/* GUARDTEST: the page below the stack is a permanent guard page. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    volatile unsigned long *guard =
        (volatile unsigned long *)(uintptr_t)USER_STACK_GUARD;

    printf("GUARDTEST: touching the stack guard page now\n");
    *guard = 0x4755415244ull;
    printf("GUARDTEST: FAILED, guard page was writable\n");
    return 1;
}
