#ifndef PAVANOS_UPTR_H
#define PAVANOS_UPTR_H

#include <stdbool.h>
#include <stdint.h>

/*
 * User pointer arithmetic.
 *
 * Canonical lower-half user addresses end below 2^47.  Everything the kernel
 * does with a user supplied address starts here: reject anything that is not
 * canonical, and reject ranges that wrap or leave the lower half.  The page
 * table walk itself lives in uspace_user_range(); this part is pure and is
 * unit tested on the host.
 */

#define UPTR_USER_LIMIT 0x0000800000000000ull

/* True when [ptr, ptr+len) is canonical, does not wrap and stays in the
 * lower half. A zero length range is valid when ptr itself is canonical. */
bool uptr_range_ok(uint64_t ptr, uint64_t len);

/* First and last page of a validated range. */
uint64_t uptr_first_page(uint64_t ptr);
uint64_t uptr_last_page(uint64_t ptr, uint64_t len);

#endif
