#include <vmm.h>

#include <kstring.h>
#include <pmm.h>
#include <stddef.h>
#include <vrange.h>

#define PML4_INDEX(virt) (((virt) >> 39) & 0x1FF)
#define PDPT_INDEX(virt) (((virt) >> 30) & 0x1FF)
#define PD_INDEX(virt)   (((virt) >> 21) & 0x1FF)
#define PT_INDEX(virt)   (((virt) >> 12) & 0x1FF)

struct vmm_window {
    const char *name;
    uint64_t base;
    uint64_t size;
    uint32_t caps;
    struct vrange ranges;
    uint64_t mapped_pages;
};

struct vmm_lazy_region {
    uint64_t base;
    uint64_t pages;
    uint64_t mapped;
    bool used;
};

static struct vmm_window windows[VMM_MAX_WINDOWS];
static uint32_t window_count;
static struct vmm_lazy_region lazy_regions[VMM_MAX_LAZY];
static struct vmm_protected_range protected_ranges[VMM_MAX_PROTECTED];
static uint32_t protected_count;
static struct vmm_space kernel_space;
static struct vmm_stats stats;
static bool vmm_ready;

extern char __kernel_start[];
extern char __kernel_end[];

static inline void invlpg(uint64_t virt)
{
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}

static uint64_t read_cr3(void)
{
    uint64_t value;
    __asm__ volatile("mov %%cr3, %0" : "=r"(value));
    return value;
}

static void enable_nx(void)
{
    const uint32_t msr_efer = 0xC0000080;
    uint32_t low, high;

    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(msr_efer));

    if ((low & (1u << 11)) == 0) {
        low |= (1u << 11);
        __asm__ volatile("wrmsr" : : "a"(low), "d"(high), "c"(msr_efer));
    }

    stats.nx = true;
}

static void window_add(const char *name, uint64_t base, uint64_t size, uint32_t caps)
{
    if (window_count >= VMM_MAX_WINDOWS)
        return;

    struct vmm_window *window = &windows[window_count++];

    window->name = name;
    window->base = base;
    window->size = size;
    window->caps = caps;
    window->mapped_pages = 0;
    vrange_init(&window->ranges, base, size);
}

int vmm_protect(uint64_t base, uint64_t length, const char *name)
{
    if (length == 0 || protected_count >= VMM_MAX_PROTECTED)
        return VMM_EINVAL;

    protected_ranges[protected_count].base = base;
    protected_ranges[protected_count].length = length;
    protected_ranges[protected_count].name = name;
    protected_count++;
    return VMM_OK;
}

static bool is_protected(uint64_t base, uint64_t size)
{
    for (uint32_t i = 0; i < protected_count; i++) {
        const struct vmm_protected_range *range = &protected_ranges[i];

        if (base < range->base + range->length && range->base < base + size)
            return true;
    }

    return false;
}

static struct vmm_window *window_for(uint64_t base, uint64_t size, uint32_t caps)
{
    if (size == 0 || base + size < base)
        return NULL;

    for (uint32_t i = 0; i < window_count; i++) {
        struct vmm_window *window = &windows[i];

        if ((window->caps & caps) != caps)
            continue;

        if (base >= window->base && size <= window->size &&
            base - window->base <= window->size - size)
            return window;
    }

    return NULL;
}

static uint64_t *table_entry(uint64_t *table, uint64_t index, bool create,
                             bool *failed);

