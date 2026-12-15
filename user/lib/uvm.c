/* Anonymous mapping wrappers over the M17 VM syscalls. */

#include <uvm.h>

#include <stdint.h>

#include <usys.h>

void *umap(void *addr, size_t length, int prot)
{
    long result = sys_mmap(addr, (unsigned long)length, prot, 0);

    return result < 0 ? NULL : (void *)(uintptr_t)result;
}

int umunmap(void *addr, size_t length)
{
    long result = sys_munmap(addr, (unsigned long)length);

    return result < 0 ? (int)result : 0;
}

int uprotect(void *addr, size_t length, int prot)
{
    long result = sys_mprotect(addr, (unsigned long)length, prot);

    return result < 0 ? (int)result : 0;
}

int uvm_info(struct user_vm_info *info)
{
    long result = sys_vm_info(info);

    return result < 0 ? (int)result : 0;
}
