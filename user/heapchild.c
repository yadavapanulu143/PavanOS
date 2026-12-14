/* HEAPCHILD: allocate around process creation, exit and reaping. */

#include <uapp.h>

static int failures;

static int run_child(const char *name)
{
    long pid = uspawn(name, NULL);

    if (pid < 0) {
        printf("HEAPCHILD: cannot spawn %s: %s\n", name, uerrstr(pid));
        return 1;
    }

    int status = 0;
    long got = uwaitpid(pid, &status, 0);

    if (got != pid) {
        printf("HEAPCHILD: wait for %s returned %ld (%s)\n", name, got,
               uerrstr(got));
        return 1;
    }

    printf("HEAPCHILD: %s pid %ld status %d\n", name, pid, status);
    return status != 0;
}

static int intact(const unsigned char *block, size_t length,
                  unsigned char value)
{
    for (size_t i = 0; i < length; i++) {
        if (block[i] != value)
            return 0;
    }

    return 1;
}

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    unsigned char *block = malloc(4096);

    if (block == NULL) {
        puts("HEAPCHILD: parent allocation failed");
        return 1;
    }

    memset(block, 0x5A, 4096);

    failures += run_child("MALLOCTEST");
    failures += !intact(block, 4096, 0x5A);

    failures += run_child("CALLOCTEST");
    failures += !intact(block, 4096, 0x5A);

    failures += run_child("REALLOCTEST");
    failures += !intact(block, 4096, 0x5A);

    failures += run_child("HEAPFAIL");
    failures += !intact(block, 4096, 0x5A);

    unsigned char *after = malloc(2048);

    if (after == NULL) {
        puts("HEAPCHILD: parent heap unusable after children");
        failures++;
    } else {
        memset(after, 0x33, 2048);
        failures += !intact(after, 2048, 0x33);
        free(after);
    }

    /* Leave one child running while this process exits: the kernel orphans it
     * and reaps its heap when it finishes. */
    long orphan = uspawn("HEAPSTRESS", NULL);

    if (orphan < 0) {
        printf("HEAPCHILD: cannot leave HEAPSTRESS running: %s\n",
               uerrstr(orphan));
        failures++;
    } else {
        printf("HEAPCHILD: left HEAPSTRESS %ld running\n", orphan);
    }

    free(block);

    printf("HEAPCHILD: %d failed\n", failures);
    return failures != 0;
}
