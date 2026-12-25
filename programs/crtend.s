    .section .text
    .globl __merlin_run_fini_array
    .extern __fini_array_start
    .extern __fini_array_end
__merlin_run_fini_array:
    pushl %esi
    movl $__fini_array_end, %esi
1:
    cmpl $__fini_array_start, %esi
    jbe 2f
    subl $4, %esi
    movl (%esi), %eax
    testl %eax, %eax
    jz 1b
    call *%eax
    jmp 1b
2:
    popl %esi
    ret
