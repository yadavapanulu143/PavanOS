#ifndef PAVANOS_VMM_H
#define PAVANOS_VMM_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Virtual memory manager.
 *
 * The boot stub installs two 2 MiB-page mappings before kmain runs:
 *
 *   PML4[0]     identity map of the first 4 GiB
 *   PML4[256]   direct map of the same 4 GiB at 0xFFFF800000000000
 *
 * The VMM never edits those entries. All dynamic mappings live in four
 * dedicated windows, each with its own PML4 slot and its own policy:
 *
 *   heap  0xFFFFA00000000000  256 MiB  map only (heap pages are never released)
 *   dma   0xFFFFB00000000000  128 MiB  map + unmap, cache disabled
 *   mmio  0xFFFFC00000000000  256 MiB  map + unmap, cache disabled
 *   test  0xFFFFD00000000000  128 MiB  map + unmap + demand paging
 *
 * vmm_map()/vmm_unmap() reject any address outside those windows, so a bug in
 * a driver cannot unmap the kernel, the direct map or the boot page tables.
 */

#define VMM_PAGE_SIZE 4096u
#define VMM_ADDR_MASK 0x000FFFFFFFFFF000ull

#define VMM_DIRECT_MAP_BASE 0xFFFF800000000000ull
#define VMM_HEAP_WINDOW_BASE 0xFFFFA00000000000ull
#define VMM_DMA_WINDOW_BASE  0xFFFFB00000000000ull
#define VMM_MMIO_WINDOW_BASE 0xFFFFC00000000000ull
#define VMM_TEST_WINDOW_BASE 0xFFFFD00000000000ull

#define VMM_HEAP_WINDOW_SIZE (256ull * 1024 * 1024)
#define VMM_DMA_WINDOW_SIZE  (128ull * 1024 * 1024)
#define VMM_MMIO_WINDOW_SIZE (256ull * 1024 * 1024)
#define VMM_TEST_WINDOW_SIZE (128ull * 1024 * 1024)

#define VMM_MAX_WINDOWS 4
#define VMM_MAX_PROTECTED 8
#define VMM_MAX_LAZY 8

/* Page table entry bits. */
#define VMM_PRESENT  0x001ull
#define VMM_WRITE    0x002ull
#define VMM_USER     0x004ull
#define VMM_PWT      0x008ull
#define VMM_PCD      0x010ull
#define VMM_ACCESSED 0x020ull
#define VMM_DIRTY    0x040ull
#define VMM_LARGE    0x080ull
#define VMM_GLOBAL   0x100ull
#define VMM_NX       (1ull << 63)

/* Window capabilities. */
#define VMM_CAP_MAP   0x1u
#define VMM_CAP_UNMAP 0x2u
#define VMM_CAP_LAZY  0x4u

enum {
    VMM_OK = 0,
    VMM_EINVAL = -1,
    VMM_ENOMEM = -2,
    VMM_EPERM = -3,         /* outside every window or inside a protected range */
    VMM_ENOTMAPPED = -4,
    VMM_EEXIST = -5,
    VMM_ENOTREADY = -6,
};

struct vmm_space {
    uint64_t pml4_phys;
    uint64_t *pml4;
};

struct vmm_stats {
    uint64_t mapped_pages;
    uint64_t table_pages;
    uint64_t maps;
    uint64_t unmaps;
    uint64_t protects;
    uint64_t refused;
    uint64_t faults_resolved;
    uint64_t lazy_pages;
    uint32_t windows;
    uint32_t lazy_regions;
    bool nx;
};

struct vmm_window_info {
    const char *name;
    uint64_t base;
    uint64_t size;
    uint64_t free_bytes;
    uint64_t mapped_pages;
    uint32_t caps;
};

struct vmm_protected_range {
    uint64_t base;
    uint64_t length;
    const char *name;
};

/* Install the windows and protect the boot mappings. Call after pmm_init(). */
int vmm_init(void);

struct vmm_space *vmm_kernel_space(void);

int vmm_map(struct vmm_space *space, uint64_t virt, uint64_t phys, uint64_t flags);
int vmm_unmap(struct vmm_space *space, uint64_t virt);
int vmm_map_range(struct vmm_space *space, uint64_t virt, uint64_t phys,
                  uint64_t pages, uint64_t flags);
int vmm_unmap_range(struct vmm_space *space, uint64_t virt, uint64_t pages);
int vmm_translate(struct vmm_space *space, uint64_t virt, uint64_t *phys);
bool vmm_is_mapped(struct vmm_space *space, uint64_t virt);

/* Change the leaf protection of an already mapped kernel-window range.
 * User mappings use uspace_protect_pages() instead. */
int vmm_protect_range(struct vmm_space *space, uint64_t virt, uint64_t pages,
                      uint64_t flags);

/* Find a free range in a named window without consuming it. */
int vmm_find_free_region(const char *window, uint64_t size, uint64_t align,
                         uint64_t *virt);

/* Create the PML4 slot of every window so it exists before any process
 * copies the kernel half of the address space. */
int vmm_reserve_windows(void);

/* Reserve a page aligned virtual range from a window. */
int vmm_window_alloc(const char *window, uint64_t size, uint64_t *virt);
int vmm_window_free(const char *window, uint64_t virt, uint64_t size);

/* Map device registers (uncached) and return the virtual address. */
int vmm_map_mmio(uint64_t phys, uint64_t size, void **virt);
int vmm_unmap_area(uint64_t virt, uint64_t size);

/* Reserve pages in the test window that are only backed on first touch. */
int vmm_lazy_alloc(uint64_t pages, uint64_t *virt);

/* Release a lazily backed range: unmap and free every page it owns. */
int vmm_lazy_release(uint64_t base);

/* Page fault hook: returns true when the fault was resolved. */
bool vmm_handle_page_fault(uint64_t address, uint64_t error_code);

/* Protect a range from vmm_map()/vmm_unmap(). */
int vmm_protect(uint64_t base, uint64_t length, const char *name);

void vmm_get_stats(struct vmm_stats *out);
uint32_t vmm_window_count(void);
bool vmm_window_info_at(uint32_t index, struct vmm_window_info *out);
const struct vmm_protected_range *vmm_protected_ranges(uint32_t *count);
const char *vmm_status_string(int status);

static inline void *phys_to_virt(uint64_t phys)
{
    return (void *)(uintptr_t)(phys + VMM_DIRECT_MAP_BASE);
}

static inline uint64_t virt_to_phys_direct(const void *virt)
{
    return (uint64_t)(uintptr_t)virt - VMM_DIRECT_MAP_BASE;
}

#endif
