/*
 * Ring 3 runtime.
 *
 * The system call ABI is int 0x80 with the number in rax and the arguments in
 * rdi/rsi/rdx.  The kernel saves every register on entry, so only rax carries
 * a result back.
 */

#include "runtime.h"

static inline long syscall3(long number, long a0, long a1, long a2)
{
    long result;

    __asm__ volatile("int $0x80"
                     : "=a"(result)
                     : "a"(number), "D"(a0), "S"(a1), "d"(a2)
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

long sys_waitpid(long pid, int *status, long flags)
{
    return syscall3(SYS_WAIT, pid, (long)status, flags);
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
    unsigned long length = 0;

    while (text[length] != '\0')
        length++;

    if (length > 0)
        sys_write(text, length);
}

void uputn(long value)
{
    char digits[24];
    int count = 0;
    unsigned long magnitude;

    if (value < 0) {
        uputc('-');
        magnitude = (unsigned long)(-value);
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
    unsigned long length = 0;

    while (text[length] != '\0')
        length++;

    return length;
}

int ustrcmp(const char *left, const char *right)
{
    while (*left != '\0' && *left == *right) {
        left++;
        right++;
    }

    return (unsigned char)*left - (unsigned char)*right;
}

char *ustrcpy(char *dst, const char *src)
{
    char *start = dst;

    while ((*dst++ = *src++) != '\0')
        ;

    return start;
}

char *ustrncpy(char *dst, const char *src, unsigned long size)
{
    char *start = dst;
    unsigned long used = 0;

    while (used + 1 < size && src[used] != '\0') {
        dst[used] = src[used];
        used++;
    }

    if (size > 0)
        dst[used] = '\0';

    return start;
}

char *ustrcat(char *dst, const char *src)
{
    ustrcpy(dst + ustrlen(dst), src);
    return dst;
}

char *ustrstr(const char *text, const char *needle)
{
    unsigned long length = ustrlen(needle);

    if (length == 0)
        return (char *)text;

    for (; *text != '\0'; text++) {
        unsigned long i = 0;

        while (i < length && text[i] == needle[i])
            i++;

        if (i == length)
            return (char *)text;
    }

    return 0;
}

char *uitoa(long value, char *buffer)
{
    char digits[24];
    char *start = buffer;
    int count = 0;
    unsigned long magnitude;

    if (value < 0) {
        *buffer++ = '-';
        magnitude = (unsigned long)(-value);
    } else {
        magnitude = (unsigned long)value;
    }

    do {
        digits[count++] = (char)('0' + (magnitude % 10));
        magnitude /= 10;
    } while (magnitude > 0);

    while (count > 0)
        *buffer++ = digits[--count];

    *buffer = '\0';
    return start;
}

long ureadline(char *buffer, unsigned long size)
{
    unsigned long used = 0;

    if (buffer == 0 || size == 0)
        return -SYS_EINVAL;

    while (used + 1 < size) {
        long got = sys_read(buffer + used, 1);

        if (got < 0)
            return got;

        if (got == 0) {
            sys_yield();
            continue;
        }

        char c = buffer[used++];

        if (c == '\n')
            break;
    }

    buffer[used] = '\0';
    return (long)used;
}

const char *uerrstr(long error)
{
    if (error >= 0)
        return "ok";

    switch (-error) {
    case SYS_EPERM:        return "operation not permitted";
    case SYS_ENOENT:       return "no such file or directory";
    case SYS_EIO:          return "I/O error";
    case SYS_ENOEXEC:      return "not an executable";
    case SYS_EBADF:        return "bad file descriptor";
    case SYS_ECHILD:       return "no such child process";
    case SYS_ENOMEM:       return "out of memory";
    case SYS_EFAULT:       return "bad user pointer";
    case SYS_EEXIST:       return "already exists";
    case SYS_ENODEV:       return "volume not formatted";
    case SYS_ENOTDIR:      return "not a directory";
    case SYS_EISDIR:       return "is a directory";
    case SYS_EINVAL:       return "invalid argument";
    case SYS_EMFILE:       return "too many open files";
    case SYS_EFBIG:        return "file too large";
    case SYS_ENOSPC:       return "no space left";
    case SYS_EROFS:        return "read-only file system";
    case SYS_ERANGE:       return "out of range";
    case SYS_ENAMETOOLONG: return "name too long";
    case SYS_ENOSYS:       return "not implemented";
    case SYS_ENOTEMPTY:    return "directory not empty";
    case SYS_ENOTSUP:      return "not supported";
    default:               return "unknown error";
    }
}

/* Freestanding helpers: gcc may emit calls to these. */
void *memset(void *dst, int value, unsigned long length)
{
    unsigned char *bytes = dst;

    for (unsigned long i = 0; i < length; i++)
        bytes[i] = (unsigned char)value;

    return dst;
}

void *memcpy(void *dst, const void *src, unsigned long length)
{
    unsigned char *out = dst;
    const unsigned char *in = src;

    for (unsigned long i = 0; i < length; i++)
        out[i] = in[i];

    return dst;
}

void *memmove(void *dst, const void *src, unsigned long length)
{
    unsigned char *out = dst;
    const unsigned char *in = src;

    if (out < in) {
        for (unsigned long i = 0; i < length; i++)
            out[i] = in[i];
    } else {
        for (unsigned long i = length; i > 0; i--)
            out[i - 1] = in[i - 1];
    }

    return dst;
}

#ifndef USER_ELF
int main(void);
#endif

void *umemset(void *dst, int value, unsigned long length)
{
    return memset(dst, value, length);
}

void *umemcpy(void *dst, const void *src, unsigned long length)
{
    return memcpy(dst, src, length);
}

int umemcmp(const void *left, const void *right, unsigned long length)
{
    const unsigned char *a = left;
    const unsigned char *b = right;

    for (unsigned long i = 0; i < length; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }

    return 0;
}

#ifndef USER_ELF
__attribute__((section(".text.start"), noreturn))
void _start(void)
{
    sys_exit(main());
}
#endif
