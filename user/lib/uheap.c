/* Per-process heap allocator; see <uheap.h> for the design and contracts. */

#include <uheap.h>

#include <umemory.h>

#define UHEAP_MAGIC       0x504156414E484541ull   /* "PAVANHEA" */
#define UHEAP_ALIGN_MAGIC 0x504156414E48414Cull   /* "PAVANHAL" */
#define UHEAP_MIN_BLOCK   (sizeof(struct uheap_block) + UHEAP_MIN_PAYLOAD)

static uint64_t align_up(uint64_t value, uint64_t alignment)
{
    return (value + alignment - 1u) & ~(alignment - 1u);
}

static struct uheap_block *block_next(const struct uheap *heap,
                                      const struct uheap_block *block)
{
    uint64_t end = (uint64_t)(uintptr_t)block + block->size;
    uint64_t limit = heap->base + heap->committed;

    if (end >= limit)
        return NULL;

    return (struct uheap_block *)(uintptr_t)end;
}

static struct uheap_block *block_prev(const struct uheap *heap,
                                      const struct uheap_block *block)
{
    uint64_t address = (uint64_t)(uintptr_t)block;

    if (block->prev_size == 0 || block->prev_size > address - heap->base)
        return NULL;

    struct uheap_block *prev =
        (struct uheap_block *)(uintptr_t)(address - block->prev_size);

    if (prev->magic != UHEAP_MAGIC || prev->size != block->prev_size)
        return NULL;

    return prev;
}

static bool block_valid(const struct uheap *heap,
                        const struct uheap_block *block)
{
    if (block == NULL)
        return false;

    uint64_t address = (uint64_t)(uintptr_t)block;
    uint64_t limit = heap->base + heap->committed;

    if (address < heap->base || address >= limit)
        return false;

    if ((address & (UHEAP_ALIGN - 1u)) != 0)
        return false;

    if (block->magic != UHEAP_MAGIC)
        return false;

    if (block->size < UHEAP_MIN_BLOCK || (block->size % UHEAP_ALIGN) != 0)
        return false;

    if (block->size > limit - address)
        return false;

    return block->state == UHEAP_FREE || block->state == UHEAP_USED;
}

static void free_list_push(struct uheap *heap, struct uheap_block *block)
{
    block->next_free = heap->free_list;
    block->prev_free = NULL;

    if (heap->free_list != NULL)
        heap->free_list->prev_free = block;

    heap->free_list = block;
}

static void free_list_remove(struct uheap *heap, struct uheap_block *block)
{
    if (block->prev_free != NULL)
        block->prev_free->next_free = block->next_free;
    else
        heap->free_list = block->next_free;

    if (block->next_free != NULL)
        block->next_free->prev_free = block->prev_free;

    block->next_free = NULL;
    block->prev_free = NULL;
}

static void merge_with_next(struct uheap *heap, struct uheap_block *block)
{
    struct uheap_block *next = block_next(heap, block);

    if (next == NULL || next->state != UHEAP_FREE)
        return;

    free_list_remove(heap, next);
    block->size += next->size;

    struct uheap_block *after = block_next(heap, block);

    if (after != NULL)
        after->prev_size = block->size;
}

/* Mark a block free and merge it with both neighbours.  The caller must have
 * removed it from the free list if it was linked there. */
static void add_free_block(struct uheap *heap, struct uheap_block *block)
{
    block->state = UHEAP_FREE;
    block->next_free = NULL;
    block->prev_free = NULL;

    struct uheap_block *prev = block_prev(heap, block);

    if (prev != NULL && prev->state == UHEAP_FREE) {
        prev->size += block->size;

        struct uheap_block *after = block_next(heap, prev);

        if (after != NULL)
            after->prev_size = prev->size;

        merge_with_next(heap, prev);
        return;
    }

    free_list_push(heap, block);
    merge_with_next(heap, block);
}

static struct uheap_block *last_block(const struct uheap *heap)
{
    if (heap->committed == 0)
        return NULL;

    struct uheap_block *block =
        (struct uheap_block *)(uintptr_t)heap->base;

    for (;;) {
        struct uheap_block *next = block_next(heap, block);

        if (next == NULL)
            return block;

        block = next;
    }
}

