#ifndef PAVANOS_ELF_H
#define PAVANOS_ELF_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Minimal ELF64 reader for static x86-64 executables.
 *
 * The parser is pure: it validates the header and the program headers and
 * produces a load plan, but never touches a page table. The architecture
 * loader copies the segments from that plan into a process address space.
 */

#define ELF_MAGIC0 0x7Fu
#define ELF_MAGIC1 'E'
#define ELF_MAGIC2 'L'
#define ELF_MAGIC3 'F'

#define ELFCLASS64 2u
#define ELFDATA2LSB 1u
#define EV_CURRENT 1u

#define ET_EXEC 2u
#define EM_X86_64 62u

#define PT_NULL 0u
#define PT_LOAD 1u
#define PT_DYNAMIC 2u
#define PT_INTERP 3u
#define PT_NOTE 4u
#define PT_PHDR 6u
#define PT_TLS 7u
#define PT_GNU_STACK 0x6474e551u
#define PT_GNU_RELRO 0x6474e552u
#define PT_GNU_PROPERTY 0x6474e553u

#define PF_X 0x1u
#define PF_W 0x2u
#define PF_R 0x4u

#define ELF_MAX_LOAD_SEGMENTS 8u
#define ELF_MAX_PROGRAM_HEADERS 32u

struct elf64_ehdr {
    unsigned char e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed));

struct elf64_phdr {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} __attribute__((packed));

struct elf_segment {
    uint64_t vaddr;
    uint64_t offset;
    uint64_t filesz;
    uint64_t memsz;
    uint64_t page_start;
    uint64_t page_count;
    uint32_t flags;
};

struct elf_load_plan {
    uint64_t entry;
    uint32_t count;
    struct elf_segment segments[ELF_MAX_LOAD_SEGMENTS];
};

enum {
    ELF_OK = 0,
    ELF_EMAGIC = -1,
    ELF_ECLASS = -2,
    ELF_EDATA = -3,
    ELF_EVERSION = -4,
    ELF_ETYPE = -5,
    ELF_EMACHINE = -6,
    ELF_EHDR = -7,
    ELF_EPHDR = -8,
    ELF_EPHENTSIZE = -9,
    ELF_EPHNUM = -10,
    ELF_EBOUNDS = -11,
    ELF_ESEGMENT = -12,
    ELF_EFILESZ = -13,
    ELF_EMEMSZ = -14,
    ELF_EALIGN = -15,
    ELF_EOVERLAP = -16,
    ELF_EENTRY = -17,
    ELF_EPERM = -18,
    ELF_EUNSUPPORTED = -19,
    ELF_ETOOLARGE = -20,
    ELF_EADDR = -21,
};

int elf_parse(const void *data, uint64_t size, struct elf_load_plan *plan);
const char *elf_status_string(int status);

#endif
