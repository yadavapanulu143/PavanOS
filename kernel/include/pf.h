#ifndef PAVANOS_PF_H
#define PAVANOS_PF_H

#include <stdbool.h>
#include <stdint.h>

/*
 * x86-64 page-fault error-code decoding.
 *
 * The low bits are defined by the architecture; the upper bits are reserved
 * and are reported separately so a malformed fault is visible instead of
 * being folded into a read/write result.
 */

#define PF_ERROR_PRESENT      0x001ull
#define PF_ERROR_WRITE        0x002ull
#define PF_ERROR_USER         0x004ull
#define PF_ERROR_RESERVED     0x008ull
#define PF_ERROR_INSTRUCTION  0x010ull
#define PF_ERROR_PROTECTION   0x020ull
#define PF_ERROR_SHADOW_STACK 0x040ull
#define PF_ERROR_SGX          0x080ull
#define PF_ERROR_KNOWN        0x0FFull

struct pf_info {
    bool present;          /* 1 = protection violation, 0 = not present */
    bool write;
    bool user;
    bool reserved;
    bool instruction;
    bool protection_key;
    bool shadow_stack;
    bool sgx;
    uint64_t unknown;
};

struct pf_info pf_decode(uint64_t error_code);

/* "not present" or "protection violation". */
const char *pf_kind_string(const struct pf_info *info);

/* "read", "write" or "instruction fetch". */
const char *pf_access_string(const struct pf_info *info);

#endif
