/* FHOLD: exits with a file descriptor still open. */

#include "runtime.h"

static int fail(const char *where, long error)
{
    uputs("FHOLD: ");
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
    (void)sys_delete("\\HOLD.TXT");

    long fd = sys_create("\\HOLD.TXT");

    if (fd < 0)
        return fail("create", fd);

    if (sys_fwrite(fd, "held\n", 5) != 5) {
        sys_close(fd);
        return fail("write", -1);
    }

    if (sys_close(fd) < 0)
        return fail("close", -1);

    fd = sys_open("\\HOLD.TXT", USER_O_RDONLY);

    if (fd < 0)
        return fail("open", fd);

    uputs("FHOLD: holding 1 file\n");

    sys_sleep(3000);

    char buffer[8];
    long got = sys_fread(fd, buffer, sizeof(buffer));

    uputs("FHOLD: read after sleep returned ");
    uputn(got);
    uputc('\n');

    uputs("FHOLD: exiting with the file open\n");
    return 0;
}