int vmm_init(void)
{
    kernel_space.pml4_phys = read_cr3() & VMM_ADDR_MASK;
    kernel_space.pml4 = (uint64_t *)phys_to_virt(kernel_space.pml4_phys);

    if ((kernel_space.pml4[0] & VMM_PRESENT) == 0 ||
        (kernel_space.pml4[256] & VMM_PRESENT) == 0)
        return VMM_ENOTREADY;

    enable_nx();

    window_add("heap", VMM_HEAP_WINDOW_BASE, VMM_HEAP_WINDOW_SIZE, VMM_CAP_MAP);
    window_add("dma", VMM_DMA_WINDOW_BASE, VMM_DMA_WINDOW_SIZE,
               VMM_CAP_MAP | VMM_CAP_UNMAP);
    window_add("mmio", VMM_MMIO_WINDOW_BASE, VMM_MMIO_WINDOW_SIZE,
               VMM_CAP_MAP | VMM_CAP_UNMAP);
    window_add("test", VMM_TEST_WINDOW_BASE, VMM_TEST_WINDOW_SIZE,
               VMM_CAP_MAP | VMM_CAP_UNMAP | VMM_CAP_LAZY);

    vmm_protect(0, 0x100000, "low memory");
    vmm_protect((uint64_t)(uintptr_t)__kernel_start,
                (uint64_t)(uintptr_t)__kernel_end -
                    (uint64_t)(uintptr_t)__kernel_start,
                "kernel image");
    vmm_protect(VMM_DIRECT_MAP_BASE, 4ull * 1024 * 1024 * 1024, "direct map");
    vmm_protect(0, 4ull * 1024 * 1024 * 1024, "identity map");

    stats.windows = window_count;
    vmm_ready = true;

    /* Each window gets its PML4 -> PDPT entry now, so a user address space
     * created later inherits it by copying the kernel PML4. */
    return vmm_reserve_windows();
}

int vmm_reserve_windows(void)
{
    if (!vmm_ready)
        return VMM_ENOTREADY;

    for (uint32_t i = 0; i < window_count; i++) {
        bool failed = false;

        if (table_entry(kernel_space.pml4, PML4_INDEX(windows[i].base), true,
                        &failed) == NULL)
            return VMM_ENOMEM;
    }

    return VMM_OK;
}

struct vmm_space *vmm_kernel_space(void)
{
    return &kernel_space;
}

static uint64_t *table_entry(uint64_t *table, uint64_t index, bool create,
                             bool *failed)
{
    uint64_t entry = table[index];

    if ((entry & VMM_PRESENT) == 0) {
        if (!create)
            return NULL;

        void *page = pmm_alloc_pages(1);

        if (page == NULL) {
            *failed = true;
            return NULL;
        }

        table[index] = (uint64_t)(uintptr_t)page | VMM_PRESENT | VMM_WRITE;
        stats.table_pages++;
        entry = table[index];
    } else if ((entry & VMM_LARGE) != 0) {
        *failed = true;
        return NULL;
    }

    return (uint64_t *)phys_to_virt(entry & VMM_ADDR_MASK);
}

static uint64_t *pte_for(struct vmm_space *space, uint64_t virt, bool create,
                         bool *failed)
{
    *failed = false;

    uint64_t *pdpt = table_entry(space->pml4, PML4_INDEX(virt), create, failed);

    if (pdpt == NULL)
        return NULL;

    uint64_t *pd = table_entry(pdpt, PDPT_INDEX(virt), create, failed);

    if (pd == NULL)
        return NULL;

    uint64_t *pt = table_entry(pd, PD_INDEX(virt), create, failed);

    if (pt == NULL)
        return NULL;

    return &pt[PT_INDEX(virt)];
}

static int check_request(uint64_t virt, uint32_t caps)
{
    if (!vmm_ready)
        return VMM_ENOTREADY;

    if ((virt % VMM_PAGE_SIZE) != 0)
        return VMM_EINVAL;

    if (is_protected(virt, VMM_PAGE_SIZE))
        return VMM_EPERM;

    if (window_for(virt, VMM_PAGE_SIZE, caps) == NULL)
        return VMM_EPERM;

    return VMM_OK;
}

