/*
 * User processes: ring 3 entry, per-process address spaces, fault handling.
 *
 * The scheduler stays in thread.c.  This file prepares everything a user
 * process needs before its first iretq: a PML4 with the kernel half copied,
 * the flat program mapped RX, a private data page, a stack with a guard page,
 * and an interrupt frame whose CS/SS selectors make the CPU drop to ring 3.
 *
 * Faults and system calls both arrive through the normal interrupt path, so
 * the CPU switches to the process's kernel stack (TSS.RSP0) and the frame the
 * stubs build is exactly the state that thread.c saves and restores.
 */

#include <user.h>

#include <console.h>
#include <elf.h>
#include <gdt.h>
#include <io.h>
#include <kstring.h>
#include <pf.h>
#include <syscall.h>
#include <thread.h>
#include <uspace.h>
#include <user_image.h>
#include <vmm.h>

static bool ready;

static uint64_t read_cr2(void)
{
    uint64_t value;

    __asm__ volatile("mov %%cr2, %0" : "=r"(value));
    return value;
}

static bool name_equals(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0') {
        char a = *left++;
        char b = *right++;

        if (a >= 'a' && a <= 'z')
            a = (char)(a - 'a' + 'A');

        if (b >= 'a' && b <= 'z')
            b = (char)(b - 'a' + 'A');

        if (a != b)
            return false;
    }

    return *left == '\0' && *right == '\0';
}

int user_init(void)
{
    int rc = uspace_init();

    if (rc != USPACE_OK)
        return USER_ENOTREADY;

    isr_set_user_fault_hook(user_fault);
    isr_set_syscall_hook(syscall_dispatch);
    ready = true;
    return USER_OK;
}

bool user_ready(void)
{
    return ready;
}

bool user_is_process(const struct process *process)
{
    return process != NULL && (process->flags & PROC_FLAG_USER) != 0;
}

const struct user_image *user_image_at(unsigned int index)
{
    if (index >= user_images_count)
        return NULL;

    return &user_images[index];
}

unsigned int user_image_total(void)
{
    return user_images_count;
}

const struct user_image *user_find(const char *name)
{
    if (name == NULL)
        return NULL;

    for (unsigned int i = 0; i < user_images_count; i++) {
        if (name_equals(user_images[i].name, name))
            return &user_images[i];
    }

    return NULL;
}

const struct elf_image *elf_image_at(unsigned int index)
{
    if (index >= elf_images_count)
        return NULL;

    return &elf_images[index];
}

unsigned int elf_image_total(void)
{
    return elf_images_count;
}

const struct elf_image *elf_find(const char *name)
{
    if (name == NULL)
        return NULL;

    for (unsigned int i = 0; i < elf_images_count; i++) {
        if (name_equals(elf_images[i].name, name))
            return &elf_images[i];
    }

    return NULL;
}

/* ------------------------------------------------------------- loader ---- */

/* Copy `bytes` from the image payload into freshly mapped user pages. */
static void copy_pages(struct uspace *space, uint64_t virt,
                       const unsigned char *source, uint64_t bytes)
{
    for (uint64_t offset = 0; offset < bytes; offset += USPACE_PAGE_SIZE) {
        uint64_t phys = 0;

        if (!uspace_translate(space, virt + offset, &phys, NULL))
            return;

        uint64_t chunk = bytes - offset;

        if (chunk > USPACE_PAGE_SIZE)
            chunk = USPACE_PAGE_SIZE;

        memcpy(phys_to_virt(phys), source + offset, chunk);
    }
}

