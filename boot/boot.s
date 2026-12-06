# boot.s — Multiboot header + entry point for MerlinOS / Kestrel
# Assembled with: as --32 boot.s -o boot.o
#
# GRUB loads this as a multiboot kernel. On entry:
#   eax = multiboot magic (0x2BADB002)
#   ebx = pointer to multiboot info struct
# We set up our own stack, then call main(magic, info) -- Falcon
# functions take normal params, so no more stashing these in globals
# for Falcon to __peek() back out. main() never returns in
# --freestanding mode (falconc emits an automatic cli/hlt loop at
# the end of it), so there is nothing to do after the call.

.set MAGIC,    0x1BADB002
.set ALIGN,    1<<0            # align loaded modules on page boundaries
.set MEMINFO,  1<<1            # provide memory map
.set VIDEO,    1<<2            # request framebuffer information
.set FLAGS,    ALIGN | MEMINFO | VIDEO
.set CHECKSUM, -(MAGIC + FLAGS)

    .section .multiboot
    .align 4
    .long MAGIC
    .long FLAGS
    .long CHECKSUM
    .long 0                    # reserved address fields: header_addr
    .long 0                    # reserved address fields: load_addr
    .long 0                    # reserved address fields: load_end_addr
    .long 0                    # reserved address fields: bss_end_addr
    .long 0                    # reserved address fields: entry_addr
    .long 0                    # linear graphics mode
    .long 1024                 # preferred width
    .long 768                  # preferred height
    .long 32                   # preferred bits per pixel

    .section .bss
    .align 16
stack_bottom:
    .skip 16384                # 16 KiB kernel stack
stack_top:

    .section .text
.globl _start
_start:
    cli
    movl $stack_top, %esp
    movl %esp, %ebp

    pushl %ebx                  # arg 2: multiboot info pointer
    pushl %eax                  # arg 1: multiboot magic
    call  main                  # never returns (freestanding main ends in hlt loop)

.hang:
    cli
    hlt
    jmp   .hang
