/*
 * Legacy ring 3 runtime: raw system call wrappers and the milestone 9-12
 * helper functions.
 *
 * The wrappers stay here because every user image links this object. The
 * helpers are thin aliases over the standard library (user/lib), so there is
 * only one implementation of each string, memory and console routine.
 */

#include "runtime.h"

#include <umemory.h>
#include <ustdio.h>
#include <ustdlib.h>
#include <ustring.h>

static inline long syscall3(long number, long a0, long a1, long a2)
{
    long result;

    __asm__ volatile("int $0x80"
                     : "=a"(result)
                     : "a"(number), "D"(a0), "S"(a1), "d"(a2)
                     : "rcx", "r11", "memory");

    return result;
}

static inline long syscall4(long number, long a0, long a1, long a2, long a3)
{
    long result;
    register long r10 __asm__("r10") = a3;

    __asm__ volatile("int $0x80"
                     : "=a"(result)
                     : "a"(number), "D"(a0), "S"(a1), "d"(a2), "r"(r10)
                     : "rcx", "r11", "memory");

    return result;
}

long sys_write(const char *buffer, unsigned long length)
{
    return syscall3(SYS_WRITE, (long)buffer, (long)length, 0);
}

long sys_read(char *buffer, unsigned long length)
{
    return syscall3(SYS_READ, (long)buffer, (long)length, 0);
}

long sys_read_timeout(char *buffer, unsigned long length,
                      unsigned long milliseconds)
{
    return syscall3(SYS_READ_TIMEOUT, (long)buffer, (long)length,
                    (long)milliseconds);
}

long sys_yield(void)
{
    return syscall3(SYS_YIELD, 0, 0, 0);
}

long sys_sleep(unsigned long milliseconds)
{
    return syscall3(SYS_SLEEP, (long)milliseconds, 0, 0);
}

long sys_getpid(void)
{
    return syscall3(SYS_GETPID, 0, 0, 0);
}

long sys_getppid(void)
{
    return syscall3(SYS_GETPPID, 0, 0, 0);
}

long sys_spawn(const char *program, const char *const *argv, long argc)
{
    return syscall3(SYS_SPAWN, (long)program, (long)argv, argc);
}

long sys_spawn_fds(const char *program, const char *const *argv, long argc,
                   const struct user_spawn_fds *fds)
{
    return syscall4(SYS_SPAWN_FDS, (long)program, (long)argv, argc, (long)fds);
}

long sys_waitpid(long pid, int *status, long flags)
{
    return syscall3(SYS_WAIT, pid, (long)status, flags);
}

long sys_pipe(int fds[2])
{
    return syscall3(SYS_PIPE, (long)fds, 0, 0);
}

long sys_pipe_read(long fd, void *buffer, unsigned long length)
{
    return syscall3(SYS_PIPE_READ, fd, (long)buffer, (long)length);
}

long sys_pipe_write(long fd, const void *buffer, unsigned long length)
{
    return syscall3(SYS_PIPE_WRITE, fd, (long)buffer, (long)length);
}

long sys_dup(long fd)
{
    return syscall3(SYS_DUP, fd, 0, 0);
}

long sys_dup2(long fd, long newfd)
{
    return syscall3(SYS_DUP2, fd, newfd, 0);
}

long sys_mq_create(void)
{
    return syscall3(SYS_MQ_CREATE, 0, 0, 0);
}

long sys_mq_send(long fd, const void *message, unsigned long length)
{
    return syscall3(SYS_MQ_SEND, fd, (long)message, (long)length);
}

long sys_mq_recv(long fd, void *message, unsigned long capacity)
{
    return syscall3(SYS_MQ_RECV, fd, (long)message, (long)capacity);
}

long sys_heap_grow(unsigned long pages)
{
    return syscall3(SYS_HEAP_GROW, (long)pages, 0, 0);
}

long sys_mmap(void *addr, unsigned long length, long prot, long flags)
{
    return syscall4(SYS_MMAP, (long)addr, (long)length, prot, flags);
}

long sys_munmap(void *addr, unsigned long length)
{
    return syscall3(SYS_MUNMAP, (long)addr, (long)length, 0);
}

long sys_mprotect(void *addr, unsigned long length, long prot)
{
    return syscall3(SYS_MPROTECT, (long)addr, (long)length, prot);
}

long sys_vm_info(struct user_vm_info *info)
{
    return syscall3(SYS_VM_INFO, (long)info, 0, 0);
}

long sys_open(const char *path, long flags)
{
    return syscall3(SYS_OPEN, (long)path, flags, 0);
}

