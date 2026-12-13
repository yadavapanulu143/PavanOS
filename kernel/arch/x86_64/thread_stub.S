/*
 * First code that runs in a new kernel thread.
 *
 * The fabricated interrupt frame puts a pointer to struct thread_start in rdi
 * and enters here with RSP % 16 == 8 (System V ABI function entry). The stub
 * records that alignment, calls the entry point and terminates the thread if
 * the entry point ever returns.
 */

.section .text

.global thread_entry_stub
thread_entry_stub:
    movq %rdi, %r10                 /* struct thread_start *          */
    movq %rsp, %r11                 /* RSP at thread entry            */
    pushq %rbp
    movq %rsp, %rbp
    pushq %rbx
    pushq %r12
    movq %r10, %rbx                 /* keep start across the calls    */
    movq %r11, %r12

    movq %r12, %rdi
    call thread_note_entry          /* records RSP % 16               */

    movq (%rbx), %rax               /* start->entry                   */
    movq 8(%rbx), %rdi              /* start->arg                     */
    call *%rax

    xorl %edi, %edi                 /* entry returned: exit with 0    */
    call thread_exit
1:
    hlt
    jmp 1b
