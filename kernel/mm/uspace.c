/*
 * User address spaces: one PML4 per process, kernel half shared.
 *
 * The kernel's own mappings live in PML4[0] (identity map), PML4[256] (direct
 * map) and the four window slots.  uspace_create() copies those entries into
 * the new PML4 verbatim, so the kernel keeps running unchanged after a CR3
 * switch; only PML4[1] differs between processes.
 */

#include <uspace.h>

#include <kheap.h>
#include <uptr.h>
#include <kstring.h>
#include <pmm.h>
#include <stddef.h>
#include <vm_policy.h>
#include <vmm.h>

#define PML4_INDEX(virt) (((virt) >> 39) & 0x1FF)
#define PDPT_INDEX(virt) (((virt) >> 30) & 0x1FF)
#define PD_INDEX(virt)   (((virt) >> 21) & 0x1FF)
#define PT_INDEX(virt)   (((virt) >> 12) & 0x1FF)
#define ADDR_MASK        0x000FFFFFFFFFF000ull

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

static void write_cr3(uint64_t value)
{
    __asm__ volatile("mov %0, %%cr3" : : "r"(value) : "memory");
}

/* -------------------------------------------------------------- tables --- */

/* Return the next level table, allocating it (user accessible) when asked. */
static uint64_t *next_table(uint64_t *table, uint64_t index, bool create,
                            struct uspace *space)
{
    uint64_t entry = table[index];

    if ((entry & USPACE_PRESENT) == 0) {
        if (!create)
            return NULL;

        void *page = pmm_alloc_pages(1);

        if (page == NULL)
            return NULL;

        table[index] = (uint64_t)(uintptr_t)page | USPACE_PRESENT |
                       USPACE_WRITE | USPACE_USER;
        space->table_pages++;
        entry = table[index];
    }

    if ((entry & 0x80ull) != 0)          /* large page: never for user space */
        return NULL;

    /* A supervisor-only intermediate entry would make the leaf unreachable
     * from ring 3; never build a mapping on top of it. */
    if ((entry & USPACE_USER) == 0)
        return NULL;

    return (uint64_t *)phys_to_virt(entry & ADDR_MASK);
}

static uint64_t *pte_for(struct uspace *space, uint64_t virt, bool create)
{
    uint64_t *pdpt = next_table(space->pml4, PML4_INDEX(virt), create, space);

    if (pdpt == NULL)
        return NULL;

    uint64_t *pd = next_table(pdpt, PDPT_INDEX(virt), create, space);

    if (pd == NULL)
        return NULL;

    uint64_t *pt = next_table(pd, PD_INDEX(virt), create, space);

    if (pt == NULL)
        return NULL;

    return &pt[PT_INDEX(virt)];
}

/* ---------------------------------------------------------------- api ----- */

int uspace_init(void)
{
    if (vmm_kernel_space() == NULL || vmm_kernel_space()->pml4 == NULL)
        return USPACE_ENOTREADY;

    return vmm_reserve_windows();
}

struct uspace *uspace_create(void)
{
    struct vmm_space *kernel = vmm_kernel_space();

    if (kernel == NULL || kernel->pml4 == NULL)
        return NULL;

    void *page = pmm_alloc_pages(1);

    if (page == NULL)
        return NULL;

    struct uspace *space = kmalloc(sizeof(*space));

    if (space == NULL) {
        pmm_free_pages(page, 1);
        return NULL;
    }

    memset(space, 0, sizeof(*space));
    space->pml4 = (uint64_t *)page;
    space->pml4_phys = (uint64_t)(uintptr_t)page;
    space->table_pages = 1;
    vrange_init(&space->mmap, USPACE_MMAP_BASE, USPACE_MMAP_SIZE);

    for (uint64_t i = 0; i < 512; i++) {
        if (i == USPACE_PML4_INDEX)
            continue;

        space->pml4[i] = kernel->pml4[i];
    }

    return space;
}

static bool user_virt_range(uint64_t virt, uint64_t pages)
{
    if (pages == 0 || (virt % USPACE_PAGE_SIZE) != 0)
        return false;

    if (virt < USPACE_BASE || virt - USPACE_BASE >= (1ull << 39))
        return false;

    if (pages > ((1ull << 39) - (virt - USPACE_BASE)) / USPACE_PAGE_SIZE)
        return false;

    return true;
}

