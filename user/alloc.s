    .section .text

# Ring-3 bump allocator backed by the current process's brk region.
    .section .bss
    .align 4
user_alloc_cursor:
    .long 0

    .section .text
    .globl _flr_alloc
_flr_alloc:
    pushl %ebx
    movl  8(%esp), %ecx
    testl %ecx, %ecx
    jle   .Lalloc_fail
    addl  $3, %ecx
    jc    .Lalloc_fail
    andl  $-4, %ecx
    movl  user_alloc_cursor, %eax
    testl %eax, %eax
    jne   .Lalloc_cursor_ready
    xorl  %ebx, %ebx
    movl  $34, %eax
    int   $0x80
    testl %eax, %eax
    jle   .Lalloc_fail
    movl  %eax, user_alloc_cursor
.Lalloc_cursor_ready:
    movl  %eax, %edx
    addl  %ecx, %edx
    jc    .Lalloc_fail
    movl  %edx, %ebx
    movl  $34, %eax
    int   $0x80
    cmpl  %ebx, %eax
    jne   .Lalloc_fail
    movl  %edx, user_alloc_cursor
    movl  user_alloc_cursor, %eax
    subl  %ecx, %eax
    popl  %ebx
    ret
.Lalloc_fail:
    xorl  %eax, %eax
    popl  %ebx
    ret
