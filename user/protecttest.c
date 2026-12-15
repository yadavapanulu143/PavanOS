/* PROTECTTEST: a read-only mapping must reject a user write.
 *
 * The final store is deliberate: the kernel page fault report must identify a
 * protection violation on a write, and the shell must keep running.
 */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    volatile unsigned char *page =
        umap(NULL, 4096, UPROT_READ | UPROT_WRITE);

    if (page == NULL) {
        printf("PROTECTTEST: cannot map a page\n");
        return 1;
    }

    page[0] = 0x5A;

    if (uprotect((void *)page, 4096, UPROT_READ) != 0) {
        printf("PROTECTTEST: cannot remove write permission\n");
        return 1;
    }

    if (uprotect((void *)page, 4096,
                 UPROT_READ | UPROT_WRITE | UPROT_EXEC) >= 0) {
        printf("PROTECTTEST: writable executable mapping was accepted\n");
        return 1;
    }

    struct user_vm_info info;

    if (uvm_info(&info) != 0 || info.protect_calls < 1) {
        printf("PROTECTTEST: protection was not accounted for\n");
        return 1;
    }

    printf("PROTECTTEST: read-only page mapped, writing now\n");
    page[0] = 0xA5;
    printf("PROTECTTEST: FAILED, write succeeded\n");
    return 1;
}
