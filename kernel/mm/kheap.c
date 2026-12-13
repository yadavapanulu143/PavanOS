#include <kheap.h>

#include <pmm.h>
#include <stdint.h>
#include <vmm.h>

static struct heap kernel_heap;
static bool kheap_ready;

/* Map `bytes` more at the end of the arena. Called by the heap allocator. */
static int kheap_grow(void *context, uint64_t bytes)
{
    struct heap *heap = (struct heap *)context;

    if (heap == NULL || bytes == 0 || (bytes % VMM_PAGE_SIZE) != 0)
        return -1;

    uint64_t base = (uint64_t)(uintptr_t)(heap->base + heap->size);
    uint64_t pages = bytes / VMM_PAGE_SIZE;
    struct vmm_space *space = vmm_kernel_space();
    uint64_t mapped = 0;

    for (; mapped < pages; mapped++) {
        void *page = pmm_alloc_pages(1);

        if (page == NULL)
            break;

        if (vmm_map(space, base + mapped * VMM_PAGE_SIZE,
                    (uint64_t)(uintptr_t)page, VMM_WRITE | VMM_NX) != VMM_OK) {
            pmm_free_pages(page, 1);
            break;
        }
    }

    if (mapped != pages) {
        for (uint64_t i = 0; i < mapped; i++) {
            uint64_t virt = base + i * VMM_PAGE_SIZE;
            uint64_t phys = 0;

            if (vmm_translate(space, virt, &phys) == VMM_OK)
                pmm_free_pages((void *)(uintptr_t)phys, 1);

            (void)vmm_unmap(space, virt);
        }

        return -1;
    }

    return 0;
}

int kheap_init(void)
{
    uint64_t base;

    if (vmm_window_alloc("heap", VMM_HEAP_WINDOW_SIZE, &base) != VMM_OK)
        return -1;

    heap_init(&kernel_heap, (void *)(uintptr_t)base, 0, VMM_HEAP_WINDOW_SIZE,
              kheap_grow, &kernel_heap);

    if (!heap_reserve(&kernel_heap, KHEAP_INITIAL_RESERVE))
        return -1;

    kheap_ready = true;
    return 0;
}

void *kmalloc(size_t size)
{
    if (!kheap_ready)
        return NULL;

    return heap_alloc(&kernel_heap, size);
}

void *kzalloc(size_t size)
{
    if (!kheap_ready)
        return NULL;

    return heap_calloc(&kernel_heap, 1, size);
}

void *kmalloc_aligned(size_t size, size_t align)
{
    if (!kheap_ready)
        return NULL;

    return heap_alloc_aligned(&kernel_heap, size, align);
}

void kfree(void *pointer)
{
    if (!kheap_ready)
        return;

    heap_free(&kernel_heap, pointer);
}

bool kheap_owns(const void *pointer)
{
    return kheap_ready && heap_owns(&kernel_heap, pointer);
}

uint64_t kheap_block_size(const void *pointer)
{
    if (!kheap_ready)
        return 0;

    return heap_block_size(&kernel_heap, pointer);
}

uint32_t kheap_validate(void)
{
    if (!kheap_ready)
        return 1;

    return heap_validate(&kernel_heap);
}

void kheap_get_stats(struct heap_stats *out)
{
    if (out == NULL)
        return;

    if (!kheap_ready) {
        for (size_t i = 0; i < sizeof(*out); i++)
            ((uint8_t *)out)[i] = 0;
        return;
    }

    heap_get_stats(&kernel_heap, out);
}
