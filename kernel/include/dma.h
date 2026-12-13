#ifndef PAVANOS_DMA_H
#define PAVANOS_DMA_H

#include <stdbool.h>
#include <stdint.h>

/*
 * DMA buffer allocator.
 *
 * Built for the USB host controllers that come next: a device needs memory it
 * can reach by physical address, it usually wants the buffer to be physically
 * contiguous and aligned (64-byte or page alignment for queue rings and
 * transfer descriptors), and the CPU must not sit on stale cache lines.
 *
 * dma_alloc() therefore:
 *   - reserves physically contiguous pages from the PMM,
 *   - reserves a page range in the DMA window,
 *   - maps it with PCD/PWT set (uncached, write-through),
 *   - zeroes it so a device never sees stale data,
 *   - reports both the virtual and the physical address.
 */

#define DMA_MIN_ALIGN 8u
#define DMA_MAX_ALIGN 65536u
#define DMA_MAX_SIZE (16u * 1024 * 1024)

enum {
    DMA_OK = 0,
    DMA_EINVAL = -1,
    DMA_ENOMEM = -2,
    DMA_ENOTREADY = -3,
    DMA_EBUSY = -4,
};

struct dma_buffer {
    void *virt;
    uint64_t phys;
    uint64_t size;      /* bytes requested, rounded up to whole pages */
    uint64_t align;
    uint32_t pages;
    bool in_use;
};

struct dma_stats {
    uint64_t buffers;       /* buffers currently allocated */
    uint64_t bytes;         /* bytes currently mapped */
    uint64_t pages;
    uint64_t alloc_calls;
    uint64_t free_calls;
    uint64_t failed_allocs;
    uint64_t largest;       /* largest buffer ever handed out */
};

void dma_init(void);

/* `align` must be a power of two between DMA_MIN_ALIGN and DMA_MAX_ALIGN. */
int dma_alloc(uint64_t size, uint64_t align, struct dma_buffer *out);
int dma_free(struct dma_buffer *buffer);

uint64_t dma_virt_to_phys(const void *virt);
bool dma_buffer_valid(const struct dma_buffer *buffer);
void dma_get_stats(struct dma_stats *out);
const char *dma_status_string(int status);

#endif
