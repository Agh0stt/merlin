    .section .text
    .globl printf
printf:
    jmp *__merlin_import_printf

    .globl puts
puts:
    jmp *__merlin_import_puts

    .globl putchar
putchar:
    jmp *__merlin_import_putchar

    .globl memcpy
memcpy:
    jmp *__merlin_import_memcpy

    .globl strlen
strlen:
    jmp *__merlin_import_strlen

    .globl strcmp
strcmp:
    jmp *__merlin_import_strcmp

    .section .data
    .globl __merlin_import_printf
__merlin_import_printf:
    .long 0
    .globl __merlin_import_puts
__merlin_import_puts:
    .long 0
    .globl __merlin_import_putchar
__merlin_import_putchar:
    .long 0
    .globl __merlin_import_memcpy
__merlin_import_memcpy:
    .long 0
    .globl __merlin_import_strlen
__merlin_import_strlen:
    .long 0
    .globl __merlin_import_strcmp
__merlin_import_strcmp:
    .long 0
