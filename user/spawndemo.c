/* SPAWNDEMO: spawn a PEXE child and an ELF64 child, then wait for both. */

#include <uapp.h>

static int wait_child(const char *name, long pid, int nohang)
{
    int status = 0;
    long rc = uwaitpid(pid, &status, nohang ? UWAIT_NOHANG : 0);

    if (nohang) {
        printf("SPAWNDEMO: %s nohang returned %ld\n", name, rc);
        return rc >= 0 ? 0 : 1;
    }

    printf("SPAWNDEMO: %s wait returned %ld status %d\n", name, rc, status);

    if (rc != pid) {
        printf("SPAWNDEMO: %s was not reaped correctly: %s\n", name,
               uerrstr(rc));
        return 1;
    }

    return status == 0 ? 0 : 1;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    const char *pex_argv[] = { "CHILDSLEEP", NULL };
    long pid = uspawn("CHILDSLEEP", pex_argv);

    if (pid < 0) {
        printf("SPAWNDEMO: cannot spawn CHILDSLEEP: %s\n", uerrstr(pid));
        return 1;
    }

    printf("SPAWNDEMO: spawned CHILDSLEEP as %ld\n", pid);

    int failures = wait_child("CHILDSLEEP", pid, 1);
    failures += wait_child("CHILDSLEEP", pid, 0);

    const char *elf_argv[] = { "ELFARGS", "alpha", "beta", NULL };
    pid = uspawn("ELFARGS", elf_argv);

    if (pid < 0) {
        printf("SPAWNDEMO: cannot spawn ELFARGS: %s\n", uerrstr(pid));
        return 1;
    }

    printf("SPAWNDEMO: spawned ELFARGS as %ld\n", pid);
    failures += wait_child("ELFARGS", pid, 0);

    if (uspawn("NOSUCHPROGRAM", pex_argv) >= 0) {
        puts("SPAWNDEMO: spawning a missing program succeeded");
        failures++;
    } else {
        puts("SPAWNDEMO: missing program rejected");
    }

    printf("SPAWNDEMO: %d failed\n", failures);
    return failures != 0;
}
