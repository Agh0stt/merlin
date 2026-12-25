# Fast framebuffer helpers for Kestrel's 32-bit RGB desktop.
# Arguments use the 32-bit cdecl stack ABI.

    .section .text

    .globl graphics_fill_dwords
    .type graphics_fill_dwords, @function
graphics_fill_dwords:
    pushl %edi
    movl 8(%esp), %edi
    movl 12(%esp), %eax
    movl 16(%esp), %ecx
    cld
    rep stosl
    popl %edi
    ret

# graphics_copy_dwords(dst, src, dword_count): forward copy, no overlap.
# Used to present the back buffer; always forward, never "std".
    .globl graphics_copy_dwords
    .type graphics_copy_dwords, @function
graphics_copy_dwords:
    pushl %esi
    pushl %edi
    movl 12(%esp), %edi
    movl 16(%esp), %esi
    movl 20(%esp), %ecx
    cld
    rep movsl
    popl %edi
    popl %esi
    ret

# graphics_memmove_bytes(dst, src, byte_count): overlap-safe.
# Whole-dword counts (every pixel row) take the movsl fast path.
    .globl graphics_memmove_bytes
    .type graphics_memmove_bytes, @function
graphics_memmove_bytes:
    pushl %esi
    pushl %edi
    movl 12(%esp), %edi
    movl 16(%esp), %esi
    movl 20(%esp), %ecx
    testl %ecx, %ecx
    jz .memmove_done
    testl $3, %ecx
    jnz .memmove_bytes
    shrl $2, %ecx
    cmpl %esi, %edi
    jbe .memmove_dw_forward
    leal -4(%edi,%ecx,4), %edi
    leal -4(%esi,%ecx,4), %esi
    std
    rep movsl
    cld
    jmp .memmove_done
.memmove_dw_forward:
    cld
    rep movsl
    jmp .memmove_done
.memmove_bytes:
    cmpl %esi, %edi
    jbe .memmove_forward
    leal -1(%edi,%ecx), %edi
    leal -1(%esi,%ecx), %esi
    std
    rep movsb
    cld
    jmp .memmove_done
.memmove_forward:
    cld
    rep movsb
.memmove_done:
    cld
    popl %edi
    popl %esi
    ret

# graphics_blend_span(dst, count, color, alpha16)
# dst[i] = (dst[i] * (16 - a) + color * a) >> 4 for 0x00RRGGBB pixels,
# a in 1..16. Used for shadows and translucent panels.
    .globl graphics_blend_span
    .type graphics_blend_span, @function
graphics_blend_span:
    pushl %ebp
    movl %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    subl $4, %esp
    movl 8(%ebp), %edi
    movl 12(%ebp), %ecx
    testl %ecx, %ecx
    jle .bsp_done
    movl 20(%ebp), %eax
    testl %eax, %eax
    jle .bsp_done
    cmpl $16, %eax
    jl .bsp_blend
    movl 16(%ebp), %eax
    cld
    rep stosl
    jmp .bsp_done
.bsp_blend:
    movl %ecx, -16(%ebp)
    movl $16, %edx
    subl %eax, %edx
    movl 16(%ebp), %esi
    movl %esi, %ebx
    andl $0x00FF00FF, %esi
    andl $0x0000FF00, %ebx
    imull %eax, %esi
    imull %eax, %ebx
.bsp_loop:
    movl (%edi), %eax
    movl %eax, %ecx
    andl $0x00FF00FF, %eax
    andl $0x0000FF00, %ecx
    imull %edx, %eax
    imull %edx, %ecx
    addl %esi, %eax
    addl %ebx, %ecx
    shrl $4, %eax
    shrl $4, %ecx
    andl $0x00FF00FF, %eax
    andl $0x0000FF00, %ecx
    orl %ecx, %eax
    movl %eax, (%edi)
    addl $4, %edi
    decl -16(%ebp)
    jnz .bsp_loop
.bsp_done:
    addl $4, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

# graphics_blend_glyph(dst, stride_bytes, glyph, pairs, height, color)
# Anti-aliased 4bpp glyph (two pixels per byte, high nibble first),
# alpha-blended over whatever is already in the back buffer.
    .globl graphics_blend_glyph
    .type graphics_blend_glyph, @function
graphics_blend_glyph:
    pushl %ebp
    movl %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    subl $12, %esp
    movl 24(%ebp), %eax
    testl %eax, %eax
    jle .bgl_done
    movl 20(%ebp), %eax
    testl %eax, %eax
    jle .bgl_done
    movl 24(%ebp), %eax
    movl %eax, -16(%ebp)
    movl 8(%ebp), %edi
    movl 16(%ebp), %esi
.bgl_row:
    movl %edi, -20(%ebp)
    movl %esi, -24(%ebp)
    movl 20(%ebp), %ecx
.bgl_pair:
    movzbl (%esi), %eax
    incl %esi
    pushl %eax
    shrl $4, %eax
    call .bgl_px
    addl $4, %edi
    popl %eax
    andl $15, %eax
    call .bgl_px
    addl $4, %edi
    decl %ecx
    jnz .bgl_pair
    movl -20(%ebp), %edi
    addl 12(%ebp), %edi
    movl -24(%ebp), %esi
    addl 20(%ebp), %esi
    decl -16(%ebp)
    jnz .bgl_row
.bgl_done:
    addl $12, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

# eax = alpha nibble 0..15, edi = pixel; clobbers eax, ebx, edx.
.bgl_px:
    testl %eax, %eax
    jz .bgl_px_ret
    movl %eax, %edx
    shrl $3, %edx
    addl %edx, %eax
    cmpl $16, %eax
    jne .bgl_px_blend
    movl 28(%ebp), %eax
    movl %eax, (%edi)
    ret
.bgl_px_blend:
    pushl %ecx
    pushl %esi
    movl $16, %edx
    subl %eax, %edx
    movl (%edi), %esi
    movl 28(%ebp), %ecx
    movl %esi, %ebx
    andl $0x00FF00FF, %ebx
    andl $0x0000FF00, %esi
    imull %edx, %ebx
    imull %edx, %esi
    movl %ecx, %edx
    andl $0x00FF00FF, %edx
    andl $0x0000FF00, %ecx
    imull %eax, %edx
    imull %eax, %ecx
    addl %edx, %ebx
    addl %ecx, %esi
    shrl $4, %ebx
    shrl $4, %esi
    andl $0x00FF00FF, %ebx
    andl $0x0000FF00, %esi
    orl %esi, %ebx
    movl %ebx, (%edi)
    popl %esi
    popl %ecx
.bgl_px_ret:
    ret
