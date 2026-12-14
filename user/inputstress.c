/* INPUTSTRESS: one blocking read per character, repeated wake-ups. */

#include <uapp.h>

#define INPUTSTRESS_CHARS 8

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    printf("INPUTSTRESS: send %d characters\n", INPUTSTRESS_CHARS);

    for (int i = 0; i < INPUTSTRESS_CHARS; i++) {
        int c = getchar();

        if (c < 0) {
            printf("\nINPUTSTRESS: read failed: %s\n", uerrstr(c));
            return 1;
        }

        putchar(c);
    }

    printf("\nINPUTSTRESS: %d chars done\n", INPUTSTRESS_CHARS);
    return 0;
}