static int load_program(struct uspace *space, const struct user_image *image,
                        int *image_status)
{
    const struct user_image_header *header =
        (const struct user_image_header *)image->data;
    int rc = user_image_validate(header, image->size);

    *image_status = rc;

    if (rc != USER_IMAGE_OK)
        return USER_EBADIMAGE;

    const unsigned char *payload = image->data + sizeof(*header);
    uint64_t text_pages = header->text_size / USPACE_PAGE_SIZE;
    uint64_t data_pages = header->mem_size / USPACE_PAGE_SIZE;
    uint64_t data_bytes = header->file_size - header->text_size;

    /* Code: present, user, never writable, executable. */
    for (uint64_t i = 0; i < text_pages; i++) {
        if (uspace_alloc_pages(space, header->load_addr + i * USPACE_PAGE_SIZE,
                               1, 0) != USPACE_OK)
            return USER_ENOMEM;
    }

    copy_pages(space, header->load_addr, payload, header->text_size);

    /* Data: writable, never executable; pmm hands out zeroed pages, so .bss
     * is already zero and only the file-backed part is copied. */
    for (uint64_t i = 0; i < data_pages; i++) {
        if (uspace_alloc_pages(space,
                               header->load_addr + header->text_size +
                                   i * USPACE_PAGE_SIZE,
                               1, USPACE_WRITE | USPACE_NX) != USPACE_OK)
            return USER_ENOMEM;
    }

    copy_pages(space, header->load_addr + header->text_size,
               payload + header->text_size, data_bytes);

    return USER_OK;
}

/* ---------------------------------------------------------- ELF loader ---- */

#define USER_MAX_ARGS 16u
#define USER_STACK_RESERVE 64u

/* Write through the kernel direct map; the caller has already mapped the
 * range and validated that it belongs to this user address space. */
static bool user_write(struct uspace *space, uint64_t virt, const void *source,
                       uint64_t bytes)
{
    const unsigned char *input = source;

    while (bytes > 0) {
        uint64_t phys = 0;

        if (!uspace_translate(space, virt, &phys, NULL))
            return false;

        uint64_t chunk = USPACE_PAGE_SIZE - (virt & (USPACE_PAGE_SIZE - 1u));

        if (chunk > bytes)
            chunk = bytes;

        memcpy(phys_to_virt(phys), input, chunk);
        virt += chunk;
        input += chunk;
        bytes -= chunk;
    }

    return true;
}

static bool user_zero(struct uspace *space, uint64_t virt, uint64_t bytes)
{
    while (bytes > 0) {
        uint64_t phys = 0;

        if (!uspace_translate(space, virt, &phys, NULL))
            return false;

        uint64_t chunk = USPACE_PAGE_SIZE - (virt & (USPACE_PAGE_SIZE - 1u));

        if (chunk > bytes)
            chunk = bytes;

        memset(phys_to_virt(phys), 0, chunk);
        virt += chunk;
        bytes -= chunk;
    }

    return true;
}

static bool user_write_u64(struct uspace *space, uint64_t virt, uint64_t value)
{
    return user_write(space, virt, &value, sizeof(value));
}

/* Initial process stack, System V style:
 *
 *   rsp+0                 argc
 *   rsp+8                 argv[0] ... argv[argc-1]
 *   rsp+8+8*argc          NULL
 *   rsp+16+8*argc         NULL                 (empty envp)
 *   rsp+24+8*argc         AT_NULL, 0           (auxv terminator)
 *   above that            argument strings
 *
 * rsp is 16-byte aligned at the first instruction. */
static int build_initial_stack(struct uspace *space, int argc,
                               const char *const *argv, uint64_t *rsp_out)
{
    if (argc < 0 || argc > (int)USER_MAX_ARGS)
        return USER_EARGS;

    if (argc > 0 && argv == NULL)
        return USER_EARGS;

    uint64_t pointers[USER_MAX_ARGS];
    uint64_t cursor = USPACE_STACK_TOP;

    for (int i = argc - 1; i >= 0; i--) {
        if (argv[i] == NULL)
            return USER_EARGS;

        uint64_t length = strlen(argv[i]) + 1u;

        if (length > cursor - USPACE_STACK_BASE)
            return USER_EARGS;

        cursor -= length;

        if (!user_write(space, cursor, argv[i], length))
            return USER_EARGS;

        pointers[i] = cursor;
    }

    cursor &= ~0xFull;

    uint64_t metadata = 8u + (uint64_t)(argc + 1) * 8u + 8u + 16u;

    if (cursor < USPACE_STACK_BASE + USER_STACK_RESERVE + metadata)
        return USER_EARGS;

    uint64_t rsp = (cursor - metadata) & ~0xFull;

    if (rsp < USPACE_STACK_BASE + USER_STACK_RESERVE)
        return USER_EARGS;

    uint64_t at = rsp;

    if (!user_write_u64(space, at, (uint64_t)argc))
        return USER_EARGS;
    at += 8;

    for (int i = 0; i < argc; i++) {
        if (!user_write_u64(space, at, pointers[i]))
            return USER_EARGS;
        at += 8;
    }

    /* argv NULL, envp NULL, and the AT_NULL auxv pair. */
    for (unsigned int i = 0; i < 4; i++) {
        if (!user_write_u64(space, at, 0))
            return USER_EARGS;
        at += 8;
    }

    if (at > cursor)
        return USER_EARGS;

    *rsp_out = rsp;
    return USER_OK;
}

static uint64_t elf_page_flags(uint32_t flags)
{
    uint64_t result = 0;

    if ((flags & PF_W) != 0)
        result |= USPACE_WRITE;

    if ((flags & PF_X) == 0)
        result |= USPACE_NX;

    return result;
}

static int load_elf_program(struct uspace *space, const void *image,
                            const struct elf_load_plan *plan,
                            int *image_status)
{
    for (uint32_t i = 0; i < plan->count; i++) {
        const struct elf_segment *segment = &plan->segments[i];

        if (uspace_alloc_pages(space, segment->page_start,
                               segment->page_count,
                               elf_page_flags(segment->flags)) != USPACE_OK)
            return USER_ENOMEM;

        if (segment->filesz > 0 &&
            !user_write(space, segment->vaddr,
                        (const unsigned char *)image + segment->offset,
                        segment->filesz)) {
            if (image_status != NULL)
                *image_status = ELF_EBOUNDS;
            return USER_EBADIMAGE;
        }

        if (segment->memsz > segment->filesz &&
            !user_zero(space, segment->vaddr + segment->filesz,
                       segment->memsz - segment->filesz)) {
            if (image_status != NULL)
                *image_status = ELF_EBOUNDS;
            return USER_EBADIMAGE;
        }
    }

    return USER_OK;
}

/* --------------------------------------------------------------- setup ---- */

static uint64_t build_frame(struct process *process, uint64_t entry,
                            uint64_t user_rsp)
{
    uint64_t top = process->stack_base + process->stack_size;
    uint64_t frame_addr = top - sizeof(struct interrupt_frame);
    struct interrupt_frame *frame = (struct interrupt_frame *)frame_addr;

    memset(frame, 0, sizeof(*frame));

    frame->rip = entry;
    frame->cs = GDT_USER_CS_SEL;
    frame->rflags = GDT_RFLAGS_USER;
    frame->rsp = user_rsp;
    frame->ss = GDT_USER_DS_SEL;

    return frame_addr;
}

