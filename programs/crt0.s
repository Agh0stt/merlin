    .section .text.start
    .globl entry
    .extern __merlin_run_init_array
    .extern __merlin_run_fini_array
    .extern main
entry:
    call __merlin_run_init_array
    call main
    movl %eax, %ebx                # return code for SYS_EXIT
    call __merlin_run_fini_array
    movl $2, %eax                  # SYS_EXIT
    int $0x80
1:
    hlt
    jmp 1b
