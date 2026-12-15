/* MAPTEST: exact fixed mappings, zero fill and overlap rejection. */

#include <uapp.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("MAPTEST: check failed at line %d\n", __LINE__);            \
        }                                                                      \
    } while (0)

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    struct user_vm_info before;
    struct user_vm_info after;
    unsigned char *first = (unsigned char *)(uintptr_t)USER_MMAP_BASE;
    unsigned char *second = first + 2 * 4096;

    CHECK(uvm_info(&before) == 0);

    CHECK(umap(first, 2 * 4096, UPROT_READ | UPROT_WRITE) == first);
    CHECK(first[0] == 0 && first[4095] == 0 && first[8191] == 0);

    first[0] = 0x11;
    first[8191] = 0x22;
    CHECK(first[0] == 0x11 && first[8191] == 0x22);

    CHECK(umap(first, 4096, UPROT_READ | UPROT_WRITE) == NULL);
    CHECK(umap(first + 4096, 4096, UPROT_READ | UPROT_WRITE) == NULL);
    CHECK(umap(first + 1, 4096, UPROT_READ | UPROT_WRITE) == NULL);
    CHECK(umap((void *)(uintptr_t)(USER_MMAP_BASE - 4096), 4096,
               UPROT_READ | UPROT_WRITE) == NULL);

    CHECK(umap(second, 4096, UPROT_READ | UPROT_WRITE) == second);
    CHECK(second[0] == 0);
    second[0] = 0x33;

    CHECK(uvm_info(&after) == 0);
    CHECK(after.mmap_mappings == before.mmap_mappings + 2);
    CHECK(after.mmap_pages >= before.mmap_pages + 3);

    CHECK(umunmap(first, 2 * 4096) == 0);
    CHECK(umunmap(second, 4096) == 0);

    CHECK(uvm_info(&after) == 0);
    CHECK(after.mmap_mappings == before.mmap_mappings);
    CHECK(after.mmap_pages == before.mmap_pages);

    printf("MAPTEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
