/*
 * GDT, TSS and privilege selectors.
 *
 * The table is rebuilt in C (the boot stub's three entry table cannot describe
 * ring 3), loaded with lgdt, and the code segment is reloaded with a far
 * return so CS points at the new descriptor.  The TSS is registered with ltr
 * once; only RSP0 changes afterwards, on every switch into a user process.
 */

#include <gdt.h>

#include <kstring.h>
#include <stddef.h>

struct tss64 {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} __attribute__((packed));

struct gdt_pointer {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

#define GDT_ENTRIES 7   /* null, kcode, kdata, udata, ucode, tss low, tss high */

static uint64_t gdt[GDT_ENTRIES];
static struct tss64 tss;
static struct gdt_pointer gdt_pointer;

/* ------------------------------------------------------------ descriptors -- */

static uint64_t descriptor(uint32_t base, uint32_t limit, uint8_t access,
                           uint8_t flags)
{
    uint64_t value = 0;

    value |= (uint64_t)(limit & 0xFFFF);
    value |= (uint64_t)(base & 0xFFFFFF) << 16;
    value |= (uint64_t)access << 40;
    value |= (uint64_t)((limit >> 16) & 0x0F) << 48;
    value |= (uint64_t)(flags & 0xF0) << 48;
    value |= (uint64_t)((base >> 24) & 0xFF) << 56;

    return value;
}

static void set_tss_descriptor(uint32_t index, uint64_t base, uint32_t limit)
{
    uint64_t low = (uint64_t)(limit & 0xFFFF);
    uint64_t high = 0;

    low |= (base & 0xFFFFFFull) << 16;
    low |= (uint64_t)0x89 << 40;                  /* present, DPL 0, TSS64 */
    low |= (uint64_t)((limit >> 16) & 0x0F) << 48;
    low |= ((base >> 24) & 0xFFull) << 56;

    high = base >> 32;

    gdt[index] = low;
    gdt[index + 1] = high;
}

/* --------------------------------------------------------------- helpers -- */

static void reload_segments(void)
{
    /* Far return reloads CS from the new table; the data selectors follow. */
    __asm__ volatile(
        "pushq %[cs]\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n\t"
        "1:\n\t"
        "movw %[ds], %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%ss\n\t"
        "xorw %%ax, %%ax\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        :
        : [cs] "i"(GDT_KERNEL_CS), [ds] "i"(GDT_KERNEL_DS)
        : "rax", "memory");
}

void gdt_init(void)
{
    memset(&tss, 0, sizeof(tss));
    tss.iomap_base = (uint16_t)sizeof(tss);       /* no I/O bitmap: user I/O faults */

    memset(gdt, 0, sizeof(gdt));

    /* Long mode code/data descriptors ignore base and limit; the flags byte
     * carries granularity and L (bit 5) for the code segment. */
    gdt[1] = descriptor(0, 0xFFFFF, 0x9A, 0xA0);  /* kernel code, DPL 0, L=1 */
    gdt[2] = descriptor(0, 0xFFFFF, 0x92, 0xC0);  /* kernel data, DPL 0       */
    gdt[3] = descriptor(0, 0xFFFFF, 0xF2, 0xC0);  /* user data,   DPL 3       */
    gdt[4] = descriptor(0, 0xFFFFF, 0xFA, 0xA0);  /* user code,   DPL 3, L=1  */
    set_tss_descriptor(5, (uint64_t)(uintptr_t)&tss, sizeof(tss) - 1);

    gdt_pointer.limit = (uint16_t)(sizeof(gdt) - 1);
    gdt_pointer.base = (uint64_t)(uintptr_t)&gdt[0];

    __asm__ volatile("lgdt %0" : : "m"(gdt_pointer));

    reload_segments();
    __asm__ volatile("ltr %w0" : : "r"((uint16_t)GDT_TSS));
}

void tss_set_rsp0(uint64_t rsp0)
{
    tss.rsp0 = rsp0;
}

uint64_t tss_get_rsp0(void)
{
    return tss.rsp0;
}
