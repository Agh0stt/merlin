    .section .text

# Syscall registers: eax=number, ebx=arg1, ecx=arg2,
#                    edx=arg3, esi=arg4.

    .globl user_sys_write_char
user_sys_write_char:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $1, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_exit
user_sys_exit:
    movl  4(%esp), %ebx
    movl  $2, %eax
    int   $0x80
    ret

    .globl user_sys_write
user_sys_write:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $3, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_read_line
user_sys_read_line:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $4, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_clear
user_sys_clear:
    movl  $5, %eax
    int   $0x80
    ret

    .globl user_sys_list
user_sys_list:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $6, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_format
user_sys_format:
    movl  $7, %eax
    int   $0x80
    ret

    .globl user_sys_file_write
user_sys_file_write:
    pushl %ebx
    pushl %esi
    movl  12(%esp), %ebx
    movl  16(%esp), %ecx
    movl  20(%esp), %edx
    movl  24(%esp), %esi
    movl  $8, %eax
    int   $0x80
    popl  %esi
    popl  %ebx
    ret

    .globl user_sys_file_read
user_sys_file_read:
    pushl %ebx
    pushl %esi
    movl  12(%esp), %ebx
    movl  16(%esp), %ecx
    movl  20(%esp), %edx
    movl  24(%esp), %esi
    movl  $9, %eax
    int   $0x80
    popl  %esi
    popl  %ebx
    ret

    .globl user_sys_uptime
user_sys_uptime:
    movl  $10, %eax
    int   $0x80
    ret

    .globl user_sys_mem
user_sys_mem:
    movl  $11, %eax
    int   $0x80
    ret

    .globl user_sys_pci
user_sys_pci:
    movl  $12, %eax
    int   $0x80
    ret

    .globl user_sys_reboot
user_sys_reboot:
    movl  $13, %eax
    int   $0x80
    ret

    .globl user_sys_exec
user_sys_exec:
    pushl %ebx
    pushl %esi
    movl  12(%esp), %ebx
    movl  16(%esp), %ecx
    xorl  %edx, %edx
    xorl  %esi, %esi
    movl  $14, %eax
    int   $0x80
    popl  %esi
    popl  %ebx
    ret

    .globl user_sys_execv
user_sys_execv:
    pushl %ebx
    pushl %esi
    movl  12(%esp), %ebx
    movl  16(%esp), %ecx
    movl  20(%esp), %edx
    movl  24(%esp), %esi
    movl  $14, %eax
    int   $0x80
    popl  %esi
    popl  %ebx
    ret

    .globl user_sys_getcwd
user_sys_getcwd:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $18, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_chdir
user_sys_chdir:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $19, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_mkdir
user_sys_mkdir:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $20, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_rm
user_sys_rm:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $21, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_rmdir
user_sys_rmdir:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $22, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_touch
user_sys_touch:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $23, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_cp
user_sys_cp:
    pushl %ebx
    pushl %esi
    movl  12(%esp), %ebx
    movl  16(%esp), %ecx
    movl  20(%esp), %edx
    movl  24(%esp), %esi
    movl  $24, %eax
    int   $0x80
    popl  %esi
    popl  %ebx
    ret

    .globl user_sys_mv
user_sys_mv:
    pushl %ebx
    pushl %esi
    movl  12(%esp), %ebx
    movl  16(%esp), %ecx
    movl  20(%esp), %edx
    movl  24(%esp), %esi
    movl  $25, %eax
    int   $0x80
    popl  %esi
    popl  %ebx
    ret

    .globl user_sys_spawn
user_sys_spawn:
    pushl %ebx
    pushl %esi
    movl  12(%esp), %ebx
    movl  16(%esp), %ecx
    movl  20(%esp), %edx
    movl  24(%esp), %esi
    movl  $26, %eax
    int   $0x80
    popl  %esi
    popl  %ebx
    ret

    .globl user_sys_service_spawn
user_sys_service_spawn:
    pushl %ebx
    pushl %esi
    movl  12(%esp), %ebx
    movl  16(%esp), %ecx
    movl  20(%esp), %edx
    movl  24(%esp), %esi
    movl  $57, %eax
    int   $0x80
    popl  %esi
    popl  %ebx
    ret

    .globl user_sys_waitpid
user_sys_waitpid:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    addl  $8, %ecx
    movl  $27, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_getpid
user_sys_getpid:
    movl  $28, %eax
    int   $0x80
    ret

    .globl user_sys_getppid
user_sys_getppid:
    movl  $29, %eax
    int   $0x80
    ret

    .globl user_sys_yield
user_sys_yield:
    movl  $30, %eax
    int   $0x80
    ret

    .globl user_sys_sleep
user_sys_sleep:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $31, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_kill
user_sys_kill:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $32, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_process_info
user_sys_process_info:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $33, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_brk
user_sys_brk:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $34, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_fs_stats
user_sys_fs_stats:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $35, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_fs_statfs
user_sys_fs_statfs:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $58, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_fs_check
user_sys_fs_check:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $59, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_fs_repair
user_sys_fs_repair:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $60, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_fs_du
user_sys_fs_du:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $36, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_fs_type
user_sys_fs_type:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  $37, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_net_info
user_sys_net_info:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  $38, %eax
    int   $0x80
    popl  %ebx
    ret

    .globl user_sys_net_dhcp
user_sys_net_dhcp:
    movl  $39, %eax
    int   $0x80
    ret

    .globl user_sys_net_ping
user_sys_net_ping:
    pushl %ebx
    movl  8(%esp), %ebx
    movl  12(%esp), %ecx
    movl  16(%esp), %edx
    movl  $40, %eax
    int   $0x80
    popl  %ebx
    ret
