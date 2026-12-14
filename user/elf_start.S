/* ELF64 process entry: the kernel enters with the System V initial stack.
 * Align for the C ABI before calling elf_main(argc, argv). */
    .section .text.start,"ax",@progbits
    .globl _start
    .type _start,@function
_start:
    xor %rbp, %rbp
    mov (%rsp), %rdi
    lea 8(%rsp), %rsi
    and $-16, %rsp
    call elf_main
    mov %eax, %edi
    call sys_exit
1:
    hlt
    jmp 1b
    .size _start, .-_start
