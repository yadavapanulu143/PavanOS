/*
 * ELF64 program-header validation and load planning.
 *
 * Only PT_LOAD segments are mapped. Dynamic linking, an interpreter and TLS
 * are rejected: this loader executes static ET_EXEC images. Every arithmetic
 * step that could wrap is checked before the value is used, and a segment is
 * confined to the user half of the address space.
 */

#include <elf.h>

#include <kstring.h>
#include <stddef.h>
#include <uspace.h>

#define ELF_PAGE_SIZE USPACE_PAGE_SIZE

static uint64_t align_down(uint64_t value, uint64_t alignment)
{
    return value & ~(alignment - 1u);
}

static bool add_overflow(uint64_t left, uint64_t right, uint64_t *out)
{
    if (left > UINT64_MAX - right)
        return true;

    *out = left + right;
    return false;
}

static bool is_power_of_two(uint64_t value)
{
    return value != 0 && (value & (value - 1u)) == 0;
}

static int collect_segment(const struct elf64_phdr *phdr,
                           struct elf_load_plan *plan)
{
    if ((phdr->p_flags & ~(uint64_t)(PF_R | PF_W | PF_X)) != 0)
        return ELF_EPERM;

    /* x86-64 cannot express write-only or execute-only safely here, and a
     * writable executable segment would defeat NX. */
    if ((phdr->p_flags & PF_R) == 0 ||
        ((phdr->p_flags & PF_W) != 0 && (phdr->p_flags & PF_X) != 0))
        return ELF_EPERM;

    if (phdr->p_filesz > phdr->p_memsz)
        return ELF_EFILESZ;

    /* Some linkers emit an empty PT_LOAD when a section is absent. It maps
     * nothing, so ignore it instead of rejecting an otherwise valid image. */
    if (phdr->p_memsz == 0)
        return ELF_OK;

    if (phdr->p_vaddr < USPACE_BASE)
        return ELF_EPERM;

    uint64_t end;

    if (add_overflow(phdr->p_vaddr, phdr->p_memsz, &end))
        return ELF_EADDR;

    if (end > USPACE_DATA_ADDR)
        return ELF_ETOOLARGE;

    if (phdr->p_align > 1u) {
        if (!is_power_of_two(phdr->p_align))
            return ELF_EALIGN;

        if ((phdr->p_vaddr % phdr->p_align) !=
            (phdr->p_offset % phdr->p_align))
            return ELF_EALIGN;
    }

    uint64_t page_start = align_down(phdr->p_vaddr, ELF_PAGE_SIZE);
    uint64_t page_end = (end + ELF_PAGE_SIZE - 1u) & ~(ELF_PAGE_SIZE - 1u);

    if (page_start < USPACE_BASE || page_end > USPACE_DATA_ADDR)
        return ELF_ETOOLARGE;

    if (plan->count >= ELF_MAX_LOAD_SEGMENTS)
        return ELF_ESEGMENT;

    struct elf_segment *segment = &plan->segments[plan->count++];

    segment->vaddr = phdr->p_vaddr;
    segment->offset = phdr->p_offset;
    segment->filesz = phdr->p_filesz;
    segment->memsz = phdr->p_memsz;
    segment->page_start = page_start;
    segment->page_count = (page_end - page_start) / ELF_PAGE_SIZE;
    segment->flags = phdr->p_flags;
    return ELF_OK;
}