static bool table_empty(const uint64_t *table)
{
    for (uint64_t i = 0; i < 512; i++) {
        if ((table[i] & USPACE_PRESENT) != 0)
            return false;
    }

    return true;
}

/* Drop empty page-table pages after an unmap.  This keeps repeated
 * mmap/munmap cycles from permanently consuming table pages, while never
 * touching a table that still maps another page. */
static void prune_tables(struct uspace *space, uint64_t virt)
{
    uint64_t *pml4 = space->pml4;
    uint64_t entry = pml4[PML4_INDEX(virt)];

    if ((entry & USPACE_PRESENT) == 0 || (entry & USPACE_USER) == 0)
        return;

    uint64_t pdpt_phys = entry & ADDR_MASK;
    uint64_t *pdpt = (uint64_t *)phys_to_virt(pdpt_phys);
    entry = pdpt[PDPT_INDEX(virt)];

    if ((entry & USPACE_PRESENT) == 0 || (entry & 0x80ull) != 0)
        return;

    uint64_t pd_phys = entry & ADDR_MASK;
    uint64_t *pd = (uint64_t *)phys_to_virt(pd_phys);
    entry = pd[PD_INDEX(virt)];

    if ((entry & USPACE_PRESENT) == 0 || (entry & 0x80ull) != 0)
        return;

    uint64_t pt_phys = entry & ADDR_MASK;
    uint64_t *pt = (uint64_t *)phys_to_virt(pt_phys);

    if (!table_empty(pt))
        return;

    pmm_free_pages((void *)(uintptr_t)pt_phys, 1);
    if (space->table_pages > 0)
        space->table_pages--;
    pd[PD_INDEX(virt)] = 0;

    if (!table_empty(pd))
        return;

    pmm_free_pages((void *)(uintptr_t)pd_phys, 1);
    if (space->table_pages > 0)
        space->table_pages--;
    pdpt[PDPT_INDEX(virt)] = 0;

    if (!table_empty(pdpt))
        return;

    pmm_free_pages((void *)(uintptr_t)pdpt_phys, 1);
    if (space->table_pages > 0)
        space->table_pages--;
    pml4[PML4_INDEX(virt)] = 0;
}

static int unmap_one(struct uspace *space, uint64_t virt)
{
    uint64_t *pte = pte_for(space, virt, false);

    if (pte == NULL || (*pte & USPACE_PRESENT) == 0)
        return USPACE_ENOTMAPPED;

    if ((*pte & USPACE_USER) == 0)
        return USPACE_EPERM;

    uint64_t phys = *pte & ADDR_MASK;

    pmm_free_pages((void *)(uintptr_t)phys, 1);
    *pte = 0;
    if (space->user_pages > 0)
        space->user_pages--;

    if ((read_cr3() & ADDR_MASK) == space->pml4_phys)
        invlpg(virt);

    prune_tables(space, virt);
    return USPACE_OK;
}

int uspace_map_page(struct uspace *space, uint64_t virt, uint64_t phys,
                    uint64_t flags)
{
    if (space == NULL || !user_virt_range(virt, 1) ||
        (phys % USPACE_PAGE_SIZE) != 0)
        return USPACE_EINVAL;

    if ((flags & ~(USPACE_WRITE | USPACE_NX)) != 0)
        return USPACE_EINVAL;

    /* NX is the default: a writable mapping must never be executable. */
    if ((flags & USPACE_WRITE) != 0 && (flags & USPACE_NX) == 0)
        return USPACE_EINVAL;

    if (virt == USPACE_STACK_GUARD)
        return USPACE_EPERM;

    uint64_t *pte = pte_for(space, virt, true);

    if (pte == NULL) {
        prune_tables(space, virt);
        return USPACE_ENOMEM;
    }

    if ((*pte & USPACE_PRESENT) != 0)
        return USPACE_EEXIST;

    *pte = (phys & ADDR_MASK) | USPACE_PRESENT | USPACE_USER |
           (flags & (USPACE_WRITE | USPACE_NX));
    space->user_pages++;

    if ((read_cr3() & ADDR_MASK) == space->pml4_phys)
        invlpg(virt);

    return USPACE_OK;
}

