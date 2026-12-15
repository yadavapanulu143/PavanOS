/* MEMISOLATION: two processes cannot observe each other's mmap pages. */

#include <uapp.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("MEMISOLATION: check failed at line %d\n", __LINE__);       \
        }                                                                      \
    } while (0)

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    volatile unsigned long *cell =
        (volatile unsigned long *)(uintptr_t)USER_MMAP_BASE;
    void *page = umap((void *)(uintptr_t)USER_MMAP_BASE, 4096,
                      UPROT_READ | UPROT_WRITE);

    CHECK(page != NULL);
    if (page == NULL) {
        printf("MEMISOLATION: %d checks, %d failed\n", checks, failures);
        return 1;
    }

    CHECK(*cell == 0);
    *cell = 0x1111;
    CHECK(*cell == 0x1111);

    long pid = uspawn("MEMCHILD", NULL);
    CHECK(pid > 0);

    int status = -1;

    if (pid > 0) {
        long got = uwaitpid(pid, &status, 0);

        CHECK(got == pid);
        CHECK(status == 0);
    }

    CHECK(*cell == 0x1111);
    printf("MEMISOLATION: parent pid %ld kept 0x%lx after child\n",
           ugetpid(), *cell);

    CHECK(umunmap(page, 4096) == 0);
    printf("MEMISOLATION: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
