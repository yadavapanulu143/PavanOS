/*
 * User pointer range arithmetic (pure, host tested).
 */

#include <uptr.h>

bool uptr_range_ok(uint64_t ptr, uint64_t len)
{
    if (ptr >= UPTR_USER_LIMIT || len > UPTR_USER_LIMIT)
        return false;

    if (len == 0)
        return true;

    if (ptr + len < ptr)                 /* wrap */
        return false;

    return ptr + len <= UPTR_USER_LIMIT;
}

uint64_t uptr_first_page(uint64_t ptr)
{
    return ptr & ~0xFFFull;
}

uint64_t uptr_last_page(uint64_t ptr, uint64_t len)
{
    if (len == 0)
        return uptr_first_page(ptr);

    return (ptr + len - 1) & ~0xFFFull;
}
