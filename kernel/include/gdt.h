#ifndef PAVANOS_GDT_H
#define PAVANOS_GDT_H

#include <stdint.h>

/*
 * Global descriptor table, task state segment and privilege selectors.
 *
 * The boot stub installs a three entry table (null, kernel code, kernel data)
 * because that is all long mode needs before kmain.  Ring 3 needs more:
 *
 *   0x00  null
 *   0x08  kernel code  DPL 0, L=1      (unchanged, IDT and thread code use it)
 *   0x10  kernel data  DPL 0           (unchanged)
 *   0x18  user data    DPL 3  -> 0x1B
 *   0x20  user code    DPL 3  -> 0x23
 *   0x28  TSS          DPL 0  (two descriptors, 16 bytes)
 *
 * The TSS supplies RSP0, the kernel stack the CPU switches to on every
 * transition from ring 3 (interrupt, exception or int 0x80).  Its I/O bitmap
 * base points past the segment limit, so user code that executes IN/OUT takes
 * a #GP instead of reaching a device.
 */

#define GDT_KERNEL_CS 0x08u
#define GDT_KERNEL_DS 0x10u
#define GDT_USER_DS   0x18u
#define GDT_USER_CS   0x20u
#define GDT_TSS       0x28u

#define GDT_USER_DS_SEL (GDT_USER_DS | 3u)   /* 0x1B */
#define GDT_USER_CS_SEL (GDT_USER_CS | 3u)   /* 0x23 */
#define GDT_RFLAGS_USER 0x202ull             /* IF set, bit 1 reserved-one */

/* Build and load the table, then ltr the TSS. Safe to call once at boot. */
void gdt_init(void);

/* Kernel stack used for the next ring 3 -> ring 0 transition. */
void tss_set_rsp0(uint64_t rsp0);
uint64_t tss_get_rsp0(void);

#endif
