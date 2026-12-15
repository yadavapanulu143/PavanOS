#ifndef PAVANOS_USPACE_H
#define PAVANOS_USPACE_H

#include <stdbool.h>
#include <stdint.h>
#include <user_abi.h>
#include <vrange.h>

/*
 * Per-process user address spaces.
 *
 * A user process owns one PML4.  The kernel half is copied from the kernel
 * PML4 at creation time and never diverges, because the kernel only ever maps
 * inside four pre-reserved windows (heap, dma, mmio, test) whose PML4 slots
 * exist from vmm_init() onwards; the sub-tables are shared by pointer, so a
 * later mapping inside a window is visible in every address space.
 *
 * The user half is PML4[1], the 512 GiB region at 0x0000008000000000:
 *
 *   0x0000008000000000  program text   (RX, user)
 *   0x0000008000100000  private data   (RW, NX, user)  one page per process
 *   0x0000008000200000  stack top      (RW, NX, user)  4 pages below it
 *   0x00000080001FC000  stack base     (RW, NX, user)
 *   0x00000080001FB000  stack guard    (unmapped)
 *   0x0000008000400000  user heap      (RW, NX, user)  grows upward
 *   0x0000008010000000  anonymous mmap (RW or RX, user) 64 MiB window
 *
 * Everything below 0x0000008000000000 stays supervisor: the identity map of
 * the first 4 GiB, the direct map and the kernel windows.  A user access to
 * any of them takes a page fault with the U/S bit set, which is what the
 * PRIVTEST and KWRITE programs demonstrate.
 */

#define USPACE_PAGE_SIZE 4096ull
#define USPACE_BASE      0x0000008000000000ull
#define USPACE_PML4_INDEX 1u

#define USPACE_DATA_ADDR (USPACE_BASE + 0x100000ull)
#define USPACE_STACK_TOP USER_STACK_TOP
#define USPACE_STACK_PAGES USER_STACK_PAGES
#define USPACE_STACK_SIZE USER_STACK_SIZE
#define USPACE_STACK_BASE USER_STACK_BASE
#define USPACE_STACK_GUARD USER_STACK_GUARD

#define USPACE_HEAP_BASE       USER_HEAP_BASE
#define USPACE_HEAP_PAGE_SIZE  USER_HEAP_PAGE_SIZE
#define USPACE_HEAP_MAX_PAGES  USER_HEAP_MAX_PAGES

#define USPACE_MMAP_BASE       USER_MMAP_BASE
#define USPACE_MMAP_MAX_PAGES  USER_MMAP_MAX_PAGES
#define USPACE_MMAP_SIZE       USER_MMAP_MAX_SIZE

_Static_assert(USPACE_STACK_BASE >= USPACE_DATA_ADDR + USPACE_PAGE_SIZE,
               "stack must sit above the private data page");
_Static_assert(USPACE_HEAP_BASE >= USPACE_STACK_TOP + USPACE_PAGE_SIZE,
               "heap must sit above the stack");
_Static_assert(USPACE_MMAP_BASE >=
                   USPACE_HEAP_BASE + USER_HEAP_MAX_SIZE,
               "mmap window must sit above the heap");
_Static_assert(USPACE_MMAP_BASE + USPACE_MMAP_SIZE <=
                   USPACE_BASE + (1ull << 39),
               "mmap window must stay inside PML4[1]");

/* Program text + data must fit below the private data page. */
#define USPACE_IMAGE_MAX 0x100000ull

/* Page flags for uspace_map_page(). */
#define USPACE_PRESENT 0x001ull
#define USPACE_WRITE   0x002ull
#define USPACE_USER    0x004ull
#define USPACE_NX      (1ull << 63)

struct uspace {
    uint64_t pml4_phys;
    uint64_t *pml4;
    uint64_t user_pages;     /* 4 KiB pages mapped for the user half */
    uint64_t table_pages;    /* page-table pages owned by this space  */
    struct vrange mmap;      /* free ranges in the anonymous window   */
    uint64_t mmap_pages;     /* pages committed to the mmap window    */
    uint64_t mmap_mappings;  /* live mmap ranges                      */
    uint64_t map_calls;
    uint64_t unmap_calls;
    uint64_t protect_calls;
};

enum {
    USPACE_OK = 0,
    USPACE_EINVAL = -1,
    USPACE_ENOMEM = -2,
    USPACE_ENOTREADY = -3,
    USPACE_ENOTMAPPED = -4,
    USPACE_EEXIST = -5,
    USPACE_EPERM = -6,
};

/* Make sure the kernel PML4 slots that user spaces copy exist. */
int uspace_init(void);

/* Allocate a PML4, copy the kernel half, return the new space. */
struct uspace *uspace_create(void);

/* Free every user page, every table page and the space itself. */
void uspace_destroy(struct uspace *space);

/* Map one 4 KiB page (flags: USPACE_WRITE, USPACE_NX).  Writable pages must
 * also carry USPACE_NX; user pages are always present and user-accessible. */
int uspace_map_page(struct uspace *space, uint64_t virt, uint64_t phys,
                    uint64_t flags);

/* Allocate and zero `pages` pages at `virt`. */
int uspace_alloc_pages(struct uspace *space, uint64_t virt, uint64_t pages,
                       uint64_t flags);

/* Unmap and free a fully mapped user range.  Rejects holes: the caller must
 * know exactly which pages it owns. */
int uspace_unmap_pages(struct uspace *space, uint64_t virt, uint64_t pages);

/* Change the leaf protection of a fully mapped range.  `prot` uses
 * USER_PROT_*; WRITE and EXEC are mutually exclusive. */
int uspace_protect_pages(struct uspace *space, uint64_t virt, uint64_t pages,
                         uint32_t prot);

bool uspace_range_mapped(const struct uspace *space, uint64_t virt,
                         uint64_t length);

/* Anonymous mappings in the fixed mmap window.  A non-zero `addr` is an
 * exact fixed request; `fixed` selects that mode. */
int uspace_map_anon(struct uspace *space, uint64_t addr, uint64_t length,
                    uint32_t prot, bool fixed, uint64_t *out_addr);
int uspace_unmap_anon(struct uspace *space, uint64_t addr, uint64_t length);
int uspace_protect_anon(struct uspace *space, uint64_t addr, uint64_t length,
                        uint32_t prot);

int uspace_find_free_region(const struct uspace *space, uint64_t size,
                            uint64_t align, uint64_t *out_addr);

const char *uspace_status_string(int status);

/* Physical address behind a user virtual address, 0 when not user-mapped. */
bool uspace_translate(const struct uspace *space, uint64_t virt,
                      uint64_t *phys, bool *writable);

/* True when [ptr, ptr+len) is entirely user-mapped (and writable if asked). */
bool uspace_user_range(const struct uspace *space, uint64_t ptr, uint64_t len,
                       bool write);

/* Switch the CPU to this space, or back to the kernel space. */
void uspace_activate(struct uspace *space);
void uspace_activate_kernel(void);

uint64_t uspace_kernel_pml4(void);

#endif
