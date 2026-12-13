#ifndef PAVANOS_MEMMAP_H
#define PAVANOS_MEMMAP_H

#include <multiboot.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * Normalised view of the firmware memory map.
 *
 * The Multiboot 1 map is a packed list of variable length entries with no
 * ordering guarantees. memmap_parse() validates every entry, drops the parts
 * the kernel cannot address (>= 4 GiB), sorts the result by base address and
 * merges neighbours that describe the same kind of memory, so the physical
 * allocator only has to walk a short, well formed array.
 */

#define MEMMAP_MAX_REGIONS 64

/* Highest physical address the kernel can address: the boot stub identity maps
 * and direct maps the first 4 GiB. */
#define MEMMAP_MAX_PHYS 0x100000000ull

enum {
    MEMMAP_OK = 0,
    MEMMAP_EINVAL = -1,     /* null argument */
    MEMMAP_ENODATA = -2,    /* neither an mmap nor mem_lower/mem_upper */
    MEMMAP_EBADMAP = -3,    /* map present but no usable entry */
};

struct memory_region {
    uint64_t base;
    uint64_t length;
    uint32_t type;
};

struct memmap {
    struct memory_region regions[MEMMAP_MAX_REGIONS];
    uint32_t count;
    uint32_t ignored;       /* regions dropped because they are above 4 GiB */
    bool truncated;         /* more entries than MEMMAP_MAX_REGIONS */
    bool used_mmap;         /* the Multiboot memory map was parsed */
    bool bad_entries;       /* an entry had an impossible size */
    uint64_t usable_bytes;  /* sum of type 1 regions */
    uint64_t reserved_bytes;/* sum of the other region types */
};

/*
 * Parse the memory map. `mmap_data` is the buffer the Multiboot info points at
 * (passed separately so host tests can supply a plain buffer).
 */
int memmap_parse(const struct multiboot_info *info, const void *mmap_data,
                 struct memmap *out);

/*
 * Building blocks for other boot protocols.  memmap_reset() clears the map,
 * memmap_add() appends one region (dropping empty ones and anything the
 * kernel cannot address), and memmap_finalise() sorts, merges and totals.
 * Multiboot 1 and Multiboot 2 front ends share them, so both produce exactly
 * the same normalised view.
 */
void memmap_reset(struct memmap *map);
void memmap_add(struct memmap *map, uint64_t base, uint64_t length,
                uint32_t type);
int memmap_finalise(struct memmap *map);

const char *memmap_type_name(uint32_t type);

#endif
