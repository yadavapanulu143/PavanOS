#ifndef PAVANOS_PMM_H
#define PAVANOS_PMM_H

#include <bootinfo.h>
#include <memmap.h>
#include <physmap.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Physical memory manager.
 *
 * pmm_init() turns the normalised boot memory map into a bitmap of 4 KiB
 * pages, releases the usable regions and then reserves everything the kernel
 * must keep: the first MiB (BIOS, EBDA, VGA), the kernel image (which also
 * holds the boot page tables, the stacks and the bitmap itself) and the boot
 * information structure handed over by the loader.
 *
 * Every page handed out is zeroed, so a caller can never observe data that
 * belonged to the firmware or a previous owner.
 *
 * Returned addresses are physical addresses that are also valid kernel virtual
 * addresses, because the boot stub identity maps the first 4 GiB.
 */

#define PMM_PAGE_SIZE 4096u
#define PMM_MAX_PAGES (MEMMAP_MAX_PHYS / PMM_PAGE_SIZE)
#define PMM_MAX_RESERVED 16

enum {
    PMM_OK = 0,
    PMM_ENOMEM = -1,
    PMM_EINVAL = -2,
    PMM_ENOTREADY = -3,
    PMM_EBUSY = -4,
};

struct pmm_stats {
    uint64_t total_pages;
    uint64_t usable_pages;
    uint64_t used_pages;
    uint64_t free_pages;
    uint64_t largest_run;
    uint64_t usable_bytes;
    uint64_t reserved_bytes;
    uint64_t alloc_calls;
    uint64_t free_calls;
    uint64_t failed_allocs;
    uint64_t double_frees;
    uint32_t regions;
    bool from_mmap;
    bool truncated;
};

struct pmm_region {
    uint64_t base;
    uint64_t length;
    const char *name;
};

/* Take the memory map from the parsed boot information. */
int pmm_init(const struct boot_info *boot);

/* Allocate `count` contiguous zeroed pages (physical == identity virtual). */
void *pmm_alloc_pages(uint64_t count);
/* Allocate `count` pages at a physical address aligned to `align` bytes. */
void *pmm_alloc_pages_aligned(uint64_t count, uint64_t align);
/* Allocate one page whose address is below `limit` bytes. */
void *pmm_alloc_page_below(uint64_t limit);
void pmm_free_pages(void *address, uint64_t count);

bool pmm_is_usable(uint64_t phys);
uint64_t pmm_free_page_count(void);
uint64_t pmm_total_page_count(void);
void pmm_get_stats(struct pmm_stats *out);

/* Reserve a physical range for hardware the kernel knows about (MMIO, ACPI). */
int pmm_reserve(uint64_t phys, uint64_t length, const char *name);

const struct pmm_region *pmm_reserved_regions(uint32_t *count);
const char *pmm_status_string(int status);

#endif
