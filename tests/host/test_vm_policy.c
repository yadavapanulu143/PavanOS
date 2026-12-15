/* Host tests for pure user VM request policy (kernel/lib/vm_policy.c). */

#include <vm_policy.h>

#include <stdio.h>

static int checks;
static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

int main(void)
{
    CHECK(vm_prot_valid(USER_PROT_READ));
    CHECK(vm_prot_valid(USER_PROT_READ | USER_PROT_WRITE));
    CHECK(vm_prot_valid(USER_PROT_READ | USER_PROT_EXEC));
    CHECK(!vm_prot_valid(0));
    CHECK(!vm_prot_valid(USER_PROT_WRITE));
    CHECK(!vm_prot_valid(USER_PROT_EXEC));
    CHECK(!vm_prot_valid(USER_PROT_WRITE | USER_PROT_EXEC));
    CHECK(!vm_prot_valid(USER_PROT_READ | USER_PROT_WRITE |
                         USER_PROT_EXEC));
    CHECK(!vm_prot_valid(0x80000000u));

    CHECK(vm_page_aligned(0));
    CHECK(vm_page_aligned(4096));
    CHECK(vm_page_aligned(0x8000000000ull));
    CHECK(!vm_page_aligned(1));
    CHECK(!vm_page_aligned(4095));

    uint64_t pages = 0;

    CHECK(vm_pages_for(1, 16, &pages) && pages == 1);
    CHECK(vm_pages_for(4096, 16, &pages) && pages == 1);
    CHECK(vm_pages_for(4097, 16, &pages) && pages == 2);
    CHECK(vm_pages_for(16 * 4096, 16, &pages) && pages == 16);
    CHECK(!vm_pages_for(0, 16, &pages));
    CHECK(!vm_pages_for(17 * 4096, 16, &pages));
    CHECK(!vm_pages_for(UINT64_MAX, 16, &pages));
    CHECK(!vm_pages_for(4096, 0, &pages));
    CHECK(!vm_pages_for(4096, 16, NULL));

    const uint64_t base = 0x8000000000ull;
    const uint64_t size = 0x100000ull;

    CHECK(vm_range_in(base, 4096, base, size));
    CHECK(vm_range_in(base + size - 4096, 4096, base, size));
    CHECK(!vm_range_in(base, 0, base, size));
    CHECK(!vm_range_in(base - 4096, 4096, base, size));
    CHECK(!vm_range_in(base, size + 1, base, size));
    CHECK(!vm_range_in(base + size, 4096, base, size));
    CHECK(!vm_range_in(base, 4096, base, 0));

    CHECK(!vm_ranges_overlap(base, 4096, base + 4096, 4096));
    CHECK(vm_ranges_overlap(base, 4096, base + 4095, 4096));
    CHECK(vm_ranges_overlap(base, 8192, base + 4096, 4096));
    CHECK(!vm_ranges_overlap(base, 0, base, 4096));
    CHECK(vm_ranges_overlap(UINT64_MAX - 10, 20, 0, 4096));

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