int vmm_map(struct vmm_space *space, uint64_t virt, uint64_t phys, uint64_t flags)
{
    if (space == NULL)
        return VMM_EINVAL;

    /* Kernel windows are supervisor-only; W^X is enforced for user pages. */
    if ((flags & VMM_USER) != 0 ||
        (flags & ~(VMM_PRESENT | VMM_WRITE | VMM_USER | VMM_PWT |
                   VMM_PCD | VMM_GLOBAL | VMM_NX)) != 0) {
        stats.refused++;
        return VMM_EINVAL;
    }

    int rc = check_request(virt, VMM_CAP_MAP);

    if (rc != VMM_OK) {
        stats.refused++;
        return rc;
    }

    if ((phys % VMM_PAGE_SIZE) != 0) {
        stats.refused++;
        return VMM_EINVAL;
    }

    bool failed = false;
    uint64_t *pte = pte_for(space, virt, true, &failed);

    if (pte == NULL) {
        stats.refused++;
        return failed ? VMM_ENOMEM : VMM_EINVAL;
    }

    if ((*pte & VMM_PRESENT) != 0)
        return VMM_EEXIST;

    *pte = (phys & VMM_ADDR_MASK) | (flags & ~VMM_ADDR_MASK) | VMM_PRESENT;
    invlpg(virt);

    struct vmm_window *window = window_for(virt, VMM_PAGE_SIZE, VMM_CAP_MAP);

    if (window != NULL)
        window->mapped_pages++;

    stats.mapped_pages++;
    stats.maps++;
    return VMM_OK;
}

int vmm_unmap(struct vmm_space *space, uint64_t virt)
{
    if (space == NULL)
        return VMM_EINVAL;

    int rc = check_request(virt, VMM_CAP_UNMAP);

    if (rc != VMM_OK) {
        stats.refused++;
        return rc;
    }

    bool failed = false;
    uint64_t *pte = pte_for(space, virt, false, &failed);

    if (pte == NULL || (*pte & VMM_PRESENT) == 0)
        return VMM_ENOTMAPPED;

    *pte = 0;
    invlpg(virt);

    struct vmm_window *window = window_for(virt, VMM_PAGE_SIZE, VMM_CAP_MAP);

    if (window != NULL && window->mapped_pages > 0)
        window->mapped_pages--;

    if (stats.mapped_pages > 0)
        stats.mapped_pages--;

    stats.unmaps++;
    return VMM_OK;
}

int vmm_map_range(struct vmm_space *space, uint64_t virt, uint64_t phys,
                  uint64_t pages, uint64_t flags)
{
    if (pages == 0 || pages > (UINT64_MAX / VMM_PAGE_SIZE))
        return VMM_EINVAL;

    if (virt > UINT64_MAX - pages * VMM_PAGE_SIZE ||
        phys > UINT64_MAX - pages * VMM_PAGE_SIZE)
        return VMM_EINVAL;

    for (uint64_t i = 0; i < pages; i++) {
        int rc = vmm_map(space, virt + i * VMM_PAGE_SIZE,
                         phys + i * VMM_PAGE_SIZE, flags);

        if (rc != VMM_OK) {
            for (uint64_t j = 0; j < i; j++)
                (void)vmm_unmap(space, virt + j * VMM_PAGE_SIZE);
            return rc;
        }
    }

    return VMM_OK;
}

int vmm_unmap_range(struct vmm_space *space, uint64_t virt, uint64_t pages)
{
    if (pages == 0 || pages > (UINT64_MAX / VMM_PAGE_SIZE) ||
        virt > UINT64_MAX - pages * VMM_PAGE_SIZE)
        return VMM_EINVAL;

    for (uint64_t i = 0; i < pages; i++) {
        if (!vmm_is_mapped(space, virt + i * VMM_PAGE_SIZE))
            return VMM_ENOTMAPPED;
    }

    for (uint64_t i = 0; i < pages; i++)
        (void)vmm_unmap(space, virt + i * VMM_PAGE_SIZE);

    return VMM_OK;
}

