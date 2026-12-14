/* FREMOVE: create a directory and a file, then remove both. */

#include "runtime.h"

static int fail(const char *where, long error)
{
    uputs("FREMOVE: ");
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
    (void)sys_delete("\\USERDIR\\TEMP.TXT");
    (void)sys_rmdir("\\USERDIR");

    long rc = sys_mkdir("\\USERDIR");

    if (rc < 0 && rc != -SYS_EEXIST)
        return fail("mkdir", rc);

    struct user_stat status;

    if (sys_stat("\\USERDIR", &status) < 0)
        return fail("stat dir", -1);

    if (status.type != USER_TYPE_DIR) {
        uputs("FREMOVE: USERDIR is not a directory\n");
        return 1;
    }

    long fd = sys_create("\\USERDIR\\TEMP.TXT");

    if (fd < 0)
        return fail("create temp", fd);

    if (sys_fwrite(fd, "temp\n", 5) != 5) {
        sys_close(fd);
        return fail("write temp", -1);
    }

    if (sys_close(fd) < 0)
        return fail("close temp", -1);

    rc = sys_delete("\\USERDIR\\TEMP.TXT");

    if (rc < 0)
        return fail("delete temp", rc);

    rc = sys_rmdir("\\USERDIR");

    if (rc < 0)
        return fail("rmdir", rc);

    rc = sys_stat("\\USERDIR", &status);

    if (rc != -SYS_ENOENT) {
        uputs("FREMOVE: removed directory is still visible\n");
        return 1;
    }

    uputs("FREMOVE: OK\n");
    return 0;
}
