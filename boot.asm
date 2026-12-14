[bits 32]
section .multiboot
    align 4
    dd 0x1BADB002
    dd 0x00
    dd -(0x1BADB002 + 0x00)

section .text
global start
extern kmain

start:
    cli
    mov esp, stack_space
    call kmain
    hlt

section .bss
resb 16384
stack_space:
