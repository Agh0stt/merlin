    .section .text
    .globl __merlin_run_init_array
    .extern __init_array_start
    .extern __init_array_end
__merlin_run_init_array:
    pushl %esi
    movl $__init_array_start, %esi
1:
    cmpl $__init_array_end, %esi
    jae 2f
    movl (%esi), %eax
    addl $4, %esi
    testl %eax, %eax
    jz 1b
    call *%eax
    jmp 1b
2:
    popl %esi
    ret
