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

    for (uint64_t i = 0; i < 512; i++) {
        if (i == USPACE_PML4_INDEX)
            continue;

        space->pml4[i] = kernel->pml4[i];
    }

    return space;
}

int uspace_map_page(struct uspace *space, uint64_t virt, uint64_t phys,
                    uint64_t flags)
{
    if (space == NULL || (virt % USPACE_PAGE_SIZE) != 0 ||
        (phys % USPACE_PAGE_SIZE) != 0)
        return USPACE_EINVAL;

    /* Only PML4[1] belongs to the process. */
    if (virt < USPACE_BASE || virt - USPACE_BASE >= (1ull << 39))
        return USPACE_EINVAL;

    uint64_t *pte = pte_for(space, virt, true);

    if (pte == NULL)
        return USPACE_ENOMEM;

    if ((*pte & USPACE_PRESENT) != 0)
        return USPACE_EINVAL;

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
    if (space == NULL || pages == 0)
        return USPACE_EINVAL;

    uint64_t mapped = 0;

    for (uint64_t i = 0; i < pages; i++) {
        void *page = pmm_alloc_pages(1);

        if (page == NULL)
            goto rollback;

        int rc = uspace_map_page(space, virt + i * USPACE_PAGE_SIZE,
                                 (uint64_t)(uintptr_t)page, flags);

        if (rc != USPACE_OK) {
            pmm_free_pages(page, 1);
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
    for (uint64_t j = 0; j < mapped; j++) {
        uint64_t *pte = pte_for(space, virt + j * USPACE_PAGE_SIZE, false);

        if (pte != NULL && (*pte & USPACE_PRESENT) != 0) {
            pmm_free_pages((void *)(uintptr_t)(*pte & ADDR_MASK), 1);
            *pte = 0;
            space->user_pages--;

            if ((read_cr3() & ADDR_MASK) == space->pml4_phys)
                invlpg(virt + j * USPACE_PAGE_SIZE);
        }
    }

    return USPACE_ENOMEM;
}

bool uspace_translate(const struct uspace *space, uint64_t virt,
                      uint64_t *phys, bool *writable)
{
    if (space == NULL)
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
