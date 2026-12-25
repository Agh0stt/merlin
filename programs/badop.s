    .section .text
    .globl main
main:
    .byte 0x0F, 0x0B       # UD2: deliberately raises #UD in ring 3.
    ret
