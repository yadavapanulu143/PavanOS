/* FMULTI: two processes use their own pid-named file at the same time. */

#include "runtime.h"

static int fail(const char *where, long error)
{
    uputs("FMULTI: ");
    uputs(where);
    uputs(" failed: ");
    uputn(error);
    uputs(" (");
    uputs(uerrstr(error));
    uputs(")\n");
    return 1;
}

int main(void)
{
    long pid = sys_getpid();
    char path[32];
    char text[32];
    char buffer[32];

    ustrcpy(path, "\\F");
    uitoa(pid, path + ustrlen(path));
    ustrcat(path, ".TXT");

    ustrcpy(text, "pid ");
    uitoa(pid, text + ustrlen(text));
    ustrcat(text, "\n");

    (void)sys_delete(path);

    long fd = sys_create(path);

    if (fd < 0)
        return fail("create", fd);

    long written = sys_fwrite(fd, text, ustrlen(text));

    if (written < 0) {
        sys_close(fd);
        return fail("write", written);
    }

    if (sys_close(fd) < 0)
        return fail("close", -1);

    sys_sleep(200);

    fd = sys_open(path, USER_O_RDONLY);

    if (fd < 0)
        return fail("reopen", fd);

    long got = sys_fread(fd, buffer, sizeof(buffer) - 1);

    sys_close(fd);

    if (got < 0)
        return fail("read", got);

    buffer[got] = '\0';

    if (ustrcmp(buffer, text) != 0) {
        uputs("FMULTI: read back a different value\n");
        return 1;
    }

    if (sys_delete(path) < 0)
        return fail("delete", -1);

    uputs("FMULTI: pid ");
    uputn(pid);
    uputs(" wrote and read ");
    uputn(got);
    uputs(" bytes\n");
    uputs("FMULTI: OK\n");
    return 0;
}
