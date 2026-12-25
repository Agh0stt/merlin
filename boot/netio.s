    .section .text

    .globl net_io_in8
net_io_in8:
    movl 4(%esp), %edx
    xorl %eax, %eax
    inb %dx, %al
    ret

    .globl net_io_in16
net_io_in16:
    movl 4(%esp), %edx
    xorl %eax, %eax
    inw %dx, %ax
    ret

    .globl net_io_in32
net_io_in32:
    movl 4(%esp), %edx
    inl %dx, %eax
    ret

    .globl net_io_out8
net_io_out8:
    movl 4(%esp), %edx
    movl 8(%esp), %eax
    outb %al, %dx
    ret

    .globl net_io_out16
net_io_out16:
    movl 4(%esp), %edx
    movl 8(%esp), %eax
    outw %ax, %dx
    ret

    .globl net_io_out32
net_io_out32:
    movl 4(%esp), %edx
    movl 8(%esp), %eax
    outl %eax, %dx
    ret
