/* MEM and MEMTEST: memory diagnostics and the kernel memory self test. */

#include <shell_cmds.h>

#include <console.h>
#include <dma.h>
#include <heap.h>
#include <kheap.h>
#include <kstring.h>
#include <pmm.h>
#include <stdbool.h>
#include <stdint.h>
#include <vmm.h>

#define MEMTEST_MAX_PAGES 1024u
#define MEMTEST_MAX_BLOCKS 512u
#define MEMTEST_DEFAULT_PAGES 200u

static void *page_list[MEMTEST_MAX_PAGES];
static void *heap_blocks[MEMTEST_MAX_BLOCKS];
static uint32_t heap_sizes[MEMTEST_MAX_BLOCKS];

static void print_size(uint64_t bytes)
{
    if (bytes >= 1024u * 1024u)
        kprintf("%u MiB", (unsigned)(bytes / (1024u * 1024u)));
    else if (bytes >= 1024u)
        kprintf("%u KiB", (unsigned)(bytes / 1024u));
    else
        kprintf("%u B", (unsigned)bytes);
}

static void print_dots(const char *label, unsigned width)
{
    unsigned length = (unsigned)strlen(label);

    kprintf("  %s ", label);

    while (length + 4 < width) {
        console_putc('.');
        length++;
    }

    kprintf(" ");
}

static void print_name_padded(const char *name, unsigned width)
{
    unsigned length = (unsigned)strlen(name);

    kprintf("%s", name);

    while (length < width) {
        console_putc(' ');
        length++;
    }
}

