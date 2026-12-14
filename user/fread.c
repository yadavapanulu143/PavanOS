/* FREAD: open a file twice and read it through two independent descriptors. */

#include "runtime.h"

static int fail(const char *where, long error)
{
    uputs("FREAD: ");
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
    char buffer[64];
    char first = '?';
    char second = '?';

    long fd = sys_open("\\USER.TXT", USER_O_RDONLY);

    if (fd < 0)
        return fail("open", fd);

    long got = sys_fread(fd, buffer, sizeof(buffer) - 1);

    if (got < 0) {
        sys_close(fd);
        return fail("read", got);
    }

    buffer[got] = '\0';
    first = buffer[0];

    long other = sys_open("\\USER.TXT", USER_O_RDONLY);

    if (other < 0) {
        sys_close(fd);
        return fail("second open", other);
    }

    long two = sys_fread(other, &second, 1);

    sys_close(fd);
    sys_close(other);

    if (two != 1) {
        uputs("FREAD: independent descriptors did not both read\n");
        return 1;
    }

    uputs("FREAD: read ");
    uputn(got);
    uputs(" bytes\n");
    uputs(buffer);

    if (first != 'h' || second != 'h') {
        uputs("FREAD: descriptor offsets are not independent\n");
        return 1;
    }

    if (ustrstr(buffer, "hello from ring 3") == 0) {
        uputs("FREAD: unexpected contents\n");
        return 1;
    }

    uputs("FREAD: OK\n");
    return 0;
}
