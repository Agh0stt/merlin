.section .text

.globl print
print:
    pushl %ebp
    movl %esp,%ebp
    subl $16,%esp
    pushl %esi
    pushl %edi
    pushl %ebx
    movl 8(%ebp),%eax
    pushl %eax
    call puts
    addl $4,%esp
    popl %ebx
    popl %edi
    popl %esi
    leave
    ret

.globl print_int
print_int:
    pushl %ebp
    movl %esp,%ebp
    subl $16,%esp
    pushl %esi
    pushl %edi
    pushl %ebx
    movl 8(%ebp),%eax
    pushl %eax
    leal .Lstr0,%eax
    pushl %eax
    call printf
    addl $8,%esp
    popl %ebx
    popl %edi
    popl %esi
    leave
    ret

.globl main
main:
    pushl %ebp
    movl %esp,%ebp
    subl $16,%esp
    pushl %esi
    pushl %edi
    pushl %ebx
    leal .Lstr1,%eax
    pushl %eax
    call print
    addl $4,%esp
    movl $42,%eax
    pushl %eax
    call print_int
    addl $4,%esp
    movl $7,%eax
    movl %eax,-4(%ebp)
    movl %edx,-8(%ebp)
    movl -4(%ebp),%eax
    movl -8(%ebp),%edx
    popl %ebx
    popl %edi
    popl %esi
    leave
    ret
    popl %ebx
    popl %edi
    popl %esi
    cli
.Lhlt_loop:
    hlt
    jmp .Lhlt_loop

.section .data
.section .rodata
.Lstr0:
    .ascii "Falcon integer: %d\n\0"
.Lstr1:
    .ascii "Hello from a Falcon program on MerlinOS!\0"
.Lfl_zero:
    .long 0
    .long 0