int uspace_alloc_pages(struct uspace *space, uint64_t virt, uint64_t pages,
                       uint64_t flags)
{
    if (space == NULL || !user_virt_range(virt, pages))
        return USPACE_EINVAL;

    uint64_t mapped = 0;
    int result = USPACE_ENOMEM;

    for (uint64_t i = 0; i < pages; i++) {
        void *page = pmm_alloc_pages(1);

        if (page == NULL)
            goto rollback;

        int rc = uspace_map_page(space, virt + i * USPACE_PAGE_SIZE,
                                 (uint64_t)(uintptr_t)page, flags);

        if (rc != USPACE_OK) {
            pmm_free_pages(page, 1);
            prune_tables(space, virt + i * USPACE_PAGE_SIZE);
            result = rc;
            goto rollback;
        }

        mapped++;
    }

    return USPACE_OK;

rollback:
    /* A partially grown region must never stay mapped: the caller cannot
     * describe it (the heap counter only moves on success) and the pages
     * would leak until the process exits.  Only the pages this call mapped
     * are released; a collision at `mapped` belongs to someone else. */
    for (uint64_t j = 0; j < mapped; j++)
        (void)unmap_one(space, virt + j * USPACE_PAGE_SIZE);

    prune_tables(space, virt);
    return result;
}

int uspace_unmap_pages(struct uspace *space, uint64_t virt, uint64_t pages)
{
    if (space == NULL || !user_virt_range(virt, pages))
        return USPACE_EINVAL;

    for (uint64_t i = 0; i < pages; i++) {
        uint64_t phys = 0;

        if (!uspace_translate(space, virt + i * USPACE_PAGE_SIZE, &phys,
                              NULL))
            return USPACE_ENOTMAPPED;
    }

    for (uint64_t i = 0; i < pages; i++) {
        int rc = unmap_one(space, virt + i * USPACE_PAGE_SIZE);

        if (rc != USPACE_OK)
            return rc;
    }

    return USPACE_OK;
}

int uspace_protect_pages(struct uspace *space, uint64_t virt, uint64_t pages,
                         uint32_t prot)
{
    if (space == NULL || !user_virt_range(virt, pages) ||
        !vm_prot_valid(prot))
        return USPACE_EINVAL;

    for (uint64_t i = 0; i < pages; i++) {
        uint64_t *pte = pte_for(space, virt + i * USPACE_PAGE_SIZE, false);

        if (pte == NULL || (*pte & USPACE_PRESENT) == 0)
            return USPACE_ENOTMAPPED;

        if ((*pte & USPACE_USER) == 0)
            return USPACE_EPERM;
    }

    uint64_t flags = USPACE_PRESENT | USPACE_USER;

    if ((prot & USER_PROT_WRITE) != 0)
        flags |= USPACE_WRITE;

    if ((prot & USER_PROT_EXEC) == 0)
        flags |= USPACE_NX;

    for (uint64_t i = 0; i < pages; i++) {
        uint64_t address = virt + i * USPACE_PAGE_SIZE;
        uint64_t *pte = pte_for(space, address, false);

        if (pte == NULL || (*pte & USPACE_PRESENT) == 0)
            return USPACE_ENOTMAPPED;

        *pte = (*pte & ADDR_MASK) | flags;

        if ((read_cr3() & ADDR_MASK) == space->pml4_phys)
            invlpg(address);
    }

    space->protect_calls++;
    return USPACE_OK;
}

bool uspace_range_mapped(const struct uspace *space, uint64_t virt,
                         uint64_t length)
{
    if (space == NULL || length == 0)
        return false;

    return uspace_user_range(space, virt, length, false);
}

static int anon_pages(uint64_t length, uint64_t *pages)
{
    if (!vm_pages_for(length, USPACE_MMAP_MAX_PAGES, pages))
        return length == 0 || length > UINT64_MAX - (USPACE_PAGE_SIZE - 1)
                   ? USPACE_EINVAL
                   : USPACE_ENOMEM;

    return USPACE_OK;
}

