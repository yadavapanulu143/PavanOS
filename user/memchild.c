/* MEMCHILD: a second process maps the same virtual address independently. */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    volatile unsigned long *cell =
        (volatile unsigned long *)(uintptr_t)USER_MMAP_BASE;
    void *page = umap((void *)(uintptr_t)USER_MMAP_BASE, 4096,
                      UPROT_READ | UPROT_WRITE);

    if (page == NULL) {
        printf("MEMCHILD: cannot map the shared virtual address\n");
        return 1;
    }

    unsigned long before = *cell;

    *cell = 0x2222;
    unsigned long after = *cell;

    printf("MEMCHILD: pid %ld wrote 0x2222, read 0x%lx, before 0x%lx\n",
           ugetpid(), after, before);
    umunmap(page, 4096);
    return before == 0 && after == 0x2222 ? 0 : 1;
}
