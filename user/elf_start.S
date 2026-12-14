/* ELF64 process entry: the kernel enters with the System V initial stack.
 * Align for the C ABI and hand argc/argv to the shared startup shim, which
 * runs atexit handlers and exits with the application status. */
    .section .text.start,"ax",@progbits
    .globl _start
    .type _start,@function
_start:
    xor %rbp, %rbp
    mov (%rsp), %rdi
    lea 8(%rsp), %rsi
    and $-16, %rsp
    call __uapp_start
1:
    hlt
    jmp 1b
    .size _start, .-_start
