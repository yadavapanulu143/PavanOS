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
#include <gdt.h>
#include <kstring.h>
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

void user_release(struct process *process)
{
    if (process == NULL || process->space == NULL)
        return;

    uspace_destroy((struct uspace *)process->space);
    process->space = NULL;
    process->pml4_phys = 0;
    process->user_pages = 0;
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

uint64_t user_fault(struct interrupt_frame *frame, uint64_t vector)
{
    struct process *process = thread_current();

    if (!user_is_process(process))
        return 0;

    kprintf("\n[%u] USER FAULT: vector %u (%s), RIP=%p, error=0x%x\n",
            (unsigned)process->pid, (unsigned)vector,
            vector == 14 ? "page fault" : "protection/other",
            (void *)(uintptr_t)frame->rip, (unsigned)frame->error_code);

    if (vector == 14)
        kprintf("[%u] faulting address %p\n", (unsigned)process->pid,
                (void *)(uintptr_t)read_cr2());

    kprintf("[%u] %s terminated (exit code %d), kernel continues\n",
            (unsigned)process->pid, process->name, -(int)vector);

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
    default:
        return "unknown error";
    }
}
