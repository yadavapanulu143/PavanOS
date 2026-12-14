/* FERRORS: missing files, bad descriptors, bad pointers and empty I/O. */

#include "runtime.h"

static int fail(const char *where, long expected, long actual)
{
    uputs("FERRORS: ");
    uputs(where);
    uputs(" expected ");
    uputn(expected);
    uputs(", got ");
    uputn(actual);
    uputs("\n");
    return 1;
}

int main(void)
{
    char byte = 'x';
    struct user_dirent entry;
    long rc;

    rc = sys_open("\\MISSING.TXT", USER_O_RDONLY);
    if (rc != -SYS_ENOENT)
        return fail("open missing", -SYS_ENOENT, rc);

    rc = sys_close(99);
    if (rc != -SYS_EBADF)
        return fail("close bad fd", -SYS_EBADF, rc);

    rc = sys_close(0x100000000L);
    if (rc != -SYS_EBADF)
        return fail("close truncated fd", -SYS_EBADF, rc);

    rc = sys_fread(0x100000000L, &byte, 1);
    if (rc != -SYS_EBADF)
        return fail("read truncated fd", -SYS_EBADF, rc);

    rc = sys_fread(99, &byte, 1);
    if (rc != -SYS_EBADF)
        return fail("read bad fd", -SYS_EBADF, rc);

    rc = sys_fwrite(99, &byte, 1);
    if (rc != -SYS_EBADF)
        return fail("write bad fd", -SYS_EBADF, rc);

    rc = sys_readdir(99, &entry);
    if (rc != -SYS_EBADF)
        return fail("readdir bad fd", -SYS_EBADF, rc);

    rc = sys_opendir("\\MISSING.DIR");
    if (rc != -SYS_ENOENT)
        return fail("opendir missing", -SYS_ENOENT, rc);

    rc = sys_open((const char *)0x100000UL, USER_O_RDONLY);
    if (rc != -SYS_EFAULT)
        return fail("kernel path", -SYS_EFAULT, rc);

    long fd = sys_open("\\USER.TXT", USER_O_RDONLY);

    if (fd < 0)
        return fail("open", 0, fd);

    rc = sys_fwrite(fd, &byte, 1);
    if (rc != -SYS_EBADF)
        return fail("write read-only fd", -SYS_EBADF, rc);

    rc = sys_fread(fd, (void *)1, 4);
    if (rc != -SYS_EFAULT)
        return fail("unmapped buffer", -SYS_EFAULT, rc);

    rc = sys_fread(fd, (void *)0x100000UL, 4);
    if (rc != -SYS_EFAULT)
        return fail("kernel buffer", -SYS_EFAULT, rc);

    rc = sys_fread(fd, &byte, 0);
    if (rc != 0)
        return fail("zero-length read", 0, rc);

    if (sys_close(fd) < 0)
        return fail("close", 0, -1);

    rc = sys_fread(fd, &byte, 1);
    if (rc != -SYS_EBADF)
        return fail("read after close", -SYS_EBADF, rc);

    long write_fd = sys_open("\\USER.TXT", USER_O_WRONLY);

    if (write_fd < 0)
        return fail("open write", 0, write_fd);

    rc = sys_fwrite(write_fd, &byte, 0);
    if (rc != 0)
        return fail("zero-length write", 0, rc);

    if (sys_close(write_fd) < 0)
        return fail("close write", 0, -1);

    rc = sys_stat("\\USER.TXT", (struct user_stat *)0x100000UL);
    if (rc != -SYS_EFAULT)
        return fail("kernel stat buffer", -SYS_EFAULT, rc);

    uputs("FERRORS: OK\n");
    return 0;
}
