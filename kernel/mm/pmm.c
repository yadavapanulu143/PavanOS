#include <pmm.h>

#include <kstring.h>
#include <multiboot.h>
#include <stddef.h>

extern char __kernel_start[];
extern char __kernel_end[];

/* 4 GiB of 4 KiB pages = 1 MiB bits = 128 KiB of .bss. */
static uint8_t pmm_bits[PMM_MAX_PAGES / 8];
static struct physmap pmm_map;
static struct memmap pmm_memmap;
static struct pmm_region pmm_reserved[PMM_MAX_RESERVED];
static uint32_t pmm_reserved_count;
static bool pmm_ready;
static uint64_t pmm_usable_bytes;
static uint64_t pmm_usable_pages;
static uint64_t pmm_reserved_bytes;

static int record_region(uint64_t base, uint64_t length, const char *name)
{
    if (pmm_reserved_count >= PMM_MAX_RESERVED)
        return PMM_EINVAL;

    pmm_reserved[pmm_reserved_count].base = base;
    pmm_reserved[pmm_reserved_count].length = length;
    pmm_reserved[pmm_reserved_count].name = name;
    pmm_reserved_count++;
    return PMM_OK;
}

int pmm_reserve(uint64_t phys, uint64_t length, const char *name)
{
    if (!pmm_ready)
        return PMM_ENOTREADY;

    if (length == 0 || phys >= MEMMAP_MAX_PHYS)
        return PMM_EINVAL;

    if (length > MEMMAP_MAX_PHYS - phys)
        length = MEMMAP_MAX_PHYS - phys;

    uint64_t first = phys / PMM_PAGE_SIZE;
    uint64_t last = (phys + length + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;

    if (last > PMM_MAX_PAGES)
        last = PMM_MAX_PAGES;

    int rc = physmap_reserve(&pmm_map, first, last - first);

    if (rc != PHYSMAP_OK)
        return PMM_EINVAL;

    record_region(first * PMM_PAGE_SIZE, (last - first) * PMM_PAGE_SIZE, name);
    return PMM_OK;
}

static void reserve_multiboot(const struct multiboot_info *info, uint32_t addr)
{
    (void)pmm_reserve(addr, sizeof(struct multiboot_info), "multiboot info");

    if ((info->flags & MULTIBOOT_INFO_MEM_MAP) != 0 && info->mmap_addr != 0)
        (void)pmm_reserve(info->mmap_addr, info->mmap_length, "multiboot mmap");

    if ((info->flags & MULTIBOOT_INFO_CMDLINE) != 0 && info->cmdline != 0)
        (void)pmm_reserve(info->cmdline, 256, "kernel command line");

    if ((info->flags & MULTIBOOT_INFO_BOOT_LOADER) != 0 &&
        info->boot_loader_name != 0)
        (void)pmm_reserve(info->boot_loader_name, 256, "boot loader name");

    if ((info->flags & MULTIBOOT_INFO_MODS) != 0 && info->mods_count != 0 &&
        info->mods_addr != 0) {
        const struct multiboot_module *mods =
            (const struct multiboot_module *)(uintptr_t)info->mods_addr;

        (void)pmm_reserve(info->mods_addr,
                          (uint64_t)info->mods_count * sizeof(*mods),
                          "multiboot modules");

        for (uint32_t i = 0; i < info->mods_count; i++) {
            if (mods[i].mod_end > mods[i].mod_start)
                (void)pmm_reserve(mods[i].mod_start,
                                  mods[i].mod_end - mods[i].mod_start,
                                  "kernel module");
        }
    }
}

int pmm_init(uint32_t mb_info_addr)
{
    if (mb_info_addr == 0)
        return PMM_ENOTREADY;

    const struct multiboot_info *info =
        (const struct multiboot_info *)(uintptr_t)mb_info_addr;
    const void *mmap_data = NULL;

    if ((info->flags & MULTIBOOT_INFO_MEM_MAP) != 0 && info->mmap_addr != 0)
        mmap_data = (const void *)(uintptr_t)info->mmap_addr;

    int rc = memmap_parse(info, mmap_data, &pmm_memmap);

    if (rc != MEMMAP_OK)
        return PMM_ENOTREADY;

    pmm_reserved_count = 0;
    physmap_init(&pmm_map, pmm_bits, PMM_MAX_PAGES);

    /* Start with everything reserved, then release the usable regions. */
    physmap_reserve(&pmm_map, 0, PMM_MAX_PAGES);

    for (uint32_t i = 0; i < pmm_memmap.count; i++) {
        const struct memory_region *region = &pmm_memmap.regions[i];

        if (region->type != MULTIBOOT_MEMORY_AVAILABLE)
            continue;

        uint64_t first = region->base / PMM_PAGE_SIZE;
        uint64_t last = (region->base + region->length) / PMM_PAGE_SIZE;

        if (last > PMM_MAX_PAGES)
            last = PMM_MAX_PAGES;

        if (last > first) {
            physmap_release(&pmm_map, first, last - first);
            pmm_usable_pages += last - first;
        }
    }

    pmm_ready = true;

    /* Everything below 1 MiB: real mode IVT, BDA, EBDA, option ROMs, VGA. */
    (void)pmm_reserve(0, 0x100000, "low memory");

    /* Kernel image: .text, .rodata, .data, .bss (boot page tables, stacks,
     * the bitmap and every static buffer live here). */
    (void)pmm_reserve((uint64_t)(uintptr_t)__kernel_start,
                      (uint64_t)(uintptr_t)__kernel_end -
                          (uint64_t)(uintptr_t)__kernel_start,
                      "kernel image");

    reserve_multiboot(info, mb_info_addr);

    pmm_usable_bytes = pmm_memmap.usable_bytes;
    pmm_reserved_bytes = pmm_memmap.reserved_bytes;
    return PMM_OK;
}

void *pmm_alloc_pages(uint64_t count)
{
    if (!pmm_ready || count == 0)
        return NULL;

    uint64_t first;

    if (physmap_alloc(&pmm_map, count, &first) != PHYSMAP_OK)
        return NULL;

    uint8_t *memory = (uint8_t *)(uintptr_t)(first * PMM_PAGE_SIZE);

    for (uint64_t i = 0; i < count * PMM_PAGE_SIZE; i++)
        memory[i] = 0;

    return memory;
}

void *pmm_alloc_pages_aligned(uint64_t count, uint64_t align)
{
    if (!pmm_ready || count == 0 || align == 0 || (align % PMM_PAGE_SIZE) != 0)
        return NULL;

    uint64_t align_pages = align / PMM_PAGE_SIZE;
    uint64_t first;

    if (physmap_alloc_aligned(&pmm_map, count, align_pages, &first) != PHYSMAP_OK)
        return NULL;

    uint8_t *memory = (uint8_t *)(uintptr_t)(first * PMM_PAGE_SIZE);

    for (uint64_t i = 0; i < count * PMM_PAGE_SIZE; i++)
        memory[i] = 0;

    return memory;
}

void *pmm_alloc_page_below(uint64_t limit)
{
    if (!pmm_ready || limit == 0)
        return NULL;

    uint64_t first;
    uint64_t limit_pages = limit / PMM_PAGE_SIZE;

    if (physmap_alloc_below(&pmm_map, 1, limit_pages, &first) != PHYSMAP_OK)
        return NULL;

    uint8_t *memory = (uint8_t *)(uintptr_t)(first * PMM_PAGE_SIZE);

    for (uint64_t i = 0; i < PMM_PAGE_SIZE; i++)
        memory[i] = 0;

    return memory;
}

void pmm_free_pages(void *address, uint64_t count)
{
    if (!pmm_ready || address == NULL || count == 0)
        return;

    uint64_t phys = (uint64_t)(uintptr_t)address;

    if ((phys % PMM_PAGE_SIZE) != 0)
        return;

    (void)physmap_free(&pmm_map, phys / PMM_PAGE_SIZE, count);
}

bool pmm_is_usable(uint64_t phys)
{
    if (!pmm_ready || phys >= MEMMAP_MAX_PHYS)
        return false;

    return !physmap_is_used(&pmm_map, phys / PMM_PAGE_SIZE);
}

uint64_t pmm_free_page_count(void)
{
    return physmap_free_pages(&pmm_map);
}

uint64_t pmm_total_page_count(void)
{
    return pmm_map.pages;
}

void pmm_get_stats(struct pmm_stats *out)
{
    if (out == NULL)
        return;

    out->total_pages = pmm_map.pages;
    out->usable_pages = pmm_usable_pages;
    out->used_pages = pmm_map.used;
    out->free_pages = physmap_free_pages(&pmm_map);
    out->largest_run = physmap_largest_run(&pmm_map);
    out->usable_bytes = pmm_usable_bytes;
    out->reserved_bytes = pmm_reserved_bytes;
    out->alloc_calls = pmm_map.alloc_calls;
    out->free_calls = pmm_map.free_calls;
    out->failed_allocs = pmm_map.failed_allocs;
    out->double_frees = pmm_map.double_frees;
    out->regions = pmm_memmap.count;
    out->from_mmap = pmm_memmap.used_mmap;
    out->truncated = pmm_memmap.truncated;
}

const struct pmm_region *pmm_reserved_regions(uint32_t *count)
{
    if (count != NULL)
        *count = pmm_reserved_count;

    return pmm_reserved;
}

const char *pmm_status_string(int status)
{
    switch (status) {
    case PMM_OK:
        return "ok";
    case PMM_ENOMEM:
        return "out of physical memory";
    case PMM_EINVAL:
        return "invalid request";
    case PMM_ENOTREADY:
        return "memory map unavailable";
    case PMM_EBUSY:
        return "page already free";
    default:
        return "unknown error";
    }
}
