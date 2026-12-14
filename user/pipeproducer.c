/* PIPEPRODUCER: write a few lines to stdout (a pipe under the shell). */

#include <uapp.h>

int uapp_main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    printf("alpha\n");
    printf("beta\n");
    printf("gamma\n");
    return 0;
}
