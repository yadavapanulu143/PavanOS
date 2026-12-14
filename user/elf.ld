/* Static ELF64 user program: RX text and RW data at PML4[1].  The ELF and
 * program headers share the first RX page, keeping the file small enough for
 * a PavanFS file. */
OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)

PHDRS
{
    text PT_LOAD FILEHDR PHDRS FLAGS(5);   /* PF_R | PF_X */
    data PT_LOAD FLAGS(6);                  /* PF_R | PF_W */
}

SECTIONS
{
    . = 0x0000008000000000 + SIZEOF_HEADERS;

    .text : {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.*)
    } :text

    . = ALIGN(4K);

    .data : {
        *(.data .data.*)
    } :data

    .bss (NOLOAD) : {
        *(.bss .bss.*)
        *(COMMON)
    } :data

    /DISCARD/ : {
        *(.eh_frame)
        *(.comment)
        *(.note*)
    }
}
