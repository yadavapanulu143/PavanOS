/* HEAPCHURN: allocation-heavy loop used to verify KILL cleanup.
 *
 * This is a test fixture, not one of the HEAP demos: it never terminates on
 * its own, so the shell can KILL it while its heap is in use and the test can
 * check that every page came back. */

#include <uapp.h>

#define BLOCKS 64

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    unsigned char *blocks[BLOCKS];

    puts("HEAPCHURN: start");

    for (;;) {
        for (int i = 0; i < BLOCKS; i++) {
            blocks[i] = malloc(1024);

            if (blocks[i] == NULL) {
                puts("HEAPCHURN: allocation failed");
                return 1;
            }

            memset(blocks[i], i & 0xFF, 1024);
        }

        for (int i = 0; i < BLOCKS; i += 2) {
            unsigned char *grown = realloc(blocks[i], 4096);

            if (grown != NULL) {
                memset(grown + 1024, 0x5A, 4096 - 1024);
                blocks[i] = grown;
            }
        }

        for (int i = 0; i < BLOCKS; i++)
            free(blocks[i]);

        uyield();
    }
}
