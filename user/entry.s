    .section .text
    .globl user_shell_entry
user_shell_entry:
    call main
    xorl %ebx, %ebx
    movl $2, %eax
    int $0x80
1:
    hlt
    jmp 1b
