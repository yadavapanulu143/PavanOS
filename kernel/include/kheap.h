#ifndef PAVANOS_KHEAP_H
#define PAVANOS_KHEAP_H

#include <heap.h>
#include <stdbool.h>
#include <stddef.h>

/*
 * Kernel heap.
 *
 * kmalloc()/kfree() are backed by the heap allocator running inside the VMM
 * heap window: the arena starts empty and grows a page at a time by mapping
 * fresh physical pages, so the kernel can allocate memory without reserving a
 * fixed block at boot. Heap memory is not guaranteed to be physically
 * contiguous; use dma_alloc() when a device needs that.
 */

#define KHEAP_INITIAL_RESERVE (64u * 1024u)

int kheap_init(void);
void *kmalloc(size_t size);
void *kzalloc(size_t size);
void *kmalloc_aligned(size_t size, size_t align);
void kfree(void *pointer);

bool kheap_owns(const void *pointer);
uint64_t kheap_block_size(const void *pointer);
uint32_t kheap_validate(void);
void kheap_get_stats(struct heap_stats *out);

#endif