static bool grow_heap(struct uheap *heap, uint64_t minimum)
{
    if (heap->grow == NULL || minimum == 0)
        return false;

    uint64_t remaining = heap->max_bytes - heap->committed;

    if (minimum > remaining)
        return false;

    uint64_t bytes = align_up(minimum, heap->page_size);
    uint64_t minimum_chunk = (uint64_t)UHEAP_MIN_GROW_PAGES * heap->page_size;

    if (bytes < minimum_chunk)
        bytes = minimum_chunk;

    if (bytes > remaining)
        bytes = remaining;

    uint64_t pages = bytes / heap->page_size;

    if (pages == 0)
        return false;

    unsigned long new_total = 0;
    long rc = heap->grow(heap->context, (unsigned long)pages, &new_total);

    heap->grow_calls++;

    if (rc != 0) {
        heap->grow_failures++;
        return false;
    }

    uint64_t old_committed = heap->committed;

    if (new_total > heap->max_bytes / heap->page_size) {
        heap->grow_failures++;
        return false;
    }

    uint64_t new_committed = (uint64_t)new_total * heap->page_size;

    if (new_total == 0 || new_committed <= old_committed ||
        new_committed > heap->max_bytes ||
        new_committed < old_committed + pages * heap->page_size) {
        heap->grow_failures++;
        return false;
    }

    struct uheap_block *previous = last_block(heap);
    struct uheap_block *block =
        (struct uheap_block *)(uintptr_t)(heap->base + old_committed);

    heap->committed = new_committed;

    block->size = new_committed - old_committed;
    block->prev_size = previous != NULL ? previous->size : 0;
    block->user_size = 0;
    block->magic = UHEAP_MAGIC;
    block->state = UHEAP_FREE;
    block->reserved = 0;
    block->next_free = NULL;
    block->prev_free = NULL;

    add_free_block(heap, block);
    return true;
}

static struct uheap_block *find_fit(struct uheap *heap, uint64_t total)
{
    for (struct uheap_block *block = heap->free_list; block != NULL;
         block = block->next_free) {
        if (!block_valid(heap, block) || block->state != UHEAP_FREE)
            continue;

        if (block->size >= total)
            return block;
    }

    return NULL;
}

static void split_tail(struct uheap *heap, struct uheap_block *block,
                       uint64_t total)
{
    struct uheap_block *rest =
        (struct uheap_block *)(uintptr_t)((uint64_t)(uintptr_t)block + total);

    rest->size = block->size - total;
    rest->prev_size = total;
    rest->user_size = 0;
    rest->magic = UHEAP_MAGIC;
    rest->state = UHEAP_FREE;
    rest->reserved = 0;
    rest->next_free = NULL;
    rest->prev_free = NULL;

    block->size = total;

    struct uheap_block *after = block_next(heap, rest);

    if (after != NULL)
        after->prev_size = rest->size;

    free_list_push(heap, rest);
    merge_with_next(heap, rest);
}

static void *take_block(struct uheap *heap, struct uheap_block *block,
                        uint64_t total, size_t requested)
{
    free_list_remove(heap, block);

    if (block->size - total >= UHEAP_MIN_BLOCK)
        split_tail(heap, block, total);

    block->state = UHEAP_USED;
    block->user_size = requested;
    block->next_free = NULL;
    block->prev_free = NULL;

    heap->alloc_calls++;
    heap->used_bytes += requested;

    if (heap->used_bytes > heap->peak_bytes)
        heap->peak_bytes = heap->used_bytes;

    return (void *)(uintptr_t)((uint64_t)(uintptr_t)block +
                               sizeof(struct uheap_block));
}

/* Resolve a caller pointer to its block, or NULL when it is not one of ours.
 * Aligned allocations store a prefix immediately before the returned pointer. */
static struct uheap_block *block_from_pointer(struct uheap *heap, void *ptr)
{
    uint64_t address = (uint64_t)(uintptr_t)ptr;

    if (address < heap->base || address >= heap->base + heap->committed)
        return NULL;

    struct uheap_block *block =
        (struct uheap_block *)(uintptr_t)(address - sizeof(*block));

    if (block_valid(heap, block) &&
        (uint64_t)(uintptr_t)block + sizeof(*block) == address)
        return block;

    if (address < heap->base + sizeof(struct uheap_align_prefix))
        return NULL;

    const struct uheap_align_prefix *prefix =
        (const struct uheap_align_prefix *)(uintptr_t)
            (address - sizeof(struct uheap_align_prefix));

    if (prefix->magic != UHEAP_ALIGN_MAGIC)
        return NULL;

    struct uheap_block *aligned = (struct uheap_block *)(uintptr_t)prefix->block;

    if (!block_valid(heap, aligned))
        return NULL;

    uint64_t payload = (uint64_t)(uintptr_t)aligned +
                       sizeof(struct uheap_block);
    uint64_t end = (uint64_t)(uintptr_t)aligned + aligned->size;

