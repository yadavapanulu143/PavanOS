/* NXFAULT: executing a non-executable anonymous mapping must fault. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    void *page = umap(NULL, 4096, UPROT_READ | UPROT_WRITE);

    if (page == NULL) {
        printf("NXFAULT: cannot map a page\n");
        return 1;
    }

    printf("NXFAULT: executing non-executable page now\n");
    void (*entry)(void) = (void (*)(void))page;
    entry();
    printf("NXFAULT: FAILED, execution was allowed\n");
    return 1;
}