int vmm_protect_range(struct vmm_space *space, uint64_t virt, uint64_t pages,
                      uint64_t flags)
{
    if (space == NULL || pages == 0 || pages > (UINT64_MAX / VMM_PAGE_SIZE) ||
        virt > UINT64_MAX - pages * VMM_PAGE_SIZE)
        return VMM_EINVAL;

    if ((flags & VMM_USER) != 0 ||
        (flags & ~(VMM_PRESENT | VMM_WRITE | VMM_USER | VMM_PWT |
                   VMM_PCD | VMM_GLOBAL | VMM_NX)) != 0)
        return VMM_EINVAL;

    for (uint64_t i = 0; i < pages; i++) {
        uint64_t address = virt + i * VMM_PAGE_SIZE;

        int rc = check_request(address, VMM_CAP_MAP);

        if (rc != VMM_OK) {
            stats.refused++;
            return rc;
        }

        bool failed = false;
        uint64_t *pte = pte_for(space, address, false, &failed);

        if (pte == NULL || (*pte & VMM_PRESENT) == 0)
            return VMM_ENOTMAPPED;
    }

    for (uint64_t i = 0; i < pages; i++) {
        uint64_t address = virt + i * VMM_PAGE_SIZE;
        bool failed = false;
        uint64_t *pte = pte_for(space, address, false, &failed);

        if (pte == NULL || (*pte & VMM_PRESENT) == 0)
            return VMM_ENOTMAPPED;

        *pte = (*pte & VMM_ADDR_MASK) | VMM_PRESENT |
               (flags & ~VMM_ADDR_MASK);
        invlpg(address);
    }

    stats.protects++;
    return VMM_OK;
}

int vmm_find_free_region(const char *window_name, uint64_t size, uint64_t align,
                         uint64_t *virt)
{
    if (!vmm_ready || window_name == NULL || virt == NULL || size == 0 ||
        align == 0 || (align & (align - 1u)) != 0)
        return VMM_EINVAL;

    for (uint32_t i = 0; i < window_count; i++) {
        if (strcmp(window_name, windows[i].name) != 0)
            continue;

        int rc = vrange_find(&windows[i].ranges, size, align, virt);

        return rc == VRANGE_OK ? VMM_OK
                               : (rc == VRANGE_EINVAL ? VMM_EINVAL
                                                      : VMM_ENOMEM);
    }

    return VMM_EINVAL;
}

int vmm_translate(struct vmm_space *space, uint64_t virt, uint64_t *phys)
{
    if (space == NULL || phys == NULL)
        return VMM_EINVAL;

    uint64_t *table = space->pml4;
    uint64_t entry = table[PML4_INDEX(virt)];

    if ((entry & VMM_PRESENT) == 0)
        return VMM_ENOTMAPPED;

    table = (uint64_t *)phys_to_virt(entry & VMM_ADDR_MASK);
    entry = table[PDPT_INDEX(virt)];

    if ((entry & VMM_PRESENT) == 0)
        return VMM_ENOTMAPPED;

    if ((entry & VMM_LARGE) != 0) {
        *phys = (entry & 0x000FFFFFC0000000ull) + (virt & 0x3FFFFFFFull);
        return VMM_OK;
    }

    table = (uint64_t *)phys_to_virt(entry & VMM_ADDR_MASK);
    entry = table[PD_INDEX(virt)];

    if ((entry & VMM_PRESENT) == 0)
        return VMM_ENOTMAPPED;

    if ((entry & VMM_LARGE) != 0) {
        *phys = (entry & 0x000FFFFFFFE00000ull) + (virt & 0x1FFFFFull);
        return VMM_OK;
    }

    table = (uint64_t *)phys_to_virt(entry & VMM_ADDR_MASK);
    entry = table[PT_INDEX(virt)];

    if ((entry & VMM_PRESENT) == 0)
        return VMM_ENOTMAPPED;

    *phys = (entry & VMM_ADDR_MASK) + (virt & 0xFFFull);
    return VMM_OK;
}

