BITS 64
org 0x10000000

SYS_EXIT      equ 1
SYS_WRITE     equ 2
SYS_FD_STDOUT equ 1

W       equ 60
H       equ 24
ROWLEN  equ W + 1
FRAMES  equ 600
DELAY   equ 2200000
RAMPLEN equ 10

start:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_clear
    mov edx, ansi_clear_len
    int 0x80

    mov rdi, heat
    add rdi, (H-1)*W
    mov rcx, W
    mov al, RAMPLEN-1
.seed:
    mov [rdi], al
    inc rdi
    dec rcx
    jnz .seed

    mov r15, FRAMES

frame_loop:

    xor r12, r12
.row_loop:
    xor r8, r8
.col_loop:

    mov rax, r12
    inc rax
    imul rax, rax, W
    add rax, r8
    lea rsi, [heat + rax]

    movzx r9, byte [rsi]
    xor r10, r10
    xor r11, r11
    cmp r8, 0
    je .no_left
    movzx r10, byte [rsi-1]
.no_left:
    cmp r8, W-1
    je .no_right
    movzx r11, byte [rsi+1]
.no_right:

    add r9, r10
    add r9, r11

    call rand_next
    and eax, 0x3
    mov ebx, eax

    mov eax, r9d
    xor edx, edx
    mov ecx, 3
    div ecx

    sub eax, ebx
    cmp eax, 0
    jge .clampd_ok
    xor eax, eax
.clampd_ok:

    mov rdx, r12
    imul rdx, rdx, W
    add rdx, r8
    mov [heat + rdx], al

    inc r8
    cmp r8, W
    jl .col_loop

    inc r12
    cmp r12, H-1
    jl .row_loop

    xor r12, r12
.render_rows:
    mov rax, r12
    imul rax, rax, W
    lea rsi, [heat + rax]

    mov rax, r12
    imul rax, rax, ROWLEN
    lea rdi, [frame + rax]

    xor r8, r8
.render_cols:
    movzx eax, byte [rsi + r8]
    movzx eax, byte [ramp + rax]
    mov [rdi + r8], al
    inc r8
    cmp r8, W
    jl .render_cols

    mov byte [rdi + r8], 0x0A
    inc r12
    cmp r12, H
    jl .render_rows

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_home
    mov edx, ansi_home_len
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, frame
    mov edx, H*ROWLEN
    int 0x80

    mov r11, DELAY
.delay:
    dec r11
    jnz .delay

    dec r15
    jnz frame_loop

    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80

rand_next:
    mov eax, [seed]
    imul eax, eax, 1103515245
    add eax, 12345
    mov [seed], eax
    ret

seed:  dd 0xC0FFEE

ramp:  db ' ', '.', ':', '-', '=', '+', '*', '#', '%', '@'

ansi_clear:     db 0x1B, '[', '2', 'J', 0x1B, '[', 'H'
ansi_clear_len equ $ - ansi_clear
ansi_home:      db 0x1B, '[', 'H'
ansi_home_len  equ $ - ansi_home

heat:  times H*W db 0
frame: times H*ROWLEN db ' '
