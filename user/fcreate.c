/* FCREATE: create a file, write it, stat it, and check a 4 KiB buffer. */

#include "runtime.h"

static char boundary[4096];

static int fail(const char *where, long error)
{
    uputs("FCREATE: ");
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
    (void)sys_delete("\\USER.TXT");

    long fd = sys_create("\\USER.TXT");

    if (fd < 0)
        return fail("create", fd);

    const char *text = "hello from ring 3\n";
    long written = sys_fwrite(fd, text, ustrlen(text));

    if (written < 0) {
        sys_close(fd);
        return fail("write", written);
    }

    if (sys_close(fd) < 0)
        return fail("close", -1);

    struct user_stat status;

    if (sys_stat("\\USER.TXT", &status) < 0)
        return fail("stat", -1);

    uputs("FCREATE: wrote ");
    uputn(written);
    uputs(" bytes, stat size ");
    uputn((long)status.size);
    uputc('\n');

    if (status.size != (unsigned long)written ||
        status.type != USER_TYPE_FILE) {
        uputs("FCREATE: stat does not match the write\n");
        return 1;
    }

    for (unsigned long i = 0; i < sizeof(boundary); i++)
        boundary[i] = 'A';

    (void)sys_delete("\\BOUND.TXT");

    long big = sys_create("\\BOUND.TXT");

    if (big < 0)
        return fail("boundary create", big);

    long full = sys_fwrite(big, boundary, sizeof(boundary));

    if (full != (long)sizeof(boundary)) {
        sys_close(big);
        return fail("boundary write", full);
    }

    long too_big = sys_fwrite(big, boundary, sizeof(boundary) + 1);

    if (too_big != -SYS_EINVAL) {
        sys_close(big);
        return fail("oversize write", too_big);
    }

    if (sys_close(big) < 0)
        return fail("boundary close", -1);

    struct user_stat bounded;

    if (sys_stat("\\BOUND.TXT", &bounded) < 0)
        return fail("boundary stat", -1);

    if (bounded.size != sizeof(boundary)) {
        uputs("FCREATE: boundary file has the wrong size\n");
        return 1;
    }

    if (sys_delete("\\BOUND.TXT") < 0)
        return fail("boundary delete", -1);

    uputs("FCREATE: OK\n");
    return 0;
}
