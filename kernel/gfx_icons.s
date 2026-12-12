.section .rodata
.balign 4
.Licon_home:
.incbin "assets/icons/gnome/user-home.png"
.Licon_home_end:
.balign 4
.Licon_folder:
.incbin "assets/icons/gnome/folder.png"
.Licon_folder_end:
.balign 4
.Licon_terminal:
.incbin "assets/icons/gnome/utilities-terminal.png"
.Licon_terminal_end:
.balign 4
.Licon_network:
.incbin "assets/icons/gnome/network-workgroup.png"
.Licon_network_end:
.balign 4
.Licon_filemanager:
.incbin "assets/icons/gnome/system-file-manager.png"
.Licon_filemanager_end:
.balign 4
.Licon_notepad:
.incbin "assets/icons/gnome/accessories-text-editor.png"
.Licon_notepad_end:
.balign 4
.Licon_processes:
.incbin "assets/icons/gnome/utilities-system-monitor.png"
.Licon_processes_end:
.balign 4
.Licon_image:
.incbin "assets/icons/gnome/image-x-generic.png"
.Licon_image_end:
.balign 4
.Licon_calculator:
.incbin "assets/icons/gnome/accessories-calculator.png"
.Licon_calculator_end:
.balign 4
.Licon_settings:
.incbin "assets/icons/gnome/preferences-system-windows.png"
.Licon_settings_end:
.balign 4
.Licon_trash:
.incbin "assets/icons/gnome/user-trash.png"
.Licon_trash_end:
.balign 4
.Licon_removable:
.incbin "assets/icons/gnome/drive-removable-media.png"
.Licon_removable_end:
.balign 4
.Licon_text:
.incbin "assets/icons/gnome/text-x-generic.png"
.Licon_text_end:
.balign 4
.Licon_desktop16:
.incbin "assets/icons/gnome/_16/user-desktop.png"
.Licon_desktop16_end:
.balign 4
.Licon_filemanager16:
.incbin "assets/icons/gnome/_16/system-file-manager.png"
.Licon_filemanager16_end:
.balign 4
.Licon_terminal16:
.incbin "assets/icons/gnome/_16/utilities-terminal.png"
.Licon_terminal16_end:
.balign 4
.Licon_network16:
.incbin "assets/icons/gnome/_16/network-workgroup.png"
.Licon_network16_end:
.balign 4
.Licon_volume16:
.incbin "assets/icons/gnome/_16/audio-volume-high.png"
.Licon_volume16_end:
.balign 4
.Licon_network_status16:
.incbin "assets/icons/gnome/_16/network-transmit-receive.png"
.Licon_network_status16_end:
.balign 4
.Licon_disk16:
.incbin "assets/icons/gnome/_16/drive-harddisk.png"
.Licon_disk16_end:
.balign 4
.Licon_power_off:
.incbin "assets/icons/power/power-off-red.png"
.Licon_power_off_end:
.balign 4
.Licon_restart:
.incbin "assets/icons/power/restart-green.png"
.Licon_restart_end:
.balign 4
.Licon_cancel:
.incbin "assets/icons/power/cancel-red.png"
.Licon_cancel_end:

.balign 4
.Lmerlin_gfx_icon_ptrs:
.long .Licon_home, .Licon_folder, .Licon_terminal, .Licon_network
.long .Licon_filemanager, .Licon_notepad, .Licon_processes, .Licon_image
.long .Licon_calculator, .Licon_settings, .Licon_trash, .Licon_removable
.long .Licon_text, .Licon_desktop16, .Licon_filemanager16
.long .Licon_terminal16, .Licon_network16, .Licon_volume16
.long .Licon_network_status16, .Licon_disk16
.long .Licon_power_off, .Licon_restart, .Licon_cancel

.Lmerlin_gfx_icon_lens:
.long .Licon_home_end-.Licon_home
.long .Licon_folder_end-.Licon_folder
.long .Licon_terminal_end-.Licon_terminal
.long .Licon_network_end-.Licon_network
.long .Licon_filemanager_end-.Licon_filemanager
.long .Licon_notepad_end-.Licon_notepad
.long .Licon_processes_end-.Licon_processes
.long .Licon_image_end-.Licon_image
.long .Licon_calculator_end-.Licon_calculator
.long .Licon_settings_end-.Licon_settings
.long .Licon_trash_end-.Licon_trash
.long .Licon_removable_end-.Licon_removable
.long .Licon_text_end-.Licon_text
.long .Licon_desktop16_end-.Licon_desktop16
.long .Licon_filemanager16_end-.Licon_filemanager16
.long .Licon_terminal16_end-.Licon_terminal16
.long .Licon_network16_end-.Licon_network16
.long .Licon_volume16_end-.Licon_volume16
.long .Licon_network_status16_end-.Licon_network_status16
.long .Licon_disk16_end-.Licon_disk16
.long .Licon_power_off_end-.Licon_power_off
.long .Licon_restart_end-.Licon_restart
.long .Licon_cancel_end-.Licon_cancel

.text
.global merlin_gfx_icon_png_ptr
.type merlin_gfx_icon_png_ptr,@function
merlin_gfx_icon_png_ptr:
    movl 4(%esp), %eax
    cmpl $23, %eax
    jae .Lmerlin_gfx_icon_bad_index
    movl .Lmerlin_gfx_icon_ptrs(,%eax,4), %eax
    ret

.global merlin_gfx_icon_png_len
.type merlin_gfx_icon_png_len,@function
merlin_gfx_icon_png_len:
    movl 4(%esp), %eax
    cmpl $23, %eax
    jae .Lmerlin_gfx_icon_bad_index
    movl .Lmerlin_gfx_icon_lens(,%eax,4), %eax
    ret

.Lmerlin_gfx_icon_bad_index:
    xorl %eax, %eax
    ret

.section .note.GNU-stack,"",@progbits
