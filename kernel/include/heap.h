#ifndef PAVANOS_HEAP_H
#define PAVANOS_HEAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Boundary-tag heap allocator.
 *
 * The arena is a contiguous virtual range that can grow at the end through a
 * callback (the kernel maps more pages, host tests extend a static buffer).
 * Blocks carry a 32-byte header, payloads are 16-byte aligned, and free
 * neighbours are merged immediately, so a long run of allocations and frees
 * does not fragment the arena.
 */

#define HEAP_ALIGN 16u
#define HEAP_MIN_GROW 65536u

enum {
    HEAP_OK = 0,
    HEAP_ENOMEM = -1,
    HEAP_EINVAL = -2,
};

struct heap_block;

struct heap_stats {
    uint64_t total_bytes;    /* bytes currently mapped */
    uint64_t used_bytes;     /* allocated payload + headers */
    uint64_t free_bytes;
    uint64_t blocks;
    uint64_t free_blocks;
    uint64_t largest_free;   /* largest free payload */
    uint64_t alloc_calls;
    uint64_t free_calls;
    uint64_t failed_allocs;
    uint64_t corrupt_frees;
    uint64_t grows;
};

/* Map `bytes` more at heap->base + heap->size. Return 0 on success. */
typedef int (*heap_grow_fn)(void *context, uint64_t bytes);

struct heap {
    uint8_t *base;
    uint64_t size;
    uint64_t max;
    struct heap_block *head;
    heap_grow_fn grow;
    void *context;
    struct heap_stats counters;
};

void heap_init(struct heap *heap, void *base, uint64_t size, uint64_t max,
               heap_grow_fn grow, void *context);

void *heap_alloc(struct heap *heap, uint64_t size);
void *heap_alloc_aligned(struct heap *heap, uint64_t size, uint64_t align);
void *heap_calloc(struct heap *heap, uint64_t count, uint64_t size);
void heap_free(struct heap *heap, void *pointer);

/* Map at least `bytes` of additional payload space at the end of the arena. */
bool heap_reserve(struct heap *heap, uint64_t bytes);

bool heap_owns(const struct heap *heap, const void *pointer);
uint64_t heap_block_size(const struct heap *heap, const void *pointer);

void heap_get_stats(const struct heap *heap, struct heap_stats *out);

/* Walk the block list and count inconsistencies (0 = healthy). */
uint32_t heap_validate(const struct heap *heap);

#endif
