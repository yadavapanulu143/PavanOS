/*
 * PavanOS boot stub.
 *
 * GRUB loads this ELF64 image through the Multiboot 1 protocol and enters at
 * _start in 32-bit protected mode. This stub zeroes .bss, builds identity page
 * tables, enables long mode and hands control to kmain() in 64-bit mode.
 */

.set MB_MAGIC,    0x1BADB002
.set MB_FLAGS,    0x00000003            /* page-align modules, request mem info */
.set MB_CHECKSUM, -(MB_MAGIC + MB_FLAGS)

/* ---------------------------------------------------------------- header -- */

.section .multiboot, "a"
.align 4
.long MB_MAGIC
.long MB_FLAGS
.long MB_CHECKSUM

/* ------------------------------------------------------------------- gdt -- */

.section .rodata
.align 8
gdt64:
    .quad 0x0000000000000000            /* 0x00 null descriptor        */
    .quad 0x00AF9A000000FFFF            /* 0x08 64-bit code, DPL 0     */
    .quad 0x00CF92000000FFFF            /* 0x10 data, DPL 0            */
gdt64_end:

gdt64_descriptor:
    .word gdt64_end - gdt64 - 1
    .quad gdt64

/* ------------------------------------------------------------------- bss -- */

.section .bss
.align 16
mb_magic:
    .long 0
mb_info:
    .long 0

.align 4096
pml4:
    .skip 4096
pdpt:
    .skip 4096
pd:
    .skip 4096

.align 16
stack_bottom:
    .skip 16384
stack_top:

/* ------------------------------------------------------------------ code -- */

.section .text
.code32
.global _start
_start:
    cli
    cld

    /* rep stosl clobbers eax/ecx/edi, so park the Multiboot values in edx/esi */
    mov %eax, %edx                      /* multiboot magic            */
    mov %ebx, %esi                      /* multiboot info pointer     */

    xor %eax, %eax
    mov $__bss_start, %edi
    mov $__bss_end, %ecx
    sub %edi, %ecx
    shr $2, %ecx
    rep stosl

    mov %edx, mb_magic
    mov %esi, mb_info
    mov $stack_top, %esp

    /* PML4[0] -> PDPT */
    mov $pml4, %edi
    mov $pdpt, %eax
    or  $0x03, %eax
    mov %eax, (%edi)
    movl $0, 4(%edi)

    /* PDPT[0] -> PD */
    mov $pdpt, %edi
    mov $pd, %eax
    or  $0x03, %eax
    mov %eax, (%edi)
    movl $0, 4(%edi)

    /* PD: 512 x 2 MiB pages, identity mapping the first 1 GiB */
    mov $pd, %edi
    mov $0x83, %eax                     /* present | writable | 2 MiB */
    xor %ecx, %ecx
1:
    mov %eax, (%edi)
    movl $0, 4(%edi)
    add $0x200000, %eax
    add $8, %edi
    inc %ecx
    cmp $512, %ecx
    jne 1b

    lgdt gdt64_descriptor

    mov %cr4, %eax
    or  $0x00000020, %eax               /* CR4.PAE */
    mov %eax, %cr4

    mov $pml4, %eax
    mov %eax, %cr3

    mov $0xC0000080, %ecx               /* IA32_EFER */
    rdmsr
    or  $0x00000100, %eax               /* EFER.LME */
    wrmsr

    mov %cr0, %eax
    or  $0x80000001, %eax               /* CR0.PG | CR0.PE */
    mov %eax, %cr0

    ljmp $0x08, $long_mode

.code64
long_mode:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %ax, %fs
    mov %ax, %gs

    mov $stack_top, %rsp
    xor %ebp, %ebp

    mov mb_magic(%rip), %edi
    mov mb_info(%rip), %esi
    call kmain

.hang:
    cli
    hlt
    jmp .hang
