# ata.s — primary-master ATA PIO, 28-bit LBA
#
# Polls are bounded and treat a floating bus, device fault, or ATA ERR
# bit as an I/O failure. Exported routines set g_ata_status to 1 or 0
# because Falcon currently treats unknown assembly calls as void.
# ATA IDENTIFY supplies the actual LBA28 sector count to MerlinFS.

    .section .text

# Four alternate-status reads provide the 400 ns delay required after
# selecting a drive. These reads do not acknowledge a pending IRQ.
ata_delay_400ns:
    movl  $0x3F6, %edx
    inb   %dx, %al
    inb   %dx, %al
    inb   %dx, %al
    inb   %dx, %al
    ret

# Wait until BSY clears. Return 1 if a device is present and healthy.
ata_wait_ready:
    movl  $0x1F7, %edx
    movl  $2000000, %ecx
.ata_ready_loop:
    inb   %dx, %al
    testb %al, %al
    jz    .ata_ready_fail       # no device
    cmpb  $0xFF, %al
    je    .ata_ready_fail       # floating bus
    testb $0x80, %al
    jnz   .ata_ready_next       # BSY: keep waiting
    testb $0x21, %al            # ERR or device fault
    jnz   .ata_ready_fail
    movl  $1, %eax
    ret
.ata_ready_next:
    decl  %ecx
    jnz   .ata_ready_loop
.ata_ready_fail:
    xorl  %eax, %eax
    ret

# Wait for a command to request a data transfer. Return 1 on DRQ.
ata_wait_drq:
    movl  $0x1F7, %edx
    movl  $2000000, %ecx
.ata_drq_loop:
    inb   %dx, %al
    testb %al, %al
    jz    .ata_drq_fail
    cmpb  $0xFF, %al
    je    .ata_drq_fail
    testb $0x80, %al
    jnz   .ata_drq_next
    testb $0x21, %al            # ERR or device fault
    jnz   .ata_drq_fail
    testb $0x08, %al            # DRQ
    jnz   .ata_drq_ok
.ata_drq_next:
    decl  %ecx
    jnz   .ata_drq_loop
.ata_drq_fail:
    xorl  %eax, %eax
    ret
.ata_drq_ok:
    movl  $1, %eax
    ret

# int ata_identify(buffer) -- read the 512-byte IDENTIFY DEVICE block.
# Falcon reads words 60-61 at buffer+120 for the LBA28 sector count.
.globl ata_identify
ata_identify:
    pushl %ebp
    movl  %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl  $0, _gv_g_ata_status

    movl  8(%ebp), %edi
    movl  $0x1F6, %edx
    movb  $0xA0, %al           # primary master, ATA IDENTIFY
    outb  %al, %dx
    call  ata_delay_400ns

    call  ata_wait_ready
    testl %eax, %eax
    jz    .ata_identify_fail

    movl  $0x1F2, %edx
    xorl  %eax, %eax
    outb  %al, %dx             # clear sector count and LBA registers
    movl  $0x1F3, %edx
    outb  %al, %dx
    movl  $0x1F4, %edx
    outb  %al, %dx
    movl  $0x1F5, %edx
    outb  %al, %dx

    movl  $0x1F7, %edx
    movb  $0xEC, %al
    outb  %al, %dx
    call  ata_wait_drq
    testl %eax, %eax
    jz    .ata_identify_fail

    movl  $0x1F0, %edx
    movl  $256, %ecx
    cld
    rep   insw

    call  ata_wait_ready
    testl %eax, %eax
    jz    .ata_identify_fail
    movl  $1, _gv_g_ata_status
    movl  $1, %eax
    jmp   .ata_identify_done
.ata_identify_fail:
    xorl  %eax, %eax
.ata_identify_done:
    popl  %edi
    popl  %esi
    popl  %ebx
    popl  %ebp
    ret

