/* VMTEST: map, protect and release anonymous pages through the public API. */

#include <uapp.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("VMTEST: check failed at line %d\n", __LINE__);             \
        }                                                                      \
    } while (0)

static int all_zero(const unsigned char *block, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        if (block[i] != 0)
            return 0;
    }

    return 1;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    struct user_vm_info before;
    struct user_vm_info after;

    CHECK(uvm_info(&before) == 0);
    CHECK(before.page_size == 4096);
    CHECK(before.mmap_base == USER_MMAP_BASE);

    const size_t length = 3 * 4096;
    unsigned char *block = umap(NULL, length, UPROT_READ | UPROT_WRITE);

    CHECK(block != NULL);
    if (block == NULL) {
        printf("VMTEST: %d checks, %d failed\n", checks, failures);
        return 1;
    }

    CHECK(((unsigned long)(uintptr_t)block % 4096) == 0);
    CHECK(all_zero(block, length));

    for (size_t i = 0; i < length; i++)
        block[i] = (unsigned char)(i * 7u + 3u);

    CHECK(block[0] == 3 && block[4096] == 3 && block[length - 1] ==
          (unsigned char)((length - 1) * 7u + 3u));

    CHECK(uvm_info(&after) == 0);
    CHECK(after.mmap_pages >= before.mmap_pages + 3);
    CHECK(after.mmap_mappings == before.mmap_mappings + 1);
    CHECK(after.user_pages >= before.user_pages + 3);

    CHECK(uprotect(block, length, UPROT_READ) == 0);
    CHECK(uprotect(block, length, UPROT_READ | UPROT_WRITE) == 0);
    CHECK(block[0] == 3 && block[4096] == 3);

    CHECK(umap(NULL, 0, UPROT_READ | UPROT_WRITE) == NULL);
    CHECK(umap(NULL, 4096, UPROT_WRITE) == NULL);
    CHECK(umap(NULL, 4096, UPROT_READ | UPROT_WRITE | UPROT_EXEC) == NULL);
    CHECK(umap((void *)(uintptr_t)0x1000, 4096, UPROT_READ) == NULL);
    CHECK(umunmap(block, length) == 0);
    CHECK(umunmap(block, 4096) != 0);
    CHECK(uprotect(block, 4096, UPROT_READ) != 0);

    CHECK(uvm_info(&after) == 0);
    CHECK(after.mmap_pages == before.mmap_pages);
    CHECK(after.mmap_mappings == before.mmap_mappings);
    CHECK(after.unmap_calls == before.unmap_calls + 1);
    CHECK(after.protect_calls == before.protect_calls + 2);

    printf("VMTEST: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