int user_setup(struct process *process, const struct user_image *image,
               int *image_status)
{
    if (image_status != NULL)
        *image_status = USER_IMAGE_OK;

    if (process == NULL || image == NULL)
        return USER_EINVAL;

    struct uspace *space = uspace_create();

    if (space == NULL)
        return USER_ENOMEM;

    int rc = load_program(space, image, image_status);

    if (rc != USER_OK) {
        uspace_destroy(space);
        return rc;
    }

    /* One private page per process, so two processes that store a value at
     * the same virtual address never see each other's data. */
    if (uspace_alloc_pages(space, USPACE_DATA_ADDR, 1,
                           USPACE_WRITE | USPACE_NX) != USPACE_OK) {
        uspace_destroy(space);
        return USER_ENOMEM;
    }

    /* Stack; the page below it stays unmapped and acts as the guard. */
    if (uspace_alloc_pages(space, USPACE_STACK_BASE, USPACE_STACK_PAGES,
                           USPACE_WRITE | USPACE_NX) != USPACE_OK) {
        uspace_destroy(space);
        return USER_ENOMEM;
    }

    const struct user_image_header *header =
        (const struct user_image_header *)image->data;

    process->space = space;
    process->pml4_phys = space->pml4_phys;
    process->user_entry = header->entry;
    process->user_image_size = image->size;
    process->user_stack_top = USPACE_STACK_TOP;
    process->user_pages = space->user_pages;
    process->heap_pages = 0;
    process->vm_pages = 0;
    process->parent_pid = thread_current() != NULL ? thread_current()->pid
                                                   : PROC_PID_KERNEL;

    /* The ABI wants RSP % 16 == 8 at the first instruction, with a return
     * address in place: user code that returns from _start lands on a zero
     * address and faults instead of running into the stack. */
    uint64_t entry_rsp = USPACE_STACK_TOP - 8;

    uint64_t entry_phys = 0;

    if (uspace_translate(space, entry_rsp, &entry_phys, NULL))
        *(uint64_t *)phys_to_virt(entry_phys) = 0;

    process->rsp = build_frame(process, header->entry, entry_rsp);
    return USER_OK;
}

int user_setup_elf(struct process *process, const void *image, uint64_t size,
                   int argc, const char *const *argv, int *elf_status)
{
    if (elf_status != NULL)
        *elf_status = ELF_OK;

    if (process == NULL || image == NULL)
        return USER_EINVAL;

    struct elf_load_plan plan;
    int rc = elf_parse(image, size, &plan);

    if (rc != ELF_OK) {
        if (elf_status != NULL)
            *elf_status = rc;
        return USER_EBADIMAGE;
    }

    struct uspace *space = uspace_create();

    if (space == NULL)
        return USER_ENOMEM;

    rc = load_elf_program(space, image, &plan, elf_status);

    if (rc != USER_OK) {
        uspace_destroy(space);
        return rc;
    }

    if (uspace_alloc_pages(space, USPACE_DATA_ADDR, 1,
                           USPACE_WRITE | USPACE_NX) != USPACE_OK) {
        uspace_destroy(space);
        return USER_ENOMEM;
    }

    if (uspace_alloc_pages(space, USPACE_STACK_BASE, USPACE_STACK_PAGES,
                           USPACE_WRITE | USPACE_NX) != USPACE_OK) {
        uspace_destroy(space);
        return USER_ENOMEM;
    }

    uint64_t entry_rsp = 0;

    rc = build_initial_stack(space, argc, argv, &entry_rsp);

    if (rc != USER_OK) {
        uspace_destroy(space);
        return rc;
    }

    process->space = space;
    process->pml4_phys = space->pml4_phys;
    process->user_entry = plan.entry;
    process->user_image_size = size;
    process->user_stack_top = USPACE_STACK_TOP;
    process->user_pages = space->user_pages;
    process->heap_pages = 0;
    process->vm_pages = 0;
    process->parent_pid = thread_current() != NULL ? thread_current()->pid
                                                   : PROC_PID_KERNEL;
    process->rsp = build_frame(process, plan.entry, entry_rsp);
    return USER_OK;
}

void user_release(struct process *process)
{
    if (process == NULL || process->space == NULL)
        return;

    uspace_destroy((struct uspace *)process->space);
    process->space = NULL;
    process->pml4_phys = 0;
    process->user_pages = 0;
    process->heap_pages = 0;
    process->vm_pages = 0;
}

bool user_store_u32(const struct process *process, uint64_t uptr, uint32_t value)
{
    if (process == NULL || process->space == NULL)
        return false;

    return user_write((struct uspace *)process->space, uptr, &value,
                      sizeof(value));
}

