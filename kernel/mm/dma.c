#include <dma.h>

#include <kstring.h>
#include <pmm.h>
#include <vmm.h>

static struct dma_stats stats;

void dma_init(void)
{
    for (size_t i = 0; i < sizeof(stats); i++)
        ((uint8_t *)&stats)[i] = 0;
}

static bool power_of_two(uint64_t value)
{
    return value != 0 && (value & (value - 1)) == 0;
}

static void release(struct dma_buffer *buffer)
{
    uint64_t bytes = (uint64_t)buffer->pages * VMM_PAGE_SIZE;

    (void)vmm_unmap_range(vmm_kernel_space(), (uint64_t)(uintptr_t)buffer->virt,
                          buffer->pages);
    (void)vmm_window_free("dma", (uint64_t)(uintptr_t)buffer->virt, bytes);
    pmm_free_pages((void *)(uintptr_t)buffer->phys, buffer->pages);

    if (stats.buffers > 0)
        stats.buffers--;

    if (stats.bytes >= bytes)
        stats.bytes -= bytes;

    if (stats.pages >= buffer->pages)
        stats.pages -= buffer->pages;
}

int dma_alloc(uint64_t size, uint64_t align, struct dma_buffer *out)
{
    if (out == NULL)
        return DMA_EINVAL;

    for (size_t i = 0; i < sizeof(*out); i++)
        ((uint8_t *)out)[i] = 0;

    if (size == 0 || size > DMA_MAX_SIZE)
        return DMA_EINVAL;

    if (!power_of_two(align) || align < DMA_MIN_ALIGN || align > DMA_MAX_ALIGN)
        return DMA_EINVAL;

    uint64_t pages = (size + VMM_PAGE_SIZE - 1) / VMM_PAGE_SIZE;
    uint64_t bytes = pages * VMM_PAGE_SIZE;
    uint64_t phys_align = align < VMM_PAGE_SIZE ? VMM_PAGE_SIZE : align;

    void *memory = pmm_alloc_pages_aligned(pages, phys_align);

    if (memory == NULL) {
        stats.failed_allocs++;
        return DMA_ENOMEM;
    }

    uint64_t virt;

    if (vmm_window_alloc("dma", bytes, &virt) != VMM_OK) {
        pmm_free_pages(memory, pages);
        stats.failed_allocs++;
        return DMA_ENOMEM;
    }

    int rc = vmm_map_range(vmm_kernel_space(), virt, (uint64_t)(uintptr_t)memory,
                           pages, VMM_WRITE | VMM_PCD | VMM_PWT | VMM_NX);

    if (rc != VMM_OK) {
        (void)vmm_window_free("dma", virt, bytes);
        pmm_free_pages(memory, pages);
        stats.failed_allocs++;
        return rc == VMM_ENOMEM ? DMA_ENOMEM : DMA_EINVAL;
    }

    uint8_t *cpu = (uint8_t *)(uintptr_t)virt;

    for (uint64_t i = 0; i < bytes; i++)
        cpu[i] = 0;

    out->virt = cpu;
    out->phys = (uint64_t)(uintptr_t)memory;
    out->size = bytes;
    out->align = align;
    out->pages = (uint32_t)pages;
    out->in_use = true;

    stats.buffers++;
    stats.bytes += bytes;
    stats.pages += pages;
    stats.alloc_calls++;

    if (bytes > stats.largest)
        stats.largest = bytes;

    return DMA_OK;
}

int dma_free(struct dma_buffer *buffer)
{
    if (buffer == NULL || !buffer->in_use)
        return DMA_EINVAL;

    release(buffer);
    stats.free_calls++;

    for (size_t i = 0; i < sizeof(*buffer); i++)
        ((uint8_t *)buffer)[i] = 0;

    return DMA_OK;
}

uint64_t dma_virt_to_phys(const void *virt)
{
    uint64_t phys = 0;

    if (vmm_translate(vmm_kernel_space(), (uint64_t)(uintptr_t)virt, &phys) != VMM_OK)
        return 0;

    return phys;
}

bool dma_buffer_valid(const struct dma_buffer *buffer)
{
    if (buffer == NULL || !buffer->in_use || buffer->virt == NULL)
        return false;

    if ((buffer->phys % VMM_PAGE_SIZE) != 0)
        return false;

    return dma_virt_to_phys(buffer->virt) == buffer->phys;
}

void dma_get_stats(struct dma_stats *out)
{
    if (out != NULL)
        *out = stats;
}

const char *dma_status_string(int status)
{
    switch (status) {
    case DMA_OK:
        return "ok";
    case DMA_EINVAL:
        return "invalid request";
    case DMA_ENOMEM:
        return "out of DMA capable memory";
    case DMA_ENOTREADY:
        return "DMA allocator not ready";
    case DMA_EBUSY:
        return "buffer already freed";
    default:
        return "unknown error";
    }
}
