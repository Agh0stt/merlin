OUTPUT_FORMAT(elf32-i386)
ENTRY(user_shell_entry)

SECTIONS
{
    . = 0x40000000;
    .text : ALIGN(16) { *(.text*) }
    .rodata : ALIGN(16) { *(.rodata*) }
    .data : ALIGN(16) { *(.data*) }
    .bss : ALIGN(16) { *(.bss*) *(COMMON) }
}
