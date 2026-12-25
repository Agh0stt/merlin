.section .text.start
.globl entry
.extern __merlin_run_init_array
.extern __merlin_run_fini_array
.extern main
entry:
    movl (%esp), %eax              # argc from the process start stack
    movl 4(%esp), %edx             # Merlin's startup ABI stores argv here
    pushl %eax
    pushl %edx
    call __merlin_run_init_array
    popl %edx
    popl %eax
    pushl %edx                     # cdecl arguments: argv, then argc
    pushl %eax
    call main
    addl $8, %esp
    movl %eax, %ebx                # return code for SYS_EXIT
    call __merlin_run_fini_array
    movl $2, %eax                  # SYS_EXIT
    int $0x80
1:
    hlt
    jmp 1b
