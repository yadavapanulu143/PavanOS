#ifndef PAVANOS_USER_EXEC_H
#define PAVANOS_USER_EXEC_H

#include <proc.h>
#include <stdint.h>

/*
 * Starting ring 3 programs.
 *
 * The shell (RUN, EXEC, SPAWN) and SYS_SPAWN share this module. A program is
 * looked up as an embedded PEXE image, then as an embedded ELF64 image, then
 * as a file on C:. A failed load leaves no process behind: the thread layer
 * only publishes the PCB after the address space is complete.
 */

#define USER_EXEC_MAX_FILE 65536u
#define USER_EXEC_MAX_ARGS 16

/* Start `program` (embedded name or path) with argc/argv. Returns the child
 * pid or a negative SYS_* error. `detail` receives the loader status. */
int user_exec_spawn(const char *program, int argc, const char *const *argv,
                    int *detail);

/* Same, with descriptors inherited by the child.  Seeds do not own a
 * reference; the child install retains one. */
int user_exec_spawn_seeded(const char *program, int argc,
                           const char *const *argv,
                           const struct fd_seed *seeds, int seed_count,
                           int stdin_fd, int stdout_fd, int *detail);

/* SYS_SPAWN: copy the name and argv out of user memory, then spawn. Returns
 * the child pid or a negative SYS_* error. */
int64_t user_exec_dispatch(struct process *caller, uint64_t program_ptr,
                           uint64_t argv_ptr, uint64_t argc);

/* SYS_SPAWN_FDS: like SYS_SPAWN, plus a user_spawn_fds structure whose
 * descriptors are copied from the caller. */
int64_t user_exec_dispatch_fds(struct process *caller, uint64_t program_ptr,
                               uint64_t argv_ptr, uint64_t argc,
                               uint64_t fds_ptr);

#endif
