#ifndef PAVANOS_UVM_H
#define PAVANOS_UVM_H

#include <stddef.h>

#include <user_abi.h>

/*
 * Anonymous virtual-memory mappings.
 *
 * The kernel owns a fixed per-process window at USER_MMAP_BASE.  umap()
 * returns zeroed pages from that window; a non-NULL address is an exact fixed
 * request, while NULL lets the kernel choose.  umunmap() releases a complete
 * mapping, and uprotect() changes its leaf permissions.  Only this window can
 * be changed or released from ring 3: the program image, data page, stack and
 * heap are not reachable through these calls.
 *
 * READ is mandatory.  WRITE and EXEC are mutually exclusive, so a writable
 * mapping is always NX and an executable mapping is read-only.  umap() returns
 * NULL on failure; umunmap()/uprotect() return 0 or a negative SYS_* code.
 * uvm_info() fills the public snapshot from <user_abi.h>.
 */

#define UPROT_READ  USER_PROT_READ
#define UPROT_WRITE USER_PROT_WRITE
#define UPROT_EXEC  USER_PROT_EXEC

void *umap(void *addr, size_t length, int prot);
int umunmap(void *addr, size_t length);
int uprotect(void *addr, size_t length, int prot);
int uvm_info(struct user_vm_info *info);

#endif
