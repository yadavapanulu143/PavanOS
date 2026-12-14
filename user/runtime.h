#ifndef PAVANOS_USER_RUNTIME_H
#define PAVANOS_USER_RUNTIME_H

/*
 * Minimal ring 3 runtime: system call wrappers, string and memory helpers,
 * console input/output and file handling. No hosted libc is used.
 */

#include <user_abi.h>

/* Private data page, mapped RW/NX in every user process. */
#define USER_DATA_ADDR ((volatile long *)0x0000008000100000UL)

/* Console. */
long sys_write(const char *buffer, unsigned long length);
long sys_read(char *buffer, unsigned long length);
long sys_yield(void);
long sys_sleep(unsigned long milliseconds);
long sys_getpid(void);
long sys_getppid(void);
void sys_exit(int status) __attribute__((noreturn));

/* Process management. */
long sys_spawn(const char *program, const char *const *argv, long argc);
long sys_waitpid(long pid, int *status, long flags);

/* File system. */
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

/* Console output. */
void uputc(char c);
void uputs(const char *text);
void uputn(long value);
void uputhex(unsigned long value);

/* Console input: reads until newline or the buffer is full. */
long ureadline(char *buffer, unsigned long size);

/* String and memory helpers. */
unsigned long ustrlen(const char *text);
int ustrcmp(const char *left, const char *right);
char *ustrcpy(char *dst, const char *src);
char *ustrncpy(char *dst, const char *src, unsigned long size);
char *ustrcat(char *dst, const char *src);
char *ustrstr(const char *text, const char *needle);
char *uitoa(long value, char *buffer);

void *umemset(void *dst, int value, unsigned long length);
void *umemcpy(void *dst, const void *src, unsigned long length);
int umemcmp(const void *left, const void *right, unsigned long length);

/* Short description of a negative system call result. */
const char *uerrstr(long error);

#endif