    if (address < payload + sizeof(struct uheap_align_prefix) || address >= end)
        return NULL;

    return aligned;
}

/* ---------------------------------------------------------------- api ----- */

void uheap_init(struct uheap *heap, uint64_t base, uint64_t max_bytes,
                uheap_grow_fn grow, void *context)
{
    if (heap == NULL)
        return;

    memset(heap, 0, sizeof(*heap));
    heap->base = base;
    heap->page_size = UHEAP_PAGE_SIZE;
    heap->max_bytes = max_bytes - (max_bytes % UHEAP_PAGE_SIZE);
    heap->grow = grow;
    heap->context = context;
    heap->initialized = true;
}

void *uheap_alloc(struct uheap *heap, size_t size)
{
    if (heap == NULL || !heap->initialized || size == 0)
        return NULL;

    if (size > (uint64_t)-1 - sizeof(struct uheap_block) - (UHEAP_ALIGN - 1u))
        return NULL;

    uint64_t payload = align_up((uint64_t)size, UHEAP_ALIGN);
    uint64_t total = sizeof(struct uheap_block) + payload;

    if (total < UHEAP_MIN_BLOCK)
        total = UHEAP_MIN_BLOCK;

    struct uheap_block *block = find_fit(heap, total);

    if (block == NULL) {
        if (!grow_heap(heap, total))
            return NULL;

        block = find_fit(heap, total);

        if (block == NULL)
            return NULL;
    }

    return take_block(heap, block, total, size);
}

void *uheap_calloc(struct uheap *heap, size_t count, size_t size)
{
    if (count == 0 || size == 0)
        return NULL;

    if (count > (uint64_t)-1 / size)
        return NULL;

    size_t total = count * size;
    void *memory = uheap_alloc(heap, total);

    if (memory != NULL)
        memset(memory, 0, total);

    return memory;
}

void *uheap_realloc(struct uheap *heap, void *ptr, size_t size)
{
    if (heap == NULL || !heap->initialized)
        return NULL;

    if (ptr == NULL)
        return uheap_alloc(heap, size);

    if (size == 0) {
        uheap_free(heap, ptr);
        return NULL;
    }

    if (size > (uint64_t)-1 - sizeof(struct uheap_block) - (UHEAP_ALIGN - 1u))
        return NULL;

    struct uheap_block *block = block_from_pointer(heap, ptr);

    if (block == NULL || block->state != UHEAP_USED)
        return NULL;

    /* An aligned pointer sits after a prefix inside the raw block.  Growing
     * or shrinking that block in place would split through the caller's
     * pointer, so move the payload through a fresh allocation instead. */
    bool aligned_pointer =
        (uint64_t)(uintptr_t)ptr !=
        (uint64_t)(uintptr_t)block + sizeof(struct uheap_block);
    uint64_t payload = align_up((uint64_t)size, UHEAP_ALIGN);
    uint64_t total = sizeof(struct uheap_block) + payload;

    if (total < UHEAP_MIN_BLOCK)
        total = UHEAP_MIN_BLOCK;

    uint64_t old_user = block->user_size;

    if (aligned_pointer) {
        void *fresh = uheap_alloc(heap, size);

        if (fresh == NULL)
            return NULL;

        uint64_t copy = old_user < size ? old_user : size;

        memcpy(fresh, ptr, (size_t)copy);
        uheap_free(heap, ptr);
        return fresh;
    }

    if (total <= block->size) {
        if (block->size - total >= UHEAP_MIN_BLOCK)
            split_tail(heap, block, total);

        block->user_size = size;

        if (size > old_user)
            heap->used_bytes += size - old_user;
        else
            heap->used_bytes -= old_user - size;

        return ptr;
    }

    struct uheap_block *next = block_next(heap, block);

    if (next != NULL && next->state == UHEAP_FREE &&
        block->size + next->size >= total) {
        free_list_remove(heap, next);
        block->size += next->size;

        struct uheap_block *after = block_next(heap, block);

        if (after != NULL)
            after->prev_size = block->size;

        if (block->size - total >= UHEAP_MIN_BLOCK)
            split_tail(heap, block, total);

        block->user_size = size;

        if (size > old_user)
            heap->used_bytes += size - old_user;
        else
            heap->used_bytes -= old_user - size;

        return ptr;
    }

    void *fresh = uheap_alloc(heap, size);

    if (fresh == NULL)
        return NULL;

    uint64_t copy = old_user < size ? old_user : size;

    memcpy(fresh, ptr, (size_t)copy);
    uheap_free(heap, ptr);
    return fresh;
}

