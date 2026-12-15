/* VMCHURN: mmap-heavy loop used to verify KILL cleanup.
 *
 * This is a test fixture, not a VM demo: it never terminates on its own, so
 * the shell can KILL it while its mmap window is in use. */

#include <uapp.h>

#define PAGES 32

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    puts("VMCHURN: start");

    for (;;) {
        void *pages[PAGES];

        for (int i = 0; i < PAGES; i++) {
            pages[i] = umap(NULL, 4096, UPROT_READ | UPROT_WRITE);

            if (pages[i] == NULL) {
                puts("VMCHURN: mapping failed");
                return 1;
            }

            memset(pages[i], i & 0xFF, 4096);
        }

        for (int i = 0; i < PAGES; i++)
            umunmap(pages[i], 4096);

        uyield();
    }
}
