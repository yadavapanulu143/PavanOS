/* FAPPEND: append to an existing file and read the result back. */

#include "runtime.h"

static int fail(const char *where, long error)
{
    uputs("FAPPEND: ");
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
    const char *line = "appended line\n";
    long fd = sys_open("\\USER.TXT", USER_O_WRONLY | USER_O_APPEND);

    if (fd < 0)
        return fail("open", fd);

    long added = sys_fwrite(fd, line, ustrlen(line));

    if (added < 0) {
        sys_close(fd);
        return fail("append", added);
    }

    if (sys_close(fd) < 0)
        return fail("close", -1);

    char buffer[128];
    long read_fd = sys_open("\\USER.TXT", USER_O_RDONLY);

    if (read_fd < 0)
        return fail("reopen", read_fd);

    long got = sys_fread(read_fd, buffer, sizeof(buffer) - 1);

    sys_close(read_fd);

    if (got < 0)
        return fail("read", got);

    buffer[got] = '\0';

    uputs("FAPPEND: appended ");
    uputn(added);
    uputs(" bytes\n");
    uputs(buffer);

    if (ustrstr(buffer, "hello from ring 3") == 0 ||
        ustrstr(buffer, "appended line") == 0) {
        uputs("FAPPEND: contents are wrong\n");
        return 1;
    }

    uputs("FAPPEND: OK\n");
    return 0;
}