bool vmm_is_mapped(struct vmm_space *space, uint64_t virt)
{
    uint64_t phys;

    return vmm_translate(space, virt, &phys) == VMM_OK;
}

int vmm_window_alloc(const char *window_name, uint64_t size, uint64_t *virt)
{
    if (!vmm_ready || window_name == NULL || virt == NULL || size == 0)
        return VMM_EINVAL;

    uint64_t rounded = (size + VMM_PAGE_SIZE - 1) & ~(uint64_t)(VMM_PAGE_SIZE - 1);

    if (rounded < size)
        return VMM_EINVAL;

    for (uint32_t i = 0; i < window_count; i++) {
        if (strcmp(window_name, windows[i].name) != 0)
            continue;

        int rc = vrange_alloc(&windows[i].ranges, rounded, VMM_PAGE_SIZE, virt);

        return rc == VRANGE_OK ? VMM_OK : VMM_ENOMEM;
    }

    return VMM_EINVAL;
}

int vmm_window_free(const char *window_name, uint64_t virt, uint64_t size)
{
    if (!vmm_ready || window_name == NULL)
        return VMM_EINVAL;

    for (uint32_t i = 0; i < window_count; i++) {
        if (strcmp(window_name, windows[i].name) != 0)
            continue;

        return vrange_free(&windows[i].ranges, virt, size) == VRANGE_OK
                   ? VMM_OK
                   : VMM_EINVAL;
    }

    return VMM_EINVAL;
}

int vmm_map_mmio(uint64_t phys, uint64_t size, void **virt)
{
    if (virt == NULL || size == 0 || size > UINT64_MAX - (VMM_PAGE_SIZE - 1))
        return VMM_EINVAL;

    uint64_t pages = (size + VMM_PAGE_SIZE - 1) / VMM_PAGE_SIZE;
    uint64_t base;

    int rc = vmm_window_alloc("mmio", pages * VMM_PAGE_SIZE, &base);

    if (rc != VMM_OK)
        return rc;

    rc = vmm_map_range(&kernel_space, base, phys & ~(uint64_t)(VMM_PAGE_SIZE - 1),
                       pages, VMM_WRITE | VMM_PCD | VMM_PWT | VMM_NX);

    if (rc != VMM_OK) {
        (void)vmm_window_free("mmio", base, pages * VMM_PAGE_SIZE);
        return rc;
    }

    *virt = (void *)(uintptr_t)(base + (phys & (VMM_PAGE_SIZE - 1)));
    return VMM_OK;
}

int vmm_unmap_area(uint64_t virt, uint64_t size)
{
    if (size == 0 || size > UINT64_MAX - (VMM_PAGE_SIZE - 1))
        return VMM_EINVAL;

    virt &= ~(uint64_t)(VMM_PAGE_SIZE - 1);

    uint64_t pages = (size + VMM_PAGE_SIZE - 1) / VMM_PAGE_SIZE;

    int rc = vmm_unmap_range(&kernel_space, virt, pages);

    if (rc != VMM_OK)
        return rc;

    for (uint32_t i = 0; i < window_count; i++) {
        if (vrange_contains(&windows[i].ranges, virt, pages * VMM_PAGE_SIZE))
            return vmm_window_free(windows[i].name, virt, pages * VMM_PAGE_SIZE);
    }

    return VMM_OK;
}

int vmm_lazy_alloc(uint64_t pages, uint64_t *virt)
{
    if (pages == 0 || virt == NULL || pages > UINT64_MAX / VMM_PAGE_SIZE)
        return VMM_EINVAL;

    uint32_t slot = VMM_MAX_LAZY;

    for (uint32_t i = 0; i < VMM_MAX_LAZY; i++) {
        if (!lazy_regions[i].used) {
            slot = i;
            break;
        }
    }

    if (slot == VMM_MAX_LAZY)
        return VMM_ENOMEM;

    uint64_t base;

    int rc = vmm_window_alloc("test", pages * VMM_PAGE_SIZE, &base);

    if (rc != VMM_OK)
        return rc;

    lazy_regions[slot].base = base;
    lazy_regions[slot].pages = pages;
    lazy_regions[slot].mapped = 0;
    lazy_regions[slot].used = true;
    stats.lazy_regions++;

    *virt = base;
    return VMM_OK;
}

