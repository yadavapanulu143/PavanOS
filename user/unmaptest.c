/* UNMAPTEST: release a middle mapping, reuse the hole and reject double free. */

#include <uapp.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("UNMAPTEST: check failed at line %d\n", __LINE__);          \
        }                                                                      \
    } while (0)

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    struct user_vm_info before;
    struct user_vm_info after;
    unsigned char *base = (unsigned char *)(uintptr_t)USER_MMAP_BASE;
    unsigned char *middle = base + 4096;
    unsigned char *last = base + 2 * 4096;

    CHECK(uvm_info(&before) == 0);

    CHECK(umap(base, 4096, UPROT_READ | UPROT_WRITE) == base);
    CHECK(umap(middle, 4096, UPROT_READ | UPROT_WRITE) == middle);
    CHECK(umap(last, 4096, UPROT_READ | UPROT_WRITE) == last);

    base[0] = 1;
    middle[0] = 2;
    last[0] = 3;

    CHECK(uvm_info(&after) == 0);
    CHECK(after.mmap_mappings == before.mmap_mappings + 3);

    CHECK(umunmap(middle, 4096) == 0);
    CHECK(uvm_info(&after) == 0);
    CHECK(after.mmap_mappings == before.mmap_mappings + 2);
    CHECK(umunmap(middle, 4096) != 0);
    CHECK(umunmap(base, 3 * 4096) != 0);

    CHECK(umap(middle, 4096, UPROT_READ | UPROT_WRITE) == middle);
    CHECK(middle[0] == 0);

    CHECK(base[0] == 1 && last[0] == 3);
    CHECK(umunmap(base, 4096) == 0);
    CHECK(umunmap(middle, 4096) == 0);
    CHECK(umunmap(last, 4096) == 0);

    CHECK(uvm_info(&after) == 0);
    CHECK(after.mmap_mappings == before.mmap_mappings);
    CHECK(after.mmap_pages == before.mmap_pages);
    CHECK(after.unmap_calls >= before.unmap_calls + 4);

    printf("UNMAPTEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