int uspace_map_anon(struct uspace *space, uint64_t addr, uint64_t length,
                    uint32_t prot, bool fixed, uint64_t *out_addr)
{
    if (space == NULL || out_addr == NULL || !vm_prot_valid(prot))
        return USPACE_EINVAL;

    uint64_t pages = 0;
    int rc = anon_pages(length, &pages);

    if (rc != USPACE_OK)
        return rc;

    uint64_t bytes = pages * USPACE_PAGE_SIZE;
    uint64_t base = 0;

    if (fixed) {
        if (!vm_page_aligned(addr) ||
            !vm_range_in(addr, bytes, USPACE_MMAP_BASE, USPACE_MMAP_SIZE))
            return USPACE_EINVAL;

        base = addr;
        rc = vrange_alloc_at(&space->mmap, addr, bytes);
    } else {
        rc = vrange_alloc(&space->mmap, bytes, USPACE_PAGE_SIZE, &base);
    }

    if (rc != VRANGE_OK)
        return rc == VRANGE_EINVAL ? USPACE_EINVAL : USPACE_ENOMEM;

    uint64_t flags = 0;

    if ((prot & USER_PROT_WRITE) != 0)
        flags |= USPACE_WRITE;

    if ((prot & USER_PROT_EXEC) == 0)
        flags |= USPACE_NX;

    int map_rc = uspace_alloc_pages(space, base, pages, flags);

    if (map_rc != USPACE_OK) {
        (void)vrange_free(&space->mmap, base, bytes);
        return map_rc;
    }

    space->mmap_pages += pages;
    space->mmap_mappings++;
    space->map_calls++;
    *out_addr = base;
    return USPACE_OK;
}

int uspace_unmap_anon(struct uspace *space, uint64_t addr, uint64_t length)
{
    if (space == NULL)
        return USPACE_EINVAL;

    uint64_t pages = 0;
    int rc = anon_pages(length, &pages);

    if (rc != USPACE_OK)
        return rc;

    uint64_t bytes = pages * USPACE_PAGE_SIZE;

    if (!vm_page_aligned(addr) ||
        !vm_range_in(addr, bytes, USPACE_MMAP_BASE, USPACE_MMAP_SIZE))
        return USPACE_EINVAL;

    if (!vrange_is_allocated(&space->mmap, addr, bytes))
        return USPACE_EINVAL;

    if (!uspace_range_mapped(space, addr, bytes))
        return USPACE_ENOTMAPPED;

    rc = uspace_unmap_pages(space, addr, pages);

    if (rc != USPACE_OK)
        return rc;

    if (vrange_free(&space->mmap, addr, bytes) != VRANGE_OK)
        return USPACE_EINVAL;

    if (space->mmap_pages >= pages)
        space->mmap_pages -= pages;

    if (space->mmap_mappings > 0)
        space->mmap_mappings--;

    space->unmap_calls++;
    return USPACE_OK;
}

int uspace_protect_anon(struct uspace *space, uint64_t addr, uint64_t length,
                        uint32_t prot)
{
    if (space == NULL || !vm_prot_valid(prot))
        return USPACE_EINVAL;

    uint64_t pages = 0;
    int rc = anon_pages(length, &pages);

    if (rc != USPACE_OK)
        return rc;

    uint64_t bytes = pages * USPACE_PAGE_SIZE;

    if (!vm_page_aligned(addr) ||
        !vm_range_in(addr, bytes, USPACE_MMAP_BASE, USPACE_MMAP_SIZE))
        return USPACE_EINVAL;

    if (!vrange_is_allocated(&space->mmap, addr, bytes))
        return USPACE_EINVAL;

    return uspace_protect_pages(space, addr, pages, prot);
}

int uspace_find_free_region(const struct uspace *space, uint64_t size,
                            uint64_t align, uint64_t *out_addr)
{
    if (space == NULL || out_addr == NULL || size == 0)
        return USPACE_EINVAL;

    int rc = vrange_find(&space->mmap, size, align, out_addr);

    return rc == VRANGE_OK ? USPACE_OK
                           : (rc == VRANGE_EINVAL ? USPACE_EINVAL
                                                  : USPACE_ENOMEM);
}

