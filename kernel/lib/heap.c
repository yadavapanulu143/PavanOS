#include <heap.h>

#define HEAP_BLOCK_MAGIC 0x5048414Eu    /* "PHAN" */
#define HEAP_BLOCK_HEADER 32u
#define HEAP_FLAG_FREE 0x1u

struct heap_block {
    uint32_t size;              /* payload bytes, excluding this header */
    uint32_t flags;
    struct heap_block *next;
    struct heap_block *prev;
    uint64_t magic;
};

_Static_assert(sizeof(struct heap_block) == HEAP_BLOCK_HEADER,
               "heap header must be 32 bytes so payloads stay 16-byte aligned");

static uint8_t *block_payload(const struct heap_block *block)
{
    return (uint8_t *)(uintptr_t)block + HEAP_BLOCK_HEADER;
}

static struct heap_block *block_from_payload(const void *payload)
{
    return (struct heap_block *)(void *)((uint8_t *)payload - HEAP_BLOCK_HEADER);
}

static bool align_up(uint64_t value, uint64_t align, uint64_t *out)
{
    if (align == 0 || (align & (align - 1)) != 0)
        return false;

    if (value > UINT64_MAX - (align - 1))
        return false;

    *out = (value + align - 1) & ~(align - 1);
    return true;
}

static void block_init(struct heap_block *block, uint64_t size, uint32_t flags)
{
    block->size = (uint32_t)size;
    block->flags = flags;
    block->next = NULL;
    block->prev = NULL;
    block->magic = HEAP_BLOCK_MAGIC;
}

static bool block_valid(const struct heap_block *block)
{
    return block != NULL && block->magic == HEAP_BLOCK_MAGIC;
}

static bool block_free(const struct heap_block *block)
{
    return (block->flags & HEAP_FLAG_FREE) != 0;
}

/* Both blocks must be free; b keeps its address and absorbs the next block. */
static void merge_next(struct heap *heap, struct heap_block *block)
{
    (void)heap;

    struct heap_block *next = block->next;

    if (next == NULL)
        return;

    block->size += HEAP_BLOCK_HEADER + next->size;
    block->next = next->next;

    if (block->next != NULL)
        block->next->prev = block;

    next->magic = 0;
}

/* Split `block` so that it keeps `payload` bytes and a free block with the
 * remainder follows it. */
static struct heap_block *split_block(struct heap *heap, struct heap_block *block,
                                      uint64_t payload)
{
    (void)heap;

    struct heap_block *rest = (struct heap_block *)(void *)
        (block_payload(block) + payload);

    block_init(rest, block->size - payload - HEAP_BLOCK_HEADER, HEAP_FLAG_FREE);
    rest->next = block->next;
    rest->prev = block;

    if (rest->next != NULL)
        rest->next->prev = rest;

    block->next = rest;
    block->size = (uint32_t)payload;
    return rest;
}

static struct heap_block *find_fit(struct heap *heap, uint64_t need)
{
    for (struct heap_block *block = heap->head; block != NULL; block = block->next) {
        if (block_free(block) && block->size >= need)
            return block;
    }

    return NULL;
}

void heap_init(struct heap *heap, void *base, uint64_t size, uint64_t max,
               heap_grow_fn grow, void *context)
{
    if (heap == NULL)
        return;

    heap->base = (uint8_t *)base;
    heap->size = 0;
    heap->max = max;
    heap->head = NULL;
    heap->grow = grow;
    heap->context = context;

    for (size_t i = 0; i < sizeof(heap->counters); i++)
        ((uint8_t *)&heap->counters)[i] = 0;

    if (base == NULL || size < HEAP_BLOCK_HEADER + HEAP_ALIGN || max < size)
        return;

    heap->size = size;
    heap->head = (struct heap_block *)(void *)base;
    block_init(heap->head, size - HEAP_BLOCK_HEADER, HEAP_FLAG_FREE);
}

bool heap_reserve(struct heap *heap, uint64_t need)
{
    if (heap->grow == NULL || heap->size >= heap->max)
        return false;

    uint64_t want = need + HEAP_BLOCK_HEADER;

    if (want < HEAP_MIN_GROW)
        want = HEAP_MIN_GROW;

    uint64_t rounded;

    if (!align_up(want, 4096, &rounded))
        return false;

    want = rounded;

    if (want > heap->max - heap->size)
        want = heap->max - heap->size;

    if (want < need + HEAP_BLOCK_HEADER)
        return false;

    if (heap->grow(heap->context, want) != 0)
        return false;

    uint64_t offset = heap->size;

    heap->size += want;

    struct heap_block *block = (struct heap_block *)(void *)(heap->base + offset);
    block_init(block, want - HEAP_BLOCK_HEADER, HEAP_FLAG_FREE);

    if (heap->head == NULL) {
        heap->head = block;
    } else {
        struct heap_block *tail = heap->head;

        while (tail->next != NULL)
            tail = tail->next;

        tail->next = block;
        block->prev = tail;

        if (block_free(tail))
            merge_next(heap, tail);
    }

    heap->counters.grows++;
    return true;
}

void *heap_alloc(struct heap *heap, uint64_t size)
{
    if (heap == NULL || size == 0) {
        if (heap != NULL)
            heap->counters.failed_allocs++;
        return NULL;
    }

    uint64_t need;

    if (!align_up(size, HEAP_ALIGN, &need) || need == 0) {
        heap->counters.failed_allocs++;
        return NULL;
    }

    for (;;) {
        struct heap_block *block = find_fit(heap, need);

        if (block != NULL) {
            if (block->size >= need + HEAP_BLOCK_HEADER + HEAP_ALIGN)
                split_block(heap, block, need);

            block->flags &= ~HEAP_FLAG_FREE;
            heap->counters.alloc_calls++;
            return block_payload(block);
        }

        if (!heap_reserve(heap, need)) {
            heap->counters.failed_allocs++;
            return NULL;
        }
    }
}

