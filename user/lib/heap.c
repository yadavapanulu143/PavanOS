/* Standard allocation API over the per-process heap. */

#include <stddef.h>

#include <uheap.h>
#include <ustdlib.h>
#include <usys.h>

static struct uheap heap;
static bool heap_ready;

static long heap_grow(void *context, unsigned long pages,
                      unsigned long *new_total)
{
    (void)context;

    long result = sys_heap_grow(pages);

    if (result <= 0)
        return result < 0 ? result : -1;

    *new_total = (unsigned long)result;
    return 0;
}

static struct uheap *heap_get(void)
{
    if (!heap_ready) {
        uheap_init(&heap, USER_HEAP_BASE, USER_HEAP_MAX_SIZE, heap_grow, NULL);
        heap_ready = true;
    }

    return &heap;
}

void *malloc(size_t size)
{
    return uheap_alloc(heap_get(), size);
}

void free(void *ptr)
{
    uheap_free(heap_get(), ptr);
}

void *calloc(size_t count, size_t size)
{
    return uheap_calloc(heap_get(), count, size);
}

void *realloc(void *ptr, size_t size)
{
    return uheap_realloc(heap_get(), ptr, size);
}

void *aligned_alloc(size_t alignment, size_t size)
{
    return uheap_aligned_alloc(heap_get(), alignment, size);
}
