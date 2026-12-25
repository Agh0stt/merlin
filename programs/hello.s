    .section .text
    .globl entry
entry:
    call main
    movl $0, %ebx                  # exit status passed in EBX
    movl $2, %eax                 # SYS_EXIT returns to the shell
    int $0x80
1:
    hlt
    jmp 1b

    .globl main
main:
    movl $3, %eax                 # SYS_WRITE
    movl $message, %ebx
    movl $(message_end - message), %ecx
    int $0x80
    ret

    .section .rodata
message:
    .ascii "Hello from a MerlinOS .xf program!\n"
message_end:
