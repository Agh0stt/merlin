# Separate Multiboot entry for the OTA recovery kernel.
# Deliberately omits the Multiboot VIDEO flag so GRUB leaves the VGA text
# console active and the recovery updater can render in 80x25 text mode.

.set MAGIC,    0x1BADB002
.set ALIGN,    1<<0
.set MEMINFO,  1<<1
.set FLAGS,    ALIGN | MEMINFO
.set CHECKSUM, -(MAGIC + FLAGS)

    .section .multiboot
    .align 4
    .long MAGIC
    .long FLAGS
    .long CHECKSUM

    .section .bss
    .align 16
recovery_stack_bottom:
    .skip 16384
recovery_stack_top:

    .section .text
.globl _recovery_start
_recovery_start:
    cli
    movl $recovery_stack_top, %esp
    movl %esp, %ebp

    pushl %ebx
    pushl %eax
    call recovery_main

.recovery_hang:
    cli
    hlt
    jmp .recovery_hang