static uint32_t print_verdict(bool ok)
{
    kprintf("%s ", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}

/* ------------------------------------------------------------------ MEM -- */

int cmd_mem(struct shell_state *state, const struct shell_args *args)
{
    (void)state;
    (void)args;

    struct pmm_stats pmm;
    struct vmm_stats vm;
    struct heap_stats heap;
    struct dma_stats dma;

    pmm_get_stats(&pmm);
    vmm_get_stats(&vm);
    kheap_get_stats(&heap);
    dma_get_stats(&dma);

    kprintf("Memory report\n\n");

    kprintf("  Physical\n");
    kprintf("    usable       ");
    print_size(pmm.usable_bytes);
    kprintf(" (%u pages of 4 KiB)\n", (unsigned)pmm.usable_pages);
    kprintf("    free         %u pages, used %u, largest run %u\n",
            (unsigned)pmm.free_pages,
            (unsigned)(pmm.usable_pages - pmm.free_pages),
            (unsigned)pmm.largest_run);
    kprintf("    allocations  %u, frees %u, failures %u, double frees %u\n",
            (unsigned)pmm.alloc_calls, (unsigned)pmm.free_calls,
            (unsigned)pmm.failed_allocs, (unsigned)pmm.double_frees);
    kprintf("    map          %u regions (%s)%s\n", (unsigned)pmm.regions,
            pmm.from_mmap ? "Multiboot mmap" : "mem_lower/mem_upper",
            pmm.truncated ? ", truncated" : "");

    kprintf("  Paging\n");
    kprintf("    4 KiB pages, NX %s, %u windows\n",
            vm.nx ? "enabled" : "disabled", vm.windows);
    kprintf("    mapped %u pages, page tables %u, maps %u, unmaps %u\n",
            (unsigned)vm.mapped_pages, (unsigned)vm.table_pages,
            (unsigned)vm.maps, (unsigned)vm.unmaps);
    kprintf("    refused %u, faults resolved %u, lazy pages %u\n",
            (unsigned)vm.refused, (unsigned)vm.faults_resolved,
            (unsigned)vm.lazy_pages);

    kprintf("  Heap\n");
    kprintf("    mapped ");
    print_size(heap.total_bytes);
    kprintf(", used ");
    print_size(heap.used_bytes);
    kprintf(", free ");
    print_size(heap.free_bytes);
    kprintf("\n");
    kprintf("    blocks %u (%u free), largest free ",
            (unsigned)heap.blocks, (unsigned)heap.free_blocks);
    print_size(heap.largest_free);
    kprintf("\n");
    kprintf("    allocations %u, frees %u, failures %u, grows %u, corrupt %u\n",
            (unsigned)heap.alloc_calls, (unsigned)heap.free_calls,
            (unsigned)heap.failed_allocs, (unsigned)heap.grows,
            (unsigned)heap.corrupt_frees);

    kprintf("  DMA\n");
    kprintf("    %u buffers, ", (unsigned)dma.buffers);
    print_size(dma.bytes);
    kprintf(", failures %u, largest ", (unsigned)dma.failed_allocs);
    print_size(dma.largest);
    kprintf("\n");

    kprintf("  Windows\n");

    for (uint32_t i = 0; i < vmm_window_count(); i++) {
        struct vmm_window_info info;

        if (!vmm_window_info_at(i, &info))
            continue;

        kprintf("    ");
        print_name_padded(info.name, 4);
        kprintf(" %p  ", (void *)(uintptr_t)info.base);
        print_size(info.size);
        kprintf("  ");

        if ((info.caps & VMM_CAP_UNMAP) != 0) {
            kprintf("free ");
            print_size(info.free_bytes);
            kprintf("  ");
        } else {
            kprintf("reserved by the kernel heap  ");
        }

        kprintf("mapped %u  %s%s%s\n", (unsigned)info.mapped_pages,
                (info.caps & VMM_CAP_MAP) ? "map" : "",
                (info.caps & VMM_CAP_UNMAP) ? ",unmap" : "",
                (info.caps & VMM_CAP_LAZY) ? ",lazy" : "");
    }

    uint32_t reserved_count;
    const struct pmm_region *reserved = pmm_reserved_regions(&reserved_count);

    kprintf("  Reserved\n");

    for (uint32_t i = 0; i < reserved_count; i++) {
        kprintf("    %p-", (void *)(uintptr_t)reserved[i].base);
        kprintf("%p ", (void *)(uintptr_t)(reserved[i].base +
                                            reserved[i].length - 1));
        print_size(reserved[i].length);
        kprintf(" %s\n", reserved[i].name);
    }

    return SHELL_CONTINUE;
}

/* -------------------------------------------------------------- MEMTEST -- */

static uint32_t test_page_allocation(uint32_t count)
{
    print_dots("page allocation", 34);

    uint64_t free_before = pmm_free_page_count();
    uint32_t ok = 1;

    for (uint32_t i = 0; i < count; i++) {
        void *page = pmm_alloc_pages(1);

        if (page == NULL) {
            ok = 0;
            break;
        }

        page_list[i] = page;
        *(uint64_t *)page = 0xA5A5000000000000ull | i;
        *(uint64_t *)((uint8_t *)page + PMM_PAGE_SIZE - 8) = ~(uint64_t)i;
    }

    if (ok) {
        for (uint32_t i = 0; i < count; i++) {
            void *page = page_list[i];

            if (*(uint64_t *)page != (0xA5A5000000000000ull | i) ||
                *(uint64_t *)((uint8_t *)page + PMM_PAGE_SIZE - 8) != ~(uint64_t)i) {
                ok = 0;
                break;
            }
        }
    }

    for (uint32_t i = 0; i < count; i++) {
        if (page_list[i] != NULL) {
            pmm_free_pages(page_list[i], 1);
            page_list[i] = NULL;
        }
    }

    /* A fresh page must be zeroed, and impossible requests must fail cleanly. */
    void *fresh = pmm_alloc_pages(1);

    if (fresh != NULL) {
        for (uint32_t i = 0; i < PMM_PAGE_SIZE; i++) {
            if (((uint8_t *)fresh)[i] != 0) {
                ok = 0;
                break;
            }
        }

        pmm_free_pages(fresh, 1);
    } else {
        ok = 0;
    }

    if (pmm_alloc_pages(0) != NULL || pmm_alloc_pages(PMM_MAX_PAGES * 2) != NULL)
        ok = 0;

    if (pmm_free_page_count() != free_before)
        ok = 0;

    uint32_t failed = print_verdict(ok == 1);
    kprintf("%u pages, patterns verified, zeroed, freed\n", count);
    return failed;
}

static uint32_t test_contiguous(void)
{
    print_dots("contiguous allocation", 34);

    uint32_t ok = 1;
    void *block = pmm_alloc_pages(32);

    if (block == NULL) {
        ok = 0;
    } else {
        for (uint32_t i = 0; i < 32; i++)
            *(uint64_t *)((uint8_t *)block + i * PMM_PAGE_SIZE) = i;

        for (uint32_t i = 0; i < 32; i++) {
            if (*(uint64_t *)((uint8_t *)block + i * PMM_PAGE_SIZE) != i) {
                ok = 0;
                break;
            }
        }
    }

    void *aligned = pmm_alloc_pages_aligned(8, 65536);

    if (aligned == NULL || ((uintptr_t)aligned % 65536) != 0)
        ok = 0;

    /* The same page must be reachable through the identity map and through
     * the direct map, and translate() must agree with both. */
    if (block != NULL) {
        uint64_t phys = (uint64_t)(uintptr_t)block;
        volatile uint64_t *direct = phys_to_virt(phys);
        uint64_t translated = 0;

        if (*direct != 0)
            ok = 0;

        *direct = 0xC0FFEE00C0FFEE00ull;

        if (*(uint64_t *)block != 0xC0FFEE00C0FFEE00ull)
            ok = 0;

        if (vmm_translate(vmm_kernel_space(), (uint64_t)(uintptr_t)direct,
                          &translated) != VMM_OK ||
            translated != phys)
            ok = 0;
    }

    if (block != NULL)
        pmm_free_pages(block, 32);

    if (aligned != NULL)
        pmm_free_pages(aligned, 8);

    uint32_t failed = print_verdict(ok == 1);
    kprintf("32 pages contiguous, 64 KiB aligned, direct map verified\n");
    return failed;
}

static uint32_t test_heap(uint32_t count)
{
    print_dots("heap allocation", 34);

    if (count > MEMTEST_MAX_BLOCKS)
        count = MEMTEST_MAX_BLOCKS;

    struct heap_stats before;
    kheap_get_stats(&before);

    uint32_t ok = 1;

    for (uint32_t i = 0; i < count; i++) {
        heap_sizes[i] = 1 + (i * 37) % 400;
        heap_blocks[i] = kmalloc(heap_sizes[i]);

        if (heap_blocks[i] == NULL) {
            ok = 0;
            break;
        }

        uint8_t *bytes = heap_blocks[i];

        for (uint32_t b = 0; b < heap_sizes[i]; b++)
            bytes[b] = (uint8_t)(i + 1);
    }

    if (kmalloc(0) != NULL || kmalloc(SIZE_MAX) != NULL)
        ok = 0;

    for (uint32_t i = 0; i < count; i++) {
        uint8_t *bytes = heap_blocks[i];

        if (bytes == NULL) {
            ok = 0;
            continue;
        }

        for (uint32_t b = 0; b < heap_sizes[i]; b++) {
            if (bytes[b] != (uint8_t)(i + 1)) {
                ok = 0;
                break;
            }
        }
    }

    /* Free half, reallocate into the holes, then verify everything again. */
    for (uint32_t i = 0; i < count; i += 2) {
        kfree(heap_blocks[i]);
        heap_blocks[i] = NULL;
    }

    for (uint32_t i = 0; i < count; i += 2) {
        heap_blocks[i] = kmalloc(heap_sizes[i] + 8);

        if (heap_blocks[i] == NULL) {
            ok = 0;
            continue;
        }

        uint8_t *bytes = heap_blocks[i];

        for (uint32_t b = 0; b < heap_sizes[i] + 8; b++)
            bytes[b] = (uint8_t)(i + 1);
    }

    for (uint32_t i = 0; i < count; i++) {
        uint8_t *bytes = heap_blocks[i];
        uint32_t size = (i % 2 == 0) ? heap_sizes[i] + 8 : heap_sizes[i];

        if (bytes == NULL) {
            ok = 0;
            continue;
        }

        for (uint32_t b = 0; b < size; b++) {
            if (bytes[b] != (uint8_t)(i + 1)) {
                ok = 0;
                break;
            }
        }
    }

    for (uint32_t i = 0; i < count; i++) {
        kfree(heap_blocks[i]);
        heap_blocks[i] = NULL;
    }

    struct heap_stats after;
    kheap_get_stats(&after);

    if (after.used_bytes != before.used_bytes || kheap_validate() != 0)
        ok = 0;

    uint32_t failed = print_verdict(ok == 1);
    kprintf("%u blocks, freed, reused, coalesced, no leaks\n", count);
    return failed;
}

static uint32_t test_heap_aligned(void)
{
    print_dots("aligned heap allocation", 34);

    static const uint32_t aligns[] = { 64, 256, 4096 };
    uint32_t ok = 1;

    for (uint32_t i = 0; i < sizeof(aligns) / sizeof(aligns[0]); i++) {
        void *block = kmalloc_aligned(1000, aligns[i]);

        if (block == NULL || ((uintptr_t)block % aligns[i]) != 0) {
            ok = 0;
            continue;
        }

        uint8_t *bytes = block;

        for (uint32_t b = 0; b < 1000; b++)
            bytes[b] = (uint8_t)(b & 0xFF);

        for (uint32_t b = 0; b < 1000; b++) {
            if (bytes[b] != (uint8_t)(b & 0xFF)) {
                ok = 0;
                break;
            }
        }

        kfree(block);
    }

    if (kmalloc_aligned(64, 48) != NULL || kmalloc_aligned(64, 0) != NULL)
        ok = 0;

    if (kheap_validate() != 0)
        ok = 0;

    uint32_t failed = print_verdict(ok == 1);
    kprintf("64, 256 and 4096 byte alignment, bad alignments rejected\n");
    return failed;
}

static uint32_t test_mapping(void)
{
    print_dots("virtual mapping", 34);

    struct vmm_space *space = vmm_kernel_space();
    uint64_t virt = 0;
    uint32_t ok = 1;
    uint32_t refusals = 0;

    if (vmm_window_alloc("test", 3 * VMM_PAGE_SIZE, &virt) != VMM_OK) {
        uint32_t failed = print_verdict(false);
        kprintf("test window exhausted\n");
        return failed;
    }

    void *phys = pmm_alloc_pages(2);

    if (phys == NULL) {
        (void)vmm_window_free("test", virt, 3 * VMM_PAGE_SIZE);
        uint32_t failed = print_verdict(false);
        kprintf("out of physical pages\n");
        return failed;
    }

    if (vmm_map(space, virt, (uint64_t)(uintptr_t)phys, VMM_WRITE) != VMM_OK)
        ok = 0;

    if (vmm_map(space, virt + VMM_PAGE_SIZE,
                (uint64_t)(uintptr_t)phys + VMM_PAGE_SIZE, VMM_WRITE) != VMM_OK)
        ok = 0;

    *(uint64_t *)(uintptr_t)virt = 0x1122334455667788ull;

    if (*(uint64_t *)phys != 0x1122334455667788ull)
        ok = 0;

    uint64_t translated = 0;

    if (vmm_translate(space, virt, &translated) != VMM_OK ||
        translated != (uint64_t)(uintptr_t)phys)
        ok = 0;

    if (vmm_is_mapped(space, virt + 2 * VMM_PAGE_SIZE))
        ok = 0;

    if (vmm_map(space, virt, (uint64_t)(uintptr_t)phys, VMM_WRITE) != VMM_EEXIST)
        ok = 0;

    if (vmm_unmap(space, virt) != VMM_OK || vmm_is_mapped(space, virt))
        ok = 0;

    if (vmm_unmap(space, virt) != VMM_ENOTMAPPED)
        ok = 0;

    /* The guards must refuse anything outside the managed windows. */
    if (vmm_unmap(space, 0x100000) == VMM_EPERM)
        refusals++;

    if (vmm_map(space, 0x100000, (uint64_t)(uintptr_t)phys, VMM_WRITE) == VMM_EPERM)
        refusals++;

    if (vmm_unmap(space, VMM_HEAP_WINDOW_BASE) == VMM_EPERM)
        refusals++;

    if (vmm_map(space, VMM_TEST_WINDOW_BASE + VMM_TEST_WINDOW_SIZE,
                (uint64_t)(uintptr_t)phys, VMM_WRITE) == VMM_EPERM)
        refusals++;

    if (refusals != 4)
        ok = 0;

    (void)vmm_unmap(space, virt + VMM_PAGE_SIZE);
    pmm_free_pages(phys, 2);
    (void)vmm_window_free("test", virt, 3 * VMM_PAGE_SIZE);

    uint32_t failed = print_verdict(ok == 1);
    kprintf("map, translate, unmap, %u guard refusals\n", refusals);
    return failed;
}

static uint32_t test_demand_paging(void)
{
    print_dots("demand paging", 34);

    struct vmm_stats before;
    vmm_get_stats(&before);

    uint64_t virt = 0;
    uint32_t ok = 1;

    if (vmm_lazy_alloc(4, &virt) != VMM_OK) {
        uint32_t failed = print_verdict(false);
        kprintf("test window exhausted\n");
        return failed;
    }

    volatile uint64_t *words = (volatile uint64_t *)(uintptr_t)virt;

    if (words[0] != 0)
        ok = 0;

    words[0] = 0xFEEDFACECAFEBEEFull;

    if (words[0] != 0xFEEDFACECAFEBEEFull)
        ok = 0;

    if (words[3 * 512] != 0)
        ok = 0;

    struct vmm_stats after;
    vmm_get_stats(&after);

    uint64_t faults = after.faults_resolved - before.faults_resolved;

    if (faults != 2)
        ok = 0;

    if (vmm_lazy_release(virt) != VMM_OK)
        ok = 0;

    uint32_t failed = print_verdict(ok == 1);
    kprintf("%u faults resolved, pages released\n", (unsigned)faults);
    return failed;
}

static uint32_t test_dma(void)
{
    print_dots("DMA buffers", 34);

    struct dma_buffer buffer;
    uint32_t ok = 1;

    if (dma_alloc(8192, 64, &buffer) != DMA_OK) {
        uint32_t failed = print_verdict(false);
        kprintf("allocation failed\n");
        return failed;
    }

    if ((buffer.phys % 64) != 0 || buffer.virt == NULL)
        ok = 0;

    if (dma_virt_to_phys(buffer.virt) != buffer.phys)
        ok = 0;

    if (!dma_buffer_valid(&buffer))
        ok = 0;

    uint8_t *bytes = buffer.virt;

    for (uint32_t i = 0; i < 8192; i++) {
        if (bytes[i] != 0) {
            ok = 0;
            break;
        }
    }

    for (uint32_t i = 0; i < 8192; i++)
        bytes[i] = (uint8_t)(i & 0xFF);

    for (uint32_t i = 0; i < 8192; i++) {
        if (bytes[i] != (uint8_t)(i & 0xFF)) {
            ok = 0;
            break;
        }
    }

    if (dma_free(&buffer) != DMA_OK)
        ok = 0;

    if (dma_alloc(0, 64, &buffer) != DMA_EINVAL)
        ok = 0;

    if (dma_alloc(4096, 3, &buffer) != DMA_EINVAL)
        ok = 0;

    uint32_t failed = print_verdict(ok == 1);
    kprintf("8 KiB at 64-byte alignment, phys/virt mapping verified\n");
    return failed;
}

int cmd_memtest(struct shell_state *state, const struct shell_args *args)
{
    (void)state;

    uint32_t count = MEMTEST_DEFAULT_PAGES;

    if (args->count > 1) {
        uint32_t value = 0;
        const char *text = args->argv[1];

        for (const char *p = text; *p >= '0' && *p <= '9'; p++) {
            value = value * 10 + (uint32_t)(*p - '0');

            if (value > MEMTEST_MAX_PAGES)
                break;
        }

        if (value == 0) {
            kprintf("Invalid parameter - %s\n", text);
            return SHELL_CONTINUE;
        }

        count = value;
    }

    if (count > MEMTEST_MAX_PAGES)
        count = MEMTEST_MAX_PAGES;

    kprintf("Memory self test (%u pages per round)\n\n", count);

    struct pmm_stats pmm_before;
    struct vmm_stats vmm_before;
    struct heap_stats heap_before;

    pmm_get_stats(&pmm_before);
    vmm_get_stats(&vmm_before);
    kheap_get_stats(&heap_before);

    uint32_t failures = 0;

    failures += test_page_allocation(count);
    failures += test_contiguous();
    failures += test_heap(count);
    failures += test_heap_aligned();
    failures += test_mapping();
    failures += test_demand_paging();
    failures += test_dma();

    struct pmm_stats pmm_after;
    struct vmm_stats vmm_after;
    struct heap_stats heap_after;

    pmm_get_stats(&pmm_after);
    vmm_get_stats(&vmm_after);
    kheap_get_stats(&heap_after);

    uint64_t tables = vmm_after.table_pages - vmm_before.table_pages;
    uint64_t heap_pages = (heap_after.total_bytes - heap_before.total_bytes) /
                          PMM_PAGE_SIZE;
    bool leak_free = pmm_before.free_pages ==
                     pmm_after.free_pages + tables + heap_pages;

    kprintf("\n");
    print_dots("leak check", 34);

    if (leak_free)
        kprintf("PASS no leaks (%u page table pages, %u heap pages)\n",
                (unsigned)tables, (unsigned)heap_pages);
    else
        kprintf("FAIL %u pages lost\n",
                (unsigned)(pmm_before.free_pages - pmm_after.free_pages));

    if (!leak_free)
        failures++;

    kprintf("\nMemory self test: %s (%u failures)\n",
            failures == 0 ? "PASS" : "FAIL", failures);

    return SHELL_CONTINUE;
}
