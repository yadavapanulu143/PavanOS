/* FSTAT: query file metadata and report a missing file. */

#include "runtime.h"

static int fail(const char *where, long error)
{
    uputs("FSTAT: ");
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
    struct user_stat status;

    long rc = sys_stat("\\USER.TXT", &status);

    if (rc < 0)
        return fail("stat", rc);

    uputs("FSTAT: USER.TXT type ");
    uputs(status.type == USER_TYPE_DIR ? "dir" : "file");
    uputs(", size ");
    uputn((long)status.size);
    uputc('\n');

    if (status.type != USER_TYPE_FILE || status.size == 0) {
        uputs("FSTAT: metadata is wrong\n");
        return 1;
    }

    rc = sys_stat("\\MISSING.TXT", &status);

    if (rc != -SYS_ENOENT) {
        uputs("FSTAT: a missing file did not report ENOENT\n");
        return 1;
    }

    uputs("FSTAT: missing file reports ENOENT\n");
    uputs("FSTAT: OK\n");
    return 0;
}
