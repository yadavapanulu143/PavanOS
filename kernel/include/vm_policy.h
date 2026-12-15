#ifndef PAVANOS_VM_POLICY_H
#define PAVANOS_VM_POLICY_H

#include <stdbool.h>
#include <stdint.h>

#include <user_abi.h>

/*
 * Pure user virtual-memory request policy.
 *
 * The architecture layer owns page tables; this module only answers the
 * questions that can be decided without touching memory: is the protection
 * combination legal, how many pages does a byte length need, and does a range
 * fit inside a fixed region without wrapping?
 */

#define VM_POLICY_PAGE_SIZE USER_HEAP_PAGE_SIZE

bool vm_prot_valid(uint32_t prot);
bool vm_page_aligned(uint64_t address);

/* Round a byte length up to pages.  Rejects zero, overflow and a page count
 * above max_pages. */
bool vm_pages_for(uint64_t length, uint64_t max_pages, uint64_t *pages);

/* True when [base, base + length) is inside [region_base, region_base +
 * region_size).  Zero length is rejected. */
bool vm_range_in(uint64_t base, uint64_t length, uint64_t region_base,
                 uint64_t region_size);

/* True when two non-empty ranges overlap. */
bool vm_ranges_overlap(uint64_t first_base, uint64_t first_length,
                       uint64_t second_base, uint64_t second_length);

#endif
