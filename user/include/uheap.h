#ifndef PAVANOS_UHEAP_H
#define PAVANOS_UHEAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Per-process heap allocator.
 *
 * The heap is one contiguous arena that starts at a fixed user address and is
 * backed lazily by SYS_HEAP_GROW.  The allocator keeps boundary tags (size and
 * previous size) around every block, so freeing a block merges it with a free
 * neighbour on either side and no free block ever touches another one.  A
 * doubly linked free list makes first-fit allocation and removal O(1) after
 * the search.
 *
 * Allocation is first fit, splitting when the remainder can hold a minimal
 * block.  There is no per-size bucket, no trimming and no page release: a heap
 * only grows, and all of it is returned when the process exits.  That keeps
 * the code small and predictable, which matters more here than throughput.
 *
 * Every pointer is validated before it is touched, so free() on a random
 * pointer, a double free and a stale aligned pointer are ignored and counted
 * instead of corrupting the arena.
 */

#define UHEAP_PAGE_SIZE     4096u
#define UHEAP_ALIGN         16u
#define UHEAP_MIN_PAYLOAD   16u
#define UHEAP_MIN_GROW_PAGES 8u

#define UHEAP_FREE 0u
#define UHEAP_USED 1u

struct uheap_block {
    uint64_t size;          /* whole block, header included */
    uint64_t prev_size;     /* previous block size, 0 for the first */
    uint64_t user_size;     /* bytes the caller asked for */
    uint64_t magic;
    uint64_t state;         /* UHEAP_FREE or UHEAP_USED */
    uint64_t reserved;
    struct uheap_block *next_free;
    struct uheap_block *prev_free;
};

struct uheap_align_prefix {
    uint64_t magic;
    uint64_t block;
};

/* Grow the arena by `pages` and report the new total.  Returns 0 on success,
 * a negative SYS_* code on failure. */
typedef long (*uheap_grow_fn)(void *context, unsigned long pages,
                              unsigned long *new_total);

struct uheap {
    uint64_t base;
    uint64_t committed;     /* bytes currently backed by mapped pages */
    uint64_t max_bytes;
    uint64_t page_size;
    uheap_grow_fn grow;
    void *context;
    struct uheap_block *free_list;

    uint64_t used_bytes;    /* payload bytes currently handed out */
    uint64_t peak_bytes;
    uint64_t alloc_calls;
    uint64_t free_calls;
    uint64_t grow_calls;
    uint64_t grow_failures;
    uint64_t invalid_frees;
    uint64_t double_frees;
    bool initialized;
};

void uheap_init(struct uheap *heap, uint64_t base, uint64_t max_bytes,
                uheap_grow_fn grow, void *context);

void *uheap_alloc(struct uheap *heap, size_t size);
void *uheap_calloc(struct uheap *heap, size_t count, size_t size);
void *uheap_realloc(struct uheap *heap, void *ptr, size_t size);
void *uheap_aligned_alloc(struct uheap *heap, size_t alignment, size_t size);
void uheap_free(struct uheap *heap, void *ptr);

bool uheap_contains(const struct uheap *heap, const void *ptr);
bool uheap_check(const struct uheap *heap);

uint64_t uheap_used(const struct uheap *heap);
uint64_t uheap_committed(const struct uheap *heap);
uint64_t uheap_peak(const struct uheap *heap);

#endif
