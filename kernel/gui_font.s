    .section .text
    .globl graphics_font_address
    .type graphics_font_address, @function
graphics_font_address:
    movl $graphics_terminal_font, %eax
    ret

    .globl graphics_ui_font_address
    .type graphics_ui_font_address, @function
graphics_ui_font_address:
    movl $graphics_ui_font, %eax
    ret

    .section .rodata
    .align 16
graphics_terminal_font:
    .incbin "assets/fonts/merlin-mono-10x18-4bpp.bin"
    .size graphics_terminal_font, .-graphics_terminal_font

    .align 16
graphics_ui_font:
    .incbin "assets/fonts/ms-sans-serif-ui-16x16-4bpp.bin"
    .size graphics_ui_font, .-graphics_ui_font


