[bits 32]
section .text.entry
global disk_start
extern kmain

disk_start:
    mov esp, 0x90000
    call kmain
    hlt