void *heap_alloc_aligned(struct heap *heap, uint64_t size, uint64_t align)
{
    if (heap == NULL || size == 0 || align == 0 || (align & (align - 1)) != 0) {
        if (heap != NULL)
            heap->counters.failed_allocs++;
        return NULL;
    }

    if (align <= HEAP_ALIGN)
        return heap_alloc(heap, size);

    if (size > UINT64_MAX - align - 2 * HEAP_BLOCK_HEADER) {
        heap->counters.failed_allocs++;
        return NULL;
    }

    /* Room for the payload, the worst case alignment gap (align + 32) and the
     * header that the prefix split inserts. */
    uint8_t *raw = heap_alloc(heap, size + align + 2 * HEAP_BLOCK_HEADER);

    if (raw == NULL)
        return NULL;

    uintptr_t start = (uintptr_t)raw;
    uintptr_t mask = (uintptr_t)align - 1;
    uintptr_t aligned = (start + HEAP_BLOCK_HEADER + HEAP_ALIGN + mask) & ~mask;
    struct heap_block *block = block_from_payload(raw);

    /* Split off the unaligned prefix as its own free block. The new block
     * header sits at `aligned - HEADER`, so its payload starts exactly at the
     * requested alignment. */
    if (aligned != start) {
        struct heap_block *rest =
            split_block(heap, block,
                        (uint64_t)(aligned - start) - HEAP_BLOCK_HEADER);

        block->flags |= HEAP_FLAG_FREE;

        if (block->prev != NULL && block_free(block->prev))
            merge_next(heap, block->prev);

        block = rest;
        block->flags &= ~HEAP_FLAG_FREE;
    }

    if (block->size >= size + HEAP_BLOCK_HEADER + HEAP_ALIGN) {
        struct heap_block *tail = split_block(heap, block, size);

        if (tail->next != NULL && block_free(tail->next))
            merge_next(heap, tail);
    }

    return block_payload(block);
}

void *heap_calloc(struct heap *heap, uint64_t count, uint64_t size)
{
    if (count != 0 && size > UINT64_MAX / count)
        return NULL;

    uint64_t total = count * size;

    if (total == 0)
        return NULL;

    uint8_t *memory = heap_alloc(heap, total);

    if (memory == NULL)
        return NULL;

    for (uint64_t i = 0; i < total; i++)
        memory[i] = 0;

    return memory;
}

void heap_free(struct heap *heap, void *pointer)
{
    if (heap == NULL || pointer == NULL)
        return;

    if (!heap_owns(heap, pointer)) {
        heap->counters.corrupt_frees++;
        return;
    }

    struct heap_block *block = block_from_payload(pointer);

    if (!block_valid(block) || block_free(block)) {
        heap->counters.corrupt_frees++;
        return;
    }

    block->flags |= HEAP_FLAG_FREE;

    if (block->next != NULL && block_free(block->next))
        merge_next(heap, block);

    if (block->prev != NULL && block_free(block->prev))
        merge_next(heap, block->prev);

    heap->counters.free_calls++;
}

bool heap_owns(const struct heap *heap, const void *pointer)
{
    if (heap == NULL || pointer == NULL || heap->size < HEAP_BLOCK_HEADER)
        return false;

    uintptr_t value = (uintptr_t)pointer;
    uintptr_t base = (uintptr_t)heap->base;

    return value >= base + HEAP_BLOCK_HEADER && value < base + heap->size;
}

uint64_t heap_block_size(const struct heap *heap, const void *pointer)
{
    if (!heap_owns(heap, pointer))
        return 0;

    const struct heap_block *block = block_from_payload(pointer);

    if (!block_valid(block))
        return 0;

    return block->size;
}

void heap_get_stats(const struct heap *heap, struct heap_stats *out)
{
    if (out == NULL)
        return;

    *out = heap->counters;
    out->total_bytes = heap->size;
    out->used_bytes = 0;
    out->free_bytes = 0;
    out->blocks = 0;
    out->free_blocks = 0;
    out->largest_free = 0;

    for (const struct heap_block *block = heap->head; block != NULL;
         block = block->next) {
        out->blocks++;

        if (block_free(block)) {
            out->free_blocks++;
            out->free_bytes += block->size + HEAP_BLOCK_HEADER;

            if (block->size > out->largest_free)
                out->largest_free = block->size;
        } else {
            out->used_bytes += block->size + HEAP_BLOCK_HEADER;
        }
    }
}

uint32_t heap_validate(const struct heap *heap)
{
    uint32_t problems = 0;
    uint64_t total = 0;
    const struct heap_block *previous = NULL;

    if (heap == NULL)
        return 1;

    for (const struct heap_block *block = heap->head; block != NULL;
         block = block->next) {
        if (block->magic != HEAP_BLOCK_MAGIC)
            return problems + 1;

        if (block->prev != previous)
            problems++;

        if (previous != NULL && previous->next != block)
            problems++;

        if (previous != NULL && block_free(previous) && block_free(block))
            problems++;     /* adjacent free blocks should have been merged */

        uint64_t bytes = (uint64_t)block->size + HEAP_BLOCK_HEADER;

        if (total + bytes > heap->size)
            return problems + 1;

        total += bytes;
        previous = block;
    }

    if (total != heap->size)
        problems++;

    return problems;
}
