/*
 * Host tests: ELF64 header and program-header validation (kernel/lib/elf.c).
 *
 * The loader is given untrusted files, so every rejection path is exercised
 * here against a valid two-segment image that is then broken one field at a
 * time.
 */

#include <elf.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <uspace.h>

static int failures;
static int checks;
static unsigned char image[4096];

#define CHECK(cond) do { \
        checks++; \
        if (!(cond)) { \
            failures++; \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

static void put_ehdr(const struct elf64_ehdr *header)
{
    memcpy(image, header, sizeof(*header));
}

static void put_phdr(unsigned int index, const struct elf64_phdr *header)
{
    memcpy(image + 64 + index * sizeof(*header), header, sizeof(*header));
}

static struct elf64_ehdr base_header(unsigned int phnum)
{
    struct elf64_ehdr header;

    memset(&header, 0, sizeof(header));
    header.e_ident[0] = ELF_MAGIC0;
    header.e_ident[1] = ELF_MAGIC1;
    header.e_ident[2] = ELF_MAGIC2;
    header.e_ident[3] = ELF_MAGIC3;
    header.e_ident[4] = ELFCLASS64;
    header.e_ident[5] = ELFDATA2LSB;
    header.e_ident[6] = EV_CURRENT;
    header.e_type = ET_EXEC;
    header.e_machine = EM_X86_64;
    header.e_version = EV_CURRENT;
    header.e_entry = USPACE_BASE + 0x10;
    header.e_phoff = 64;
    header.e_ehsize = sizeof(header);
    header.e_phentsize = sizeof(struct elf64_phdr);
    header.e_phnum = (uint16_t)phnum;
    return header;
}

static struct elf64_phdr load_header(unsigned int index, uint32_t flags,
                                     uint64_t filesz, uint64_t memsz)
{
    struct elf64_phdr header;

    memset(&header, 0, sizeof(header));
    header.p_type = PT_LOAD;
    header.p_flags = flags;
    header.p_offset = 0;
    header.p_vaddr = USPACE_BASE + index * 0x1000ull;
    header.p_paddr = header.p_vaddr;
    header.p_filesz = filesz;
    header.p_memsz = memsz;
    header.p_align = 0x1000;
    return header;
}

static void valid_image(void)
{
    memset(image, 0, sizeof(image));

    struct elf64_ehdr header = base_header(2);
    put_ehdr(&header);

    struct elf64_phdr text = load_header(0, PF_R | PF_X, 0x100, 0x100);
    struct elf64_phdr data = load_header(1, PF_R | PF_W, 0x10, 0x100);

    put_phdr(0, &text);
    put_phdr(1, &data);
}

int main(void)
{
    CHECK(sizeof(struct elf64_ehdr) == 64);
    CHECK(sizeof(struct elf64_phdr) == 56);
    CHECK(ELF_MAX_LOAD_SEGMENTS == 8);

    struct elf_load_plan plan;

    valid_image();
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_OK);
    CHECK(plan.count == 2);
    CHECK(plan.entry == USPACE_BASE + 0x10);
    CHECK(plan.segments[0].page_start == USPACE_BASE);
    CHECK(plan.segments[0].page_count == 1);
    CHECK(plan.segments[1].page_start == USPACE_BASE + 0x1000);
    CHECK(plan.segments[1].page_count == 1);
    CHECK(plan.segments[0].flags == (PF_R | PF_X));
    CHECK(plan.segments[1].flags == (PF_R | PF_W));

    /* BSS: file size zero, memory size one page. */
    valid_image();
    struct elf64_phdr bss = load_header(1, PF_R | PF_W, 0, 0x1000);
    put_phdr(1, &bss);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_OK);
    CHECK(plan.count == 2);
    CHECK(plan.segments[1].filesz == 0);
    CHECK(plan.segments[1].memsz == 0x1000);

    /* Empty PT_LOAD records are ignored, not mapped. */
    valid_image();
    struct elf64_phdr empty = load_header(1, PF_R | PF_W, 0, 0);
    put_phdr(1, &empty);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_OK);
    CHECK(plan.count == 1);

    /* Non-load headers are ignored; dynamic linking is not. */
    valid_image();
    struct elf64_phdr note = load_header(1, PF_R, 0, 0);
    note.p_type = PT_NOTE;
    put_phdr(1, &note);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_OK);
    CHECK(plan.count == 1);

    valid_image();
    struct elf64_phdr interp = load_header(1, PF_R, 0, 0);
    interp.p_type = PT_INTERP;
    put_phdr(1, &interp);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EUNSUPPORTED);

    for (uint32_t type = PT_DYNAMIC; type <= PT_TLS; type++) {
        if (type == PT_NOTE || type == PT_PHDR || type == 5)
            continue;

        valid_image();
        struct elf64_phdr unsupported = load_header(1, PF_R, 0, 0);
        unsupported.p_type = type;
        put_phdr(1, &unsupported);
        CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EUNSUPPORTED);
    }

    /* Identity fields. */
    valid_image();
    image[0] = 'X';
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EMAGIC);

    valid_image();
    image[4] = 1;
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_ECLASS);

    valid_image();
    image[5] = 2;
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EDATA);

    valid_image();
    image[6] = 0;
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EVERSION);

    valid_image();
    struct elf64_ehdr header = base_header(2);
    header.e_version = 2;
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EVERSION);

    valid_image();
    header = base_header(2);
    header.e_type = 3;
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_ETYPE);

    valid_image();
    header = base_header(2);
    header.e_machine = 3;
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EMACHINE);

    valid_image();
    header = base_header(2);
    header.e_ehsize = 32;
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EHDR);

    valid_image();
    header = base_header(2);
    header.e_phentsize = 32;
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPHENTSIZE);

    valid_image();
    header = base_header(0);
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPHNUM);

    valid_image();
    header = base_header(ELF_MAX_PROGRAM_HEADERS + 1);
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPHNUM);

    valid_image();
    header = base_header(2);
    header.e_phoff = sizeof(image);
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPHDR);

    valid_image();
    header = base_header(2);
    header.e_phoff = sizeof(image) - 56;
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPHDR);

    /* Segment arithmetic and permissions. */
    valid_image();
    struct elf64_phdr bad = load_header(0, PF_R | PF_X, 0x100, 0x80);
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EFILESZ);

    valid_image();
    bad = load_header(0, PF_R | PF_X, 0x100, 0x100);
    bad.p_offset = sizeof(image) - 0x80;
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EBOUNDS);

    valid_image();
    bad = load_header(0, PF_R | PF_X, 0x100, 0x100);
    bad.p_offset = UINT64_MAX;
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EBOUNDS);

    valid_image();
    bad = load_header(0, PF_R | PF_X, 0x100, 0x100);
    bad.p_vaddr = USPACE_BASE - 0x1000;
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPERM);

    valid_image();
    bad = load_header(0, PF_R | PF_X, 0x100, 0x100);
    bad.p_vaddr = USPACE_DATA_ADDR - 0x10;
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_ETOOLARGE);

    valid_image();
    bad = load_header(0, PF_R | PF_X, 0x100, 0x100);
    bad.p_vaddr = UINT64_MAX - 0x10;
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EADDR);

    valid_image();
    bad = load_header(0, PF_R | PF_X, 0x100, 0x100);
    bad.p_align = 3;
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EALIGN);

    valid_image();
    bad = load_header(0, PF_R | PF_X, 0x100, 0x100);
    bad.p_offset = 0x800;
    bad.p_align = 0x2000;
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EALIGN);

    valid_image();
    bad = load_header(0, PF_R | PF_W | PF_X, 0x100, 0x100);
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPERM);

    valid_image();
    bad = load_header(0, PF_W, 0x100, 0x100);
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPERM);

    valid_image();
    bad = load_header(0, PF_R | 0x10, 0x100, 0x100);
    put_phdr(0, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EPERM);

    valid_image();
    bad = load_header(1, PF_R | PF_W, 0x10, 0x100);
    bad.p_vaddr = USPACE_BASE;
    put_phdr(1, &bad);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EOVERLAP);

    /* Entry point must be inside file-backed executable bytes. */
    valid_image();
    header = base_header(2);
    header.e_entry = USPACE_BASE + 0x1000;
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EENTRY);

    valid_image();
    header = base_header(2);
    header.e_entry = USPACE_BASE + 0x100;
    put_ehdr(&header);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EENTRY);

    valid_image();
    header = base_header(2);
    header.e_entry = USPACE_BASE + 0x80;
    put_ehdr(&header);
    struct elf64_phdr data_only = load_header(0, PF_R, 0x100, 0x100);
    put_phdr(0, &data_only);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_EENTRY);

    /* A plan with no loadable segments is rejected. */
    valid_image();
    empty = load_header(0, PF_R | PF_X, 0, 0);
    put_phdr(0, &empty);
    put_phdr(1, &empty);
    CHECK(elf_parse(image, sizeof(image), &plan) == ELF_ESEGMENT);

    CHECK(elf_parse(NULL, sizeof(image), &plan) == ELF_EHDR);
    CHECK(elf_parse(image, 0, &plan) == ELF_EHDR);
    CHECK(elf_parse(image, sizeof(image), NULL) == ELF_EHDR);

    CHECK(elf_status_string(ELF_OK) != NULL);
    CHECK(elf_status_string(ELF_EMAGIC) != NULL);
    CHECK(elf_status_string(ELF_EENTRY) != NULL);
    CHECK(elf_status_string(-999) != NULL);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