void *uheap_aligned_alloc(struct uheap *heap, size_t alignment, size_t size)
{
    if (heap == NULL || !heap->initialized || size == 0)
        return NULL;

    if (alignment == 0 || (alignment & (alignment - 1u)) != 0)
        return NULL;

    if (alignment <= UHEAP_ALIGN)
        return uheap_alloc(heap, size);

    /* The alignment gap is carved out of this heap, so an alignment larger
     * than the arena can only produce an address outside it. */
    if (alignment > heap->max_bytes ||
        size > (uint64_t)-1 - alignment - sizeof(struct uheap_block) -
                   UHEAP_ALIGN)
        return NULL;

    void *raw = uheap_alloc(heap, size + alignment);

    if (raw == NULL)
        return NULL;

    uint64_t raw_address = (uint64_t)(uintptr_t)raw;
    uint64_t address = align_up(raw_address, alignment);

    if (address < raw_address) {
        uheap_free(heap, raw);
        return NULL;
    }

    /* The raw allocation was larger than the caller asked for; account for
     * the usable payload, not the alignment slack. */
    struct uheap_block *raw_block = block_from_pointer(heap, raw);
    uint64_t raw_requested = raw_block->user_size;

    if (raw_requested > size) {
        heap->used_bytes -= raw_requested - size;
        raw_block->user_size = size;
    }

    if (address == raw_address)
        return raw;

    struct uheap_align_prefix *prefix =
        (struct uheap_align_prefix *)(uintptr_t)
            (address - sizeof(struct uheap_align_prefix));

    prefix->magic = UHEAP_ALIGN_MAGIC;
    prefix->block = (uint64_t)(uintptr_t)raw - sizeof(struct uheap_block);

    return (void *)(uintptr_t)address;
}

void uheap_free(struct uheap *heap, void *ptr)
{
    if (heap == NULL || ptr == NULL)
        return;

    heap->free_calls++;

    struct uheap_block *block = block_from_pointer(heap, ptr);

    if (block == NULL) {
        heap->invalid_frees++;
        return;
    }

    if (block->state != UHEAP_USED) {
        heap->double_frees++;
        return;
    }

    uint64_t requested = block->user_size;

    if (requested > heap->used_bytes)
        requested = heap->used_bytes;

    heap->used_bytes -= requested;
    block->user_size = 0;
    add_free_block(heap, block);
}

bool uheap_contains(const struct uheap *heap, const void *ptr)
{
    if (heap == NULL || ptr == NULL)
        return false;

    uint64_t address = (uint64_t)(uintptr_t)ptr;

    return address >= heap->base && address < heap->base + heap->committed;
}

bool uheap_check(const struct uheap *heap)
{
    if (heap == NULL || !heap->initialized)
        return false;

    if (heap->committed == 0)
        return heap->free_list == NULL;

    uint64_t offset = 0;
    uint64_t previous_size = 0;
    uint64_t free_blocks = 0;
    struct uheap_block *previous = NULL;

    while (offset < heap->committed) {
        struct uheap_block *block =
            (struct uheap_block *)(uintptr_t)(heap->base + offset);

        if (block->magic != UHEAP_MAGIC)
            return false;

        if (block->state != UHEAP_FREE && block->state != UHEAP_USED)
            return false;

        if (block->size < UHEAP_MIN_BLOCK ||
            (block->size % UHEAP_ALIGN) != 0)
            return false;

        if (block->size > heap->committed - offset)
            return false;

        if (block->prev_size != previous_size)
            return false;

        if (previous != NULL && previous->state == UHEAP_FREE &&
            block->state == UHEAP_FREE)
            return false;

        if (block->state == UHEAP_FREE)
            free_blocks++;

        previous_size = block->size;
        previous = block;
        offset += block->size;
    }

    if (offset != heap->committed)
        return false;

    uint64_t listed = 0;

    for (struct uheap_block *block = heap->free_list; block != NULL;
         block = block->next_free) {
        if (!block_valid(heap, block) || block->state != UHEAP_FREE)
            return false;

        listed++;

        if (listed > free_blocks)
            return false;
    }

    return listed == free_blocks;
}

uint64_t uheap_used(const struct uheap *heap)
{
    return heap != NULL ? heap->used_bytes : 0;
}

uint64_t uheap_committed(const struct uheap *heap)
{
    return heap != NULL ? heap->committed : 0;
}

uint64_t uheap_peak(const struct uheap *heap)
{
    return heap != NULL ? heap->peak_bytes : 0;
}
