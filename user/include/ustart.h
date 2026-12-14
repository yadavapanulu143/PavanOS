#ifndef PAVANOS_USTART_H
#define PAVANOS_USTART_H

/*
 * Application startup.
 *
 * New applications define `int uapp_main(int argc, char **argv)`. The startup
 * shim also accepts the two legacy entry points so every existing program
 * keeps working unchanged:
 *
 *   uapp_main(argc, argv)   new style, both PEXE and ELF64
 *   main(void)              legacy PEXE programs
 *   elf_main(argc, argv)    legacy ELF64 programs
 *
 * PEXE images carry no initial stack, so their uapp_main() receives argc 0 and
 * argv NULL; ELF64 images receive the System V argc/argv built by the kernel.
 *
 * The return value becomes the process exit status. atexit handlers run in
 * reverse order before SYS_EXIT; abort() skips them.
 */

int uapp_main(int argc, char **argv);

/* Registers a handler (at most 8); returns 0, or -1 when the table is full. */
int uatexit(void (*function)(void));

void uexit(int status) __attribute__((noreturn));

/* Called by the startup code, not by applications. */
void __uapp_start(long argc, char **argv) __attribute__((noreturn));

#endif
