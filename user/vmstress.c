/* VMSTRESS: repeated map/fill/unmap cycles must return to the baseline. */

#include <uapp.h>

#define ROUNDS 100
#define SLOTS  8

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("VMSTRESS: check failed at line %d\n", __LINE__);           \
        }                                                                      \
    } while (0)

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    struct user_vm_info before;
    struct user_vm_info after;

    CHECK(uvm_info(&before) == 0);

    for (int round = 0; round < ROUNDS; round++) {
        void *blocks[SLOTS];
        size_t lengths[SLOTS];

        for (int i = 0; i < SLOTS; i++) {
            lengths[i] = (size_t)((i % 4) + 1) * 4096;
            blocks[i] = umap(NULL, lengths[i], UPROT_READ | UPROT_WRITE);

            if (blocks[i] == NULL) {
                failures++;
                printf("VMSTRESS: allocation failed in round %d slot %d\n",
                       round, i);
                continue;
            }

            unsigned char *bytes = blocks[i];

            for (size_t j = 0; j < lengths[i]; j += 4096)
                bytes[j] = (unsigned char)(round + i);
        }

        for (int i = 0; i < SLOTS; i++) {
            if (blocks[i] == NULL)
                continue;

            unsigned char *bytes = blocks[i];

            for (size_t j = 0; j < lengths[i]; j += 4096)
                CHECK(bytes[j] == (unsigned char)(round + i));

            CHECK(umunmap(blocks[i], lengths[i]) == 0);
        }
    }

    CHECK(uvm_info(&after) == 0);
    CHECK(after.mmap_pages == before.mmap_pages);
    CHECK(after.mmap_mappings == before.mmap_mappings);
    CHECK(after.mmap_free_bytes == before.mmap_free_bytes);

    printf("VMSTRESS: %d rounds, %d mappings, %d checks, %d failed\n",
           ROUNDS, ROUNDS * SLOTS, checks, failures);
    return failures != 0;
}
