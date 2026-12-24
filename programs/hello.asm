BITS 64
org 0x10000000

SYS_EXIT      equ 1
SYS_WRITE     equ 2
SYS_FD_STDOUT equ 1

_start:
    mov rax, SYS_WRITE
    mov rdi, SYS_FD_STDOUT
    mov rsi, msg
    mov rdx, msg_len
    int 0x80

    mov rax, SYS_EXIT
    mov rdi, 0
    int 0x80

.hang:

    jmp .hang

msg:     db "Hello from a loaded assembly program!", 10
msg_len: equ $ - msg
