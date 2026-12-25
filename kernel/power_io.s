.section .text
.code32
.global merlin_poweroff
.type merlin_poweroff, @function
merlin_poweroff:
    cli
    movw $0x2000, %ax
    movw $0x0604, %dx
    outw %ax, %dx
    movw $0x2000, %ax
    movw $0xB004, %dx
    outw %ax, %dx
1:
    hlt
    jmp 1b
.size merlin_poweroff, .-merlin_poweroff

.section .note.GNU-stack,"",@progbits
