/* Page-fault error-code decoding (pure, host tested). */

#include <pf.h>

#include <stddef.h>

struct pf_info pf_decode(uint64_t error_code)
{
    struct pf_info info;

    info.present = (error_code & PF_ERROR_PRESENT) != 0;
    info.write = (error_code & PF_ERROR_WRITE) != 0;
    info.user = (error_code & PF_ERROR_USER) != 0;
    info.reserved = (error_code & PF_ERROR_RESERVED) != 0;
    info.instruction = (error_code & PF_ERROR_INSTRUCTION) != 0;
    info.protection_key = (error_code & PF_ERROR_PROTECTION) != 0;
    info.shadow_stack = (error_code & PF_ERROR_SHADOW_STACK) != 0;
    info.sgx = (error_code & PF_ERROR_SGX) != 0;
    info.unknown = error_code & ~PF_ERROR_KNOWN;
    return info;
}

const char *pf_kind_string(const struct pf_info *info)
{
    if (info == NULL || !info->present)
        return "not present";

    return "protection violation";
}

const char *pf_access_string(const struct pf_info *info)
{
    if (info == NULL)
        return "read";

    if (info->instruction)
        return "instruction fetch";

    return info->write ? "write" : "read";
}
