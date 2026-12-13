/*
 * Host tests: user pointer range validation (kernel/lib/uptr.c).
 *
 * The kernel must never trust an address that came from ring 3.  These checks
 * cover the arithmetic half: canonical lower half, no wrap, no escape.
 */

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include <uptr.h>

static int failures;
static int checks;

#define CHECK(cond) do { \
        checks++; \
        if (!(cond)) { \
            failures++; \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

int main(void)
{
    /* Ordinary user addresses are accepted. */
    CHECK(uptr_range_ok(0x0000008000000000ull, 1));
    CHECK(uptr_range_ok(0x0000008000000000ull, 4096));
    CHECK(uptr_range_ok(0x00000080000FFFFFull, 1));

    /* Zero length is fine, even at the top of the range. */
    CHECK(uptr_range_ok(0x0000008000000000ull, 0));
    CHECK(uptr_range_ok(UPTR_USER_LIMIT - 1, 0));

    /* Kernel half addresses are refused.  A low physical address such as
     * 0x100000 is canonical, so it passes here and is rejected later by the
     * page table walk in uspace_user_range(). */
    CHECK(uptr_range_ok(0x00100000ull, 8));
    CHECK(!uptr_range_ok(0xFFFF800000000000ull, 8));
    CHECK(!uptr_range_ok(0xFFFFFFFFFFFFFFFFull, 1));

    /* The canonical boundary itself belongs to the kernel half. */
    CHECK(!uptr_range_ok(UPTR_USER_LIMIT, 1));
    CHECK(uptr_range_ok(UPTR_USER_LIMIT - 1, 1));
    CHECK(!uptr_range_ok(UPTR_USER_LIMIT - 1, 2));

    /* Wrap-around is refused. */
    CHECK(!uptr_range_ok(0xFFFFFFFFFFFFFFFFull, 2));
    CHECK(!uptr_range_ok(0x0000008000000000ull, UINT64_MAX));

    /* Oversized lengths are refused even with a small pointer. */
    CHECK(!uptr_range_ok(0, UPTR_USER_LIMIT + 1));

    /* Page helpers. */
    CHECK(uptr_first_page(0x0000008000000FFFull) == 0x0000008000000000ull);
    CHECK(uptr_first_page(0x0000008000000000ull) == 0x0000008000000000ull);
    CHECK(uptr_last_page(0x0000008000000000ull, 1) == 0x0000008000000000ull);
    CHECK(uptr_last_page(0x0000008000000000ull, 4096) == 0x0000008000000000ull);
    CHECK(uptr_last_page(0x0000008000000001ull, 4096) ==
          0x0000008000001000ull);
    CHECK(uptr_last_page(0x0000008000000000ull, 0) == 0x0000008000000000ull);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