# int ata_read_sector(lba, buffer)
.globl ata_read_sector
ata_read_sector:
    pushl %ebp
    movl  %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl  $0, _gv_g_ata_status

    movl  8(%ebp), %eax
    testl %eax, %eax
    js    .ata_read_fail
    cmpl  $0x0FFFFFFF, %eax
    ja    .ata_read_fail
    movl  12(%ebp), %edi

    movl  8(%ebp), %eax
    shrl  $24, %eax
    andl  $0x0F, %eax
    orl   $0xE0, %eax
    movl  $0x1F6, %edx
    outb  %al, %dx
    call  ata_delay_400ns
    call  ata_wait_ready
    testl %eax, %eax
    jz    .ata_read_fail

    movl  $0x1F2, %edx
    movb  $1, %al
    outb  %al, %dx
    movl  8(%ebp), %eax
    movl  $0x1F3, %edx
    outb  %al, %dx
    movl  8(%ebp), %eax
    shrl  $8, %eax
    movl  $0x1F4, %edx
    outb  %al, %dx
    movl  8(%ebp), %eax
    shrl  $16, %eax
    movl  $0x1F5, %edx
    outb  %al, %dx
    movl  $0x1F7, %edx
    movb  $0x20, %al
    outb  %al, %dx

    call  ata_wait_drq
    testl %eax, %eax
    jz    .ata_read_fail
    movl  $0x1F0, %edx
    movl  $256, %ecx
    cld
    rep   insw
    call  ata_wait_ready
    testl %eax, %eax
    jz    .ata_read_fail
    movl  $1, _gv_g_ata_status
    movl  $1, %eax
    jmp   .ata_read_done
.ata_read_fail:
    xorl  %eax, %eax
.ata_read_done:
    popl  %edi
    popl  %esi
    popl  %ebx
    popl  %ebp
    ret

# int ata_write_sector(lba, buffer)
.globl ata_write_sector
ata_write_sector:
    pushl %ebp
    movl  %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl  $0, _gv_g_ata_status

    movl  8(%ebp), %eax
    testl %eax, %eax
    js    .ata_write_fail
    cmpl  $0x0FFFFFFF, %eax
    ja    .ata_write_fail
    movl  12(%ebp), %esi

    movl  8(%ebp), %eax
    shrl  $24, %eax
    andl  $0x0F, %eax
    orl   $0xE0, %eax
    movl  $0x1F6, %edx
    outb  %al, %dx
    call  ata_delay_400ns
    call  ata_wait_ready
    testl %eax, %eax
    jz    .ata_write_fail

    movl  $0x1F2, %edx
    movb  $1, %al
    outb  %al, %dx
    movl  8(%ebp), %eax
    movl  $0x1F3, %edx
    outb  %al, %dx
    movl  8(%ebp), %eax
    shrl  $8, %eax
    movl  $0x1F4, %edx
    outb  %al, %dx
    movl  8(%ebp), %eax
    shrl  $16, %eax
    movl  $0x1F5, %edx
    outb  %al, %dx
    movl  $0x1F7, %edx
    movb  $0x30, %al
    outb  %al, %dx

    call  ata_wait_drq
    testl %eax, %eax
    jz    .ata_write_fail
    movl  $0x1F0, %edx
    movl  $256, %ecx
    cld
    rep   outsw
    call  ata_wait_ready
    testl %eax, %eax
    jz    .ata_write_fail

    # Flush the device cache before reporting success to MerlinFS.
    movl  $0x1F7, %edx
    movb  $0xE7, %al
    outb  %al, %dx
    call  ata_wait_ready
    testl %eax, %eax
    jz    .ata_write_fail
    movl  $1, _gv_g_ata_status
    movl  $1, %eax
    jmp   .ata_write_done
.ata_write_fail:
    xorl  %eax, %eax
.ata_write_done:
    popl  %edi
    popl  %esi
    popl  %ebx
    popl  %ebp
    ret