int elf_parse(const void *data, uint64_t size, struct elf_load_plan *plan)
{
    if (data == NULL || plan == NULL)
        return ELF_EHDR;

    memset(plan, 0, sizeof(*plan));

    if (size < sizeof(struct elf64_ehdr))
        return ELF_EHDR;

    struct elf64_ehdr header;
    memcpy(&header, data, sizeof(header));

    if (header.e_ident[0] != ELF_MAGIC0 || header.e_ident[1] != ELF_MAGIC1 ||
        header.e_ident[2] != ELF_MAGIC2 || header.e_ident[3] != ELF_MAGIC3)
        return ELF_EMAGIC;

    if (header.e_ident[4] != ELFCLASS64)
        return ELF_ECLASS;

    if (header.e_ident[5] != ELFDATA2LSB)
        return ELF_EDATA;

    if (header.e_ident[6] != EV_CURRENT)
        return ELF_EVERSION;

    if (header.e_version != EV_CURRENT)
        return ELF_EVERSION;

    if (header.e_type != ET_EXEC)
        return ELF_ETYPE;

    if (header.e_machine != EM_X86_64)
        return ELF_EMACHINE;

    if (header.e_ehsize != sizeof(struct elf64_ehdr))
        return ELF_EHDR;

    if (header.e_phentsize != sizeof(struct elf64_phdr))
        return ELF_EPHENTSIZE;

    if (header.e_phnum == 0 || header.e_phnum > ELF_MAX_PROGRAM_HEADERS)
        return ELF_EPHNUM;

    uint64_t table_bytes = (uint64_t)header.e_phnum * sizeof(struct elf64_phdr);

    if (header.e_phoff > size || table_bytes > size - header.e_phoff)
        return ELF_EPHDR;

    for (uint16_t i = 0; i < header.e_phnum; i++) {
        struct elf64_phdr phdr;

        memcpy(&phdr, (const unsigned char *)data + header.e_phoff +
                          (uint64_t)i * sizeof(phdr), sizeof(phdr));

        if (phdr.p_type != PT_LOAD) {
            if (phdr.p_type == PT_DYNAMIC || phdr.p_type == PT_INTERP ||
                phdr.p_type == PT_TLS)
                return ELF_EUNSUPPORTED;
            continue;
        }

        if (phdr.p_offset > size ||
            phdr.p_filesz > size - phdr.p_offset)
            return ELF_EBOUNDS;

        int rc = collect_segment(&phdr, plan);

        if (rc != ELF_OK)
            return rc;
    }

    if (plan->count == 0)
        return ELF_ESEGMENT;

    for (uint32_t i = 0; i < plan->count; i++) {
        for (uint32_t j = i + 1; j < plan->count; j++) {
            const struct elf_segment *a = &plan->segments[i];
            const struct elf_segment *b = &plan->segments[j];

            if (a->page_start < b->page_start + b->page_count * ELF_PAGE_SIZE &&
                b->page_start < a->page_start + a->page_count * ELF_PAGE_SIZE)
                return ELF_EOVERLAP;
        }
    }

    plan->entry = header.e_entry;

    for (uint32_t i = 0; i < plan->count; i++) {
        const struct elf_segment *segment = &plan->segments[i];
        uint64_t end;

        if ((segment->flags & PF_X) == 0)
            continue;

        if (add_overflow(segment->vaddr, segment->filesz, &end))
            continue;

        if (plan->entry >= segment->vaddr && plan->entry < end)
            return ELF_OK;
    }

    return ELF_EENTRY;
}

const char *elf_status_string(int status)
{
    switch (status) {
    case ELF_OK:            return "ok";
    case ELF_EMAGIC:        return "not an ELF image";
    case ELF_ECLASS:        return "not an ELF64 image";
    case ELF_EDATA:         return "not a little-endian ELF image";
    case ELF_EVERSION:      return "unsupported ELF version";
    case ELF_ETYPE:         return "unsupported ELF executable type";
    case ELF_EMACHINE:      return "unsupported ELF architecture";
    case ELF_EHDR:          return "malformed ELF header";
    case ELF_EPHDR:         return "program header table is out of bounds";
    case ELF_EPHENTSIZE:    return "unsupported program header size";
    case ELF_EPHNUM:        return "invalid program header count";
    case ELF_EBOUNDS:       return "segment file range is out of bounds";
    case ELF_ESEGMENT:      return "no usable PT_LOAD segments";
    case ELF_EFILESZ:       return "segment file size exceeds memory size";
    case ELF_EMEMSZ:        return "empty PT_LOAD segment";
    case ELF_EALIGN:        return "segment alignment is invalid";
    case ELF_EOVERLAP:      return "PT_LOAD segments overlap";
    case ELF_EENTRY:        return "entry point is outside executable code";
    case ELF_EPERM:         return "segment permissions are not allowed";
    case ELF_EUNSUPPORTED:  return "dynamic linking, interpreter or TLS is unsupported";
    case ELF_ETOOLARGE:     return "segment does not fit in the user image area";
    case ELF_EADDR:         return "segment virtual address overflows";
    default:                return "unknown ELF error";
    }
}