long sys_close(long fd)
{
    return syscall3(SYS_CLOSE, fd, 0, 0);
}

long sys_fread(long fd, void *buffer, unsigned long length)
{
    return syscall3(SYS_FREAD, fd, (long)buffer, (long)length);
}

long sys_fwrite(long fd, const void *buffer, unsigned long length)
{
    return syscall3(SYS_FWRITE, fd, (long)buffer, (long)length);
}

long sys_create(const char *path)
{
    return syscall3(SYS_CREATE, (long)path, 0, 0);
}

long sys_delete(const char *path)
{
    return syscall3(SYS_DELETE, (long)path, 0, 0);
}

long sys_stat(const char *path, struct user_stat *status)
{
    return syscall3(SYS_STAT, (long)path, (long)status, 0);
}

long sys_mkdir(const char *path)
{
    return syscall3(SYS_MKDIR, (long)path, 0, 0);
}

long sys_rmdir(const char *path)
{
    return syscall3(SYS_RMDIR, (long)path, 0, 0);
}

long sys_opendir(const char *path)
{
    return syscall3(SYS_OPENDIR, (long)path, 0, 0);
}

long sys_readdir(long dirfd, struct user_dirent *entry)
{
    return syscall3(SYS_READDIR, dirfd, (long)entry, 0);
}

long sys_closedir(long dirfd)
{
    return syscall3(SYS_CLOSEDIR, dirfd, 0, 0);
}

void sys_exit(int status)
{
    syscall3(SYS_EXIT, status, 0, 0);

    for (;;)
        __asm__ volatile("pause");     /* not reached: the kernel never returns */
}

void uputc(char c)
{
    sys_write(&c, 1);
}

void uputs(const char *text)
{
    if (text == NULL)
        return;

    unsigned long length = strlen(text);

    if (length > 0)
        sys_write(text, length);
}

/* Kept self-contained so the legacy images do not pull in the formatter. */
void uputn(long value)
{
    char digits[24];
    int count = 0;
    unsigned long magnitude;

    if (value < 0) {
        uputc('-');
        magnitude = (unsigned long)(-(value + 1)) + 1ul;
    } else {
        magnitude = (unsigned long)value;
    }

    if (magnitude == 0)
        digits[count++] = '0';

    while (magnitude > 0) {
        digits[count++] = (char)('0' + (magnitude % 10));
        magnitude /= 10;
    }

    while (count > 0)
        uputc(digits[--count]);
}

void uputhex(unsigned long value)
{
    static const char digits[] = "0123456789ABCDEF";
    char buffer[18];
    int count = 0;

    buffer[count++] = '0';
    buffer[count++] = 'x';

    if (value == 0) {
        buffer[count++] = '0';
    } else {
        char reversed[16];
        int used = 0;

        while (value > 0) {
            reversed[used++] = digits[value & 0xF];
            value >>= 4;
        }

        while (used > 0)
            buffer[count++] = reversed[--used];
    }

    for (int i = 0; i < count; i++)
        uputc(buffer[i]);
}

unsigned long ustrlen(const char *text)
{
    return (unsigned long)strlen(text);
}

int ustrcmp(const char *left, const char *right)
{
    return strcmp(left, right);
}

char *ustrcpy(char *dst, const char *src)
{
    return strcpy(dst, src);
}

char *ustrncpy(char *dst, const char *src, unsigned long size)
{
    if (dst == NULL || size == 0)
        return dst;

    if (src == NULL)
        src = "";

    size_t used = strnlen(src, (size_t)size - 1);

    memcpy(dst, src, used);
    dst[used] = '\0';
    return dst;
}

char *ustrcat(char *dst, const char *src)
{
    return strcat(dst, src);
}

char *ustrstr(const char *text, const char *needle)
{
    return strstr(text, needle);
}

char *uitoa(long value, char *buffer)
{
    return itoa(value, buffer);
}

void *umemset(void *dst, int value, unsigned long length)
{
    return memset(dst, value, (size_t)length);
}

void *umemcpy(void *dst, const void *src, unsigned long length)
{
    return memcpy(dst, src, (size_t)length);
}

int umemcmp(const void *left, const void *right, unsigned long length)
{
    return memcmp(left, right, (size_t)length);
}

long ureadline(char *buffer, unsigned long size)
{
    if (buffer == NULL || size == 0)
        return -SYS_EINVAL;

    unsigned long used = 0;

    while (used + 1 < size) {
        int c = getchar();

        if (c == EOF)
            return -SYS_EIO;

        buffer[used++] = (char)c;

        if (c == '\n')
            break;
    }

    buffer[used] = '\0';
    return (long)used;
}