bool uspace_translate(const struct uspace *space, uint64_t virt,
                      uint64_t *phys, bool *writable)
{
    if (space == NULL || virt >= UPTR_USER_LIMIT)
        return false;

    uint64_t entry = space->pml4[PML4_INDEX(virt)];

    if ((entry & USPACE_PRESENT) == 0 || (entry & USPACE_USER) == 0)
        return false;

    uint64_t *pdpt = phys_to_virt(entry & ADDR_MASK);
    entry = pdpt[PDPT_INDEX(virt)];

    if ((entry & USPACE_PRESENT) == 0 || (entry & USPACE_USER) == 0)
        return false;

    if ((entry & 0x80ull) != 0)
        return false;

    uint64_t *pd = phys_to_virt(entry & ADDR_MASK);
    entry = pd[PD_INDEX(virt)];

    if ((entry & USPACE_PRESENT) == 0 || (entry & USPACE_USER) == 0)
        return false;

    if ((entry & 0x80ull) != 0)          /* 2 MiB user page: not used */
        return false;

    uint64_t *pt = phys_to_virt(entry & ADDR_MASK);
    entry = pt[PT_INDEX(virt)];

    if ((entry & USPACE_PRESENT) == 0 || (entry & USPACE_USER) == 0)
        return false;

    if (phys != NULL)
        *phys = (entry & ADDR_MASK) + (virt & 0xFFFull);

    if (writable != NULL)
        *writable = (entry & USPACE_WRITE) != 0;

    return true;
}

bool uspace_user_range(const struct uspace *space, uint64_t ptr, uint64_t len,
                       bool write)
{
    if (space == NULL)
        return false;

    if (!uptr_range_ok(ptr, len))
        return false;

    if (len == 0)
        return true;

    uint64_t first = uptr_first_page(ptr);
    uint64_t last = uptr_last_page(ptr, len);

    for (uint64_t page = first;; page += USPACE_PAGE_SIZE) {
        bool page_write = false;

        if (!uspace_translate(space, page, NULL, &page_write))
            return false;

        if (write && !page_write)
            return false;

        if (page == last)
            break;
    }

    return true;
}

/* Free one level of user tables, including the pages they map. */
static void free_table(uint64_t *table, unsigned level, struct uspace *space)
{
    for (uint64_t i = 0; i < 512; i++) {
        uint64_t entry = table[i];

        if ((entry & USPACE_PRESENT) == 0)
            continue;

        if (level == 0) {
            pmm_free_pages((void *)(uintptr_t)(entry & ADDR_MASK), 1);
            space->user_pages--;
            continue;
        }

        free_table((uint64_t *)(uintptr_t)(entry & ADDR_MASK),
                   level - 1, space);
        pmm_free_pages((void *)(uintptr_t)(entry & ADDR_MASK), 1);
        space->table_pages--;
    }
}

void uspace_destroy(struct uspace *space)
{
    if (space == NULL)
        return;

    if ((read_cr3() & ADDR_MASK) == space->pml4_phys)
        uspace_activate_kernel();

    uint64_t entry = space->pml4[USPACE_PML4_INDEX];

    if ((entry & USPACE_PRESENT) != 0) {
        free_table((uint64_t *)(uintptr_t)(entry & ADDR_MASK), 2, space);
        pmm_free_pages((void *)(uintptr_t)(entry & ADDR_MASK), 1);
        space->table_pages--;
        space->pml4[USPACE_PML4_INDEX] = 0;
    }

    pmm_free_pages(space->pml4, 1);
    space->pml4 = NULL;
    space->pml4_phys = 0;
    kfree(space);
}

void uspace_activate(struct uspace *space)
{
    if (space != NULL)
        write_cr3(space->pml4_phys);
}

void uspace_activate_kernel(void)
{
    write_cr3(uspace_kernel_pml4());
}

uint64_t uspace_kernel_pml4(void)
{
    return vmm_kernel_space()->pml4_phys;
}

const char *uspace_status_string(int status)
{
    switch (status) {
    case USPACE_OK:
        return "ok";
    case USPACE_EINVAL:
        return "invalid user mapping";
    case USPACE_ENOMEM:
        return "out of memory";
    case USPACE_ENOTREADY:
        return "paging not ready";
    case USPACE_ENOTMAPPED:
        return "range is not fully mapped";
    case USPACE_EEXIST:
        return "page already mapped";
    case USPACE_EPERM:
        return "mapping is not permitted";
    default:
        return "unknown user mapping error";
    }
}
