#ifndef PAVANOS_USYS_H
#define PAVANOS_USYS_H

/*
 * Raw int 0x80 wrappers.
 *
 * This is the lowest layer of the user-space library: one function per system
 * call, no policy. Every wrapper returns the kernel value unchanged, so a
 * negative result is a negated SYS_* error code (see <user_abi.h>). The
 * higher layers (stdio, file, process) turn those into API-specific results.
 */

#include <user_abi.h>

long sys_write(const char *buffer, unsigned long length);
long sys_read(char *buffer, unsigned long length);
long sys_read_timeout(char *buffer, unsigned long length,
                      unsigned long milliseconds);
long sys_yield(void);
long sys_sleep(unsigned long milliseconds);
long sys_getpid(void);
long sys_getppid(void);
void sys_exit(int status) __attribute__((noreturn));

long sys_spawn(const char *program, const char *const *argv, long argc);
long sys_spawn_fds(const char *program, const char *const *argv, long argc,
                   const struct user_spawn_fds *fds);
long sys_waitpid(long pid, int *status, long flags);

long sys_pipe(int fds[2]);
long sys_pipe_read(long fd, void *buffer, unsigned long length);
long sys_pipe_write(long fd, const void *buffer, unsigned long length);
long sys_dup(long fd);
long sys_dup2(long fd, long newfd);

long sys_mq_create(void);
long sys_mq_send(long fd, const void *message, unsigned long length);
long sys_mq_recv(long fd, void *message, unsigned long capacity);

/* Grow the caller's heap by `pages` 4 KiB pages. Returns the new total, or a
 * negative SYS_* code (the kernel picks the address). */
long sys_heap_grow(unsigned long pages);

/* Anonymous user mappings in the per-process mmap window.  A non-zero address
 * is an exact fixed request; zero asks the kernel to choose. */
long sys_mmap(void *addr, unsigned long length, long prot, long flags);
long sys_munmap(void *addr, unsigned long length);
long sys_mprotect(void *addr, unsigned long length, long prot);
long sys_vm_info(struct user_vm_info *info);

long sys_open(const char *path, long flags);
long sys_close(long fd);
long sys_fread(long fd, void *buffer, unsigned long length);
long sys_fwrite(long fd, const void *buffer, unsigned long length);
long sys_create(const char *path);
long sys_delete(const char *path);
long sys_stat(const char *path, struct user_stat *status);
long sys_mkdir(const char *path);
long sys_rmdir(const char *path);
long sys_opendir(const char *path);
long sys_readdir(long dirfd, struct user_dirent *entry);
long sys_closedir(long dirfd);

#endif
