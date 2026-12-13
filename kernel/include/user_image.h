#ifndef PAVANOS_USER_IMAGE_H
#define PAVANOS_USER_IMAGE_H

#include <stdint.h>

/*
 * PavanOS flat user executable ("PEXE").
 *
 *   offset  size  field
 *   0       4     magic      0x45584550 ("PEXE")
 *   4       2     version    1
 *   6       2     header     sizeof(struct user_image_header), 56
 *   8       8     entry      absolute virtual address of the first instruction
 *   16      8     load_addr  must equal USPACE_BASE (0x0000008000000000)
 *   24      8     text_size  bytes of code, page aligned, mapped RX
 *   32      8     file_size  bytes that follow the header (text padding + data)
 *   40      8     mem_size   bytes of data region incl. .bss, page aligned
 *   48      4     flags      reserved, must be 0
 *   52      4     reserved   must be 0
 *
 * The payload after the header starts at load_addr: the first text_size bytes
 * are the code image, the following file_size - text_size bytes are data, and
 * the loader zeroes the rest of the mem_size data region.  Code is never
 * writable and data is never executable (NX), so a program cannot patch
 * itself or run its own stack.
 */

#define USER_IMAGE_MAGIC   0x45584550u
#define USER_IMAGE_VERSION 1u

struct user_image_header {
    uint32_t magic;
    uint16_t version;
    uint16_t header_size;
    uint64_t entry;
    uint64_t load_addr;
    uint64_t text_size;
    uint64_t file_size;
    uint64_t mem_size;
    uint32_t flags;
    uint32_t reserved;
} __attribute__((packed));

enum {
    USER_IMAGE_OK = 0,
    USER_IMAGE_EMAGIC = -1,
    USER_IMAGE_EVERSION = -2,
    USER_IMAGE_EHEADER = -3,
    USER_IMAGE_EADDR = -4,
    USER_IMAGE_EALIGN = -5,
    USER_IMAGE_ESIZE = -6,
    USER_IMAGE_EBOUNDS = -7,
};

/* Validate a header against the number of bytes actually available.
 * Pure: no paging, no allocation, so it is unit tested on the host. */
int user_image_validate(const struct user_image_header *header,
                        uint64_t file_bytes);

const char *user_image_status_string(int status);

#endif
