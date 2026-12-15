/* Pure validation for user virtual-memory requests (host tested). */

#include <vm_policy.h>

#include <stddef.h>

bool vm_prot_valid(uint32_t prot)
{
    uint32_t known = USER_PROT_READ | USER_PROT_WRITE | USER_PROT_EXEC;

    if ((prot & ~known) != 0)
        return false;

    if ((prot & USER_PROT_READ) == 0)
        return false;

    /* NX is the default: never create a writable executable mapping. */
    if ((prot & USER_PROT_WRITE) != 0 && (prot & USER_PROT_EXEC) != 0)
        return false;

    return true;
}

bool vm_page_aligned(uint64_t address)
{
    return (address % VM_POLICY_PAGE_SIZE) == 0;
}

bool vm_pages_for(uint64_t length, uint64_t max_pages, uint64_t *pages)
{
    if (length == 0 || pages == NULL || max_pages == 0)
        return false;

    if (length > UINT64_MAX - (VM_POLICY_PAGE_SIZE - 1u))
        return false;

    uint64_t count = (length + VM_POLICY_PAGE_SIZE - 1u) / VM_POLICY_PAGE_SIZE;

    if (count == 0 || count > max_pages)
        return false;

    *pages = count;
    return true;
}

bool vm_range_in(uint64_t base, uint64_t length, uint64_t region_base,
                 uint64_t region_size)
{
    if (length == 0 || region_size == 0 || base < region_base)
        return false;

    uint64_t offset = base - region_base;

    return offset <= region_size && length <= region_size - offset;
}

bool vm_ranges_overlap(uint64_t first_base, uint64_t first_length,
                       uint64_t second_base, uint64_t second_length)
{
    if (first_length == 0 || second_length == 0)
        return false;

    if (first_base > UINT64_MAX - first_length ||
        second_base > UINT64_MAX - second_length)
        return true;

    return first_base < second_base + second_length &&
           second_base < first_base + first_length;
}
