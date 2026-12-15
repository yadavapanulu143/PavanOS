#ifndef PAVANOS_UAPP_H
#define PAVANOS_UAPP_H

/*
 * Umbrella header for PavanOS ring 3 applications.
 *
 *   #include <uapp.h>
 *
 *   int uapp_main(int argc, char **argv)
 *   {
 *       printf("hello, %s\n", argc > 1 ? argv[1] : "world");
 *       return 0;
 *   }
 *
 * Build it with `make build/elf/<name>.elf` (ELF64) or the PEXE rule in the
 * Makefile; see README.md, "Building an application".
 */

#include <umemory.h>
#include <uprocess.h>
#include <ustart.h>
#include <ustdio.h>
#include <ustdlib.h>
#include <ustring.h>
#include <ufile.h>
#include <uipc.h>
#include <uvm.h>
#include <usys.h>

#endif
