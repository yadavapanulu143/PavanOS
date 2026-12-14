/*
 * Application startup and exit.
 *
 * The weak references make one shim serve three entry-point styles: new
 * applications (uapp_main), legacy PEXE programs (main) and legacy ELF64
 * programs (elf_main). An image that defines none of them exits with 127
 * instead of jumping into whatever follows the text segment.
 */

#include <stddef.h>

#include <ustart.h>
#include <ustdlib.h>
#include <usys.h>

#define UATEXIT_MAX 8

static void (*exit_handlers[UATEXIT_MAX])(void);
static int exit_handler_count;

extern int uapp_main(int argc, char **argv) __attribute__((weak));
extern int main(void) __attribute__((weak));
extern int elf_main(int argc, char **argv) __attribute__((weak));

int uatexit(void (*function)(void))
{
    if (function == NULL || exit_handler_count >= UATEXIT_MAX)
        return -1;

    exit_handlers[exit_handler_count++] = function;
    return 0;
}

void uexit(int status)
{
    while (exit_handler_count > 0)
        exit_handlers[--exit_handler_count]();

    sys_exit(status);
}

void abort(void)
{
    sys_exit(UEXIT_ABORT);
}

void __uapp_start(long argc, char **argv)
{
    int status;

    if (uapp_main != NULL)
        status = uapp_main((int)argc, argv);
    else if (main != NULL)
        status = main();
    else if (elf_main != NULL)
        status = elf_main((int)argc, argv);
    else
        status = 127;

    uexit(status);
}

#ifndef USER_ELF
__attribute__((section(".text.start"), noreturn))
void _start(void)
{
    __uapp_start(0, NULL);
}
#endif
