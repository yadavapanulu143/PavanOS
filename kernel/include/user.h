#ifndef PAVANOS_USER_H
#define PAVANOS_USER_H

#include <isr.h>
#include <proc.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * User processes: address space setup, ring 3 entry, fault containment.
 *
 * A user process is a normal PCB with PROC_FLAG_USER plus its own PML4, a
 * private data page and a stack inside PML4[1].  It shares the round-robin
 * scheduler with kernel threads: the switch itself stays in thread.c, this
 * file only builds the address space, the iretq frame and the cleanup.
 */

/* One embedded flat program (see user_image.h for the file format). */
struct user_image {
    const char *name;
    const unsigned char *data;
    unsigned int size;
};

/* One embedded ELF64 program (see elf.h for the load plan). */
struct elf_image {
    const char *name;
    const unsigned char *data;
    unsigned int size;
};

/* Generated at build time from the sources in user/ by mkuser.py. */
extern const struct user_image user_images[];
extern const unsigned int user_images_count;
extern const struct elf_image elf_images[];
extern const unsigned int elf_images_count;

enum {
    USER_OK = 0,
    USER_EINVAL = -1,
    USER_ENOENT = -2,
    USER_ENOMEM = -3,
    USER_ENOTREADY = -4,
    USER_EBADIMAGE = -5,
    USER_ENOSPC = -6,
    USER_EARGS = -7,
};

/* Reserve the kernel PML4 slots and install the syscall and fault hooks. */
int user_init(void);
bool user_ready(void);

/* Look up an embedded program by name (case insensitive). */
const struct user_image *user_find(const char *name);
const struct user_image *user_image_at(unsigned int index);
unsigned int user_image_total(void);
const struct elf_image *elf_find(const char *name);
const struct elf_image *elf_image_at(unsigned int index);
unsigned int elf_image_total(void);

/* Build the address space and the ring 3 frame for a freshly created PCB.
 * Returns USER_OK or a negative USER_* code (USER_EBADIMAGE with
 * *image_status set when the payload is rejected). */
int user_setup(struct process *process, const struct user_image *image,
               int *image_status);

/* Build an address space from a validated ELF64 image and construct the
 * initial stack (argc, argv, empty envp and an AT_NULL auxv). */
int user_setup_elf(struct process *process, const void *image, uint64_t size,
                   int argc, const char *const *argv, int *elf_status);

/* Release the address space of a terminated process (called by the reaper). */
void user_release(struct process *process);

/* Copy one 32-bit value into a user address (the parent of a blocked WAIT
 * receives the child's exit status this way). */
bool user_store_u32(const struct process *process, uint64_t uptr, uint32_t value);

/* Apply the address space of the process that is about to run. */
void user_switch_to(struct process *process);

/* Exception raised in ring 3: terminate the process and reschedule. */
uint64_t user_fault(struct interrupt_frame *frame, uint64_t vector);

bool user_is_process(const struct process *process);
const char *user_status_string(int status);

#endif
