/* FDIR: enumerate the root directory. */

#include "runtime.h"

static int fail(const char *where, long error)
{
    uputs("FDIR: ");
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
    long dir = sys_opendir("\\");

    if (dir < 0)
        return fail("opendir", dir);

    struct user_dirent entry;
    int count = 0;
    int saw_user = 0;
    long rc;

    while ((rc = sys_readdir(dir, &entry)) == 1) {
        uputs("FDIR: ");
        uputs(entry.name);
        uputs(entry.type == USER_TYPE_DIR ? " <DIR> " : " ");
        uputn((long)entry.size);
        uputc('\n');

        if (ustrcmp(entry.name, "USER.TXT") == 0)
            saw_user = 1;

        count++;
    }

    if (sys_closedir(dir) < 0)
        return fail("closedir", -1);

    if (rc < 0)
        return fail("readdir", rc);

    uputs("FDIR: entries ");
    uputn(count);
    uputc('\n');

    if (count == 0 || !saw_user) {
        uputs("FDIR: USER.TXT is missing\n");
        return 1;
    }

    uputs("FDIR: OK\n");
    return 0;
}