int vmm_lazy_release(uint64_t base)
{
    for (uint32_t i = 0; i < VMM_MAX_LAZY; i++) {
        struct vmm_lazy_region *region = &lazy_regions[i];

        if (!region->used || region->base != base)
            continue;

        for (uint64_t page = 0; page < region->pages; page++) {
            uint64_t virt = region->base + page * VMM_PAGE_SIZE;
            uint64_t phys = 0;

            if (vmm_translate(&kernel_space, virt, &phys) != VMM_OK)
                continue;

            (void)vmm_unmap(&kernel_space, virt);
            pmm_free_pages((void *)(uintptr_t)(phys & VMM_ADDR_MASK), 1);
        }

        (void)vmm_window_free("test", region->base,
                              region->pages * VMM_PAGE_SIZE);

        if (stats.lazy_pages >= region->mapped)
            stats.lazy_pages -= region->mapped;

        if (stats.lazy_regions > 0)
            stats.lazy_regions--;

        region->used = false;
        region->mapped = 0;
        return VMM_OK;
    }

    return VMM_EINVAL;
}

bool vmm_handle_page_fault(uint64_t address, uint64_t error_code)
{
    if (!vmm_ready || (error_code & VMM_PRESENT) != 0)
        return false;

    for (uint32_t i = 0; i < VMM_MAX_LAZY; i++) {
        struct vmm_lazy_region *region = &lazy_regions[i];

        if (!region->used)
            continue;

        uint64_t end = region->base + region->pages * VMM_PAGE_SIZE;

        if (address < region->base || address >= end)
            continue;

        uint64_t page = address & ~(uint64_t)(VMM_PAGE_SIZE - 1);
        void *memory = pmm_alloc_pages(1);

        if (memory == NULL) {
            stats.refused++;
            return false;
        }

        if (vmm_map(&kernel_space, page, (uint64_t)(uintptr_t)memory,
                    VMM_WRITE | VMM_NX) != VMM_OK) {
            pmm_free_pages(memory, 1);
            stats.refused++;
            return false;
        }

        region->mapped++;
        stats.lazy_pages++;
        stats.faults_resolved++;
        return true;
    }

    return false;
}

void vmm_get_stats(struct vmm_stats *out)
{
    if (out != NULL)
        *out = stats;
}

uint32_t vmm_window_count(void)
{
    return window_count;
}

bool vmm_window_info_at(uint32_t index, struct vmm_window_info *out)
{
    if (out == NULL || index >= window_count)
        return false;

    struct vmm_window *window = &windows[index];

    out->name = window->name;
    out->base = window->base;
    out->size = window->size;
    out->free_bytes = vrange_free_bytes(&window->ranges);
    out->mapped_pages = window->mapped_pages;
    out->caps = window->caps;
    return true;
}

const struct vmm_protected_range *vmm_protected_ranges(uint32_t *count)
{
    if (count != NULL)
        *count = protected_count;

    return protected_ranges;
}

const char *vmm_status_string(int status)
{
    switch (status) {
    case VMM_OK:
        return "ok";
    case VMM_EINVAL:
        return "invalid request";
    case VMM_ENOMEM:
        return "out of memory for page tables";
    case VMM_EPERM:
        return "address is not in a managed window";
    case VMM_ENOTMAPPED:
        return "page not mapped";
    case VMM_EEXIST:
        return "page already mapped";
    case VMM_ENOTREADY:
        return "paging not ready";
    default:
        return "unknown error";
    }
}