void user_switch_to(struct process *process)
{
    uint64_t cr3;

    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    cr3 &= 0x000FFFFFFFFFF000ull;

    if (process != NULL && (process->flags & PROC_FLAG_USER) != 0) {
        tss_set_rsp0(process->stack_base + process->stack_size);

        if (cr3 != process->pml4_phys)
            uspace_activate((struct uspace *)process->space);

        return;
    }

    if (cr3 != uspace_kernel_pml4())
        uspace_activate_kernel();
}

/* -------------------------------------------------------------- faults ---- */

static bool fault_reporting;

static void report_address_class(uint64_t address)
{
    if (address >= USPACE_STACK_GUARD &&
        address < USPACE_STACK_BASE) {
        kprintf("[%u] address class: stack guard page (stack overflow)\n",
                (unsigned)thread_current()->pid);
    } else if (address >= USPACE_HEAP_BASE &&
               address < USPACE_HEAP_BASE + USER_HEAP_MAX_SIZE) {
        kprintf("[%u] address class: user heap\n",
                (unsigned)thread_current()->pid);
    } else if (address >= USPACE_MMAP_BASE &&
               address < USPACE_MMAP_BASE + USPACE_MMAP_SIZE) {
        kprintf("[%u] address class: anonymous mmap window\n",
                (unsigned)thread_current()->pid);
    } else if (address < USPACE_BASE) {
        kprintf("[%u] address class: kernel/supervisor memory\n",
                (unsigned)thread_current()->pid);
    }
}

uint64_t user_fault(struct interrupt_frame *frame, uint64_t vector)
{
    struct process *process = thread_current();

    if (!user_is_process(process))
        return 0;

    /* A fault while printing the previous one would recurse forever.  Halting
     * is safer than corrupting the kernel's own stack. */
    if (fault_reporting)
        cpu_halt_forever();

    fault_reporting = true;

    kprintf("\n[%u] USER FAULT: vector %u (%s), RIP=%p, error=0x%x\n",
            (unsigned)process->pid, (unsigned)vector,
            vector == 14 ? "page fault" : "protection/other",
            (void *)(uintptr_t)frame->rip, (unsigned)frame->error_code);

    if (vector == 14) {
        struct pf_info info = pf_decode(frame->error_code);
        uint64_t address = read_cr2();

        kprintf("[%u] faulting address %p\n", (unsigned)process->pid,
                (void *)(uintptr_t)address);
        kprintf("[%u] page fault: %s, %s, %s\n", (unsigned)process->pid,
                pf_kind_string(&info), pf_access_string(&info),
                info.user ? "user access" : "supervisor access");

        if (info.reserved)
            kprintf("[%u] page fault: reserved bit set\n",
                    (unsigned)process->pid);
        if (info.protection_key)
            kprintf("[%u] page fault: protection key violation\n",
                    (unsigned)process->pid);
        if (info.shadow_stack)
            kprintf("[%u] page fault: shadow stack violation\n",
                    (unsigned)process->pid);
        if (info.unknown != 0)
            kprintf("[%u] page fault: unknown error bits 0x%x\n",
                    (unsigned)process->pid, (unsigned)info.unknown);

        report_address_class(address);
    }

    kprintf("[%u] %s terminated (exit code %d), kernel continues\n",
            (unsigned)process->pid, process->name, -(int)vector);

    fault_reporting = false;

    /* Reuse the yield path: the process is queued as a zombie, the scheduler
     * picks the next task, and the reaper frees the address space. */
    return thread_exit_current(frame, -(int)vector);
}

const char *user_status_string(int status)
{
    switch (status) {
    case USER_OK:
        return "ok";
    case USER_EINVAL:
        return "invalid request";
    case USER_ENOENT:
        return "no such program";
    case USER_ENOMEM:
        return "out of memory";
    case USER_ENOTREADY:
        return "user mode not available";
    case USER_ENOSPC:
        return "process table full";
    case USER_EBADIMAGE:
        return "invalid program image";
    case USER_EARGS:
        return "arguments do not fit on the user stack";
    default:
        return "unknown error";
    }
}
