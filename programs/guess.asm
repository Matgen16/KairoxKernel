BITS 64
org 0x10000000

SYS_EXIT      equ 1
SYS_WRITE     equ 2
SYS_READ      equ 3
SYS_FD_STDIN  equ 0
SYS_FD_STDOUT equ 1

INPUTMAX equ 16
MAXTRIES equ 10

start:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, welcome_msg
    mov edx, welcome_len
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, seed_prompt
    mov edx, seed_prompt_len
    int 0x80

    mov eax, SYS_READ
    mov edi, SYS_FD_STDIN
    mov rsi, seedchar
    mov edx, 1
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, seedchar
    mov edx, 1
    int 0x80
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, nl
    mov edx, 1
    int 0x80

    movzx eax, byte [seedchar]
    imul eax, eax, 2654435761
    add eax, 0x9E3779B9
    mov [seed], eax

    call rand_next
    xor edx, edx
    mov ecx, 100
    div ecx
    inc edx
    mov [secret], edx

    mov dword [tries], 0

game_loop:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, guess_prompt
    mov edx, guess_prompt_len
    int 0x80

    call read_line
    call parse_int

    inc dword [tries]

    cmp eax, [secret]
    je .win
    jl .too_low

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, high_msg
    mov edx, high_msg_len
    int 0x80
    jmp .after_msg

.too_low:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, low_msg
    mov edx, low_msg_len
    int 0x80

.after_msg:
    mov eax, [tries]
    cmp eax, MAXTRIES
    jl game_loop

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, lose_msg
    mov edx, lose_msg_len
    int 0x80

    mov eax, [secret]
    call itoa
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, rdi
    mov edx, ecx
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, nl
    mov edx, 1
    int 0x80
    jmp .exit

.win:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, win_msg1
    mov edx, win_msg1_len
    int 0x80

    mov eax, [tries]
    call itoa
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, rdi
    mov edx, ecx
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, win_msg2
    mov edx, win_msg2_len
    int 0x80

.exit:
    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80

read_line:
    xor r8, r8
.rl_loop:
    mov eax, SYS_READ
    mov edi, SYS_FD_STDIN
    lea rsi, [inputbuf + r8]
    mov edx, 1
    int 0x80
    cmp eax, 1
    jne .rl_loop

    movzx eax, byte [inputbuf + r8]
    cmp al, 0x0A
    je .rl_newline
    cmp al, 0x0D
    je .rl_newline

    mov edx, SYS_WRITE
    push rax
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    lea rsi, [inputbuf + r8]
    mov edx, 1
    int 0x80
    pop rax

    inc r8
    cmp r8, INPUTMAX-1
    jl .rl_loop
    jmp .rl_done
.rl_newline:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, nl
    mov edx, 1
    int 0x80
.rl_done:
    mov byte [inputbuf + r8], 0
    mov rcx, r8
    ret

parse_int:
    xor eax, eax
    xor r9, r9
.pi_loop:
    cmp r9, rcx
    jge .pi_done
    movzx edx, byte [inputbuf + r9]
    cmp dl, '0'
    jl .pi_done
    cmp dl, '9'
    jg .pi_done
    imul eax, eax, 10
    sub dl, '0'
    movzx edx, dl
    add eax, edx
    inc r9
    jmp .pi_loop
.pi_done:
    ret

itoa:
    lea rdi, [itoa_buf + 11]
    xor ecx, ecx
    mov ebx, 10
.itoa_loop:
    xor edx, edx
    div ebx
    add dl, '0'
    dec rdi
    mov [rdi], dl
    inc ecx
    test eax, eax
    jnz .itoa_loop
    ret

rand_next:
    mov eax, [seed]
    imul eax, eax, 1103515245
    add eax, 12345
    mov [seed], eax
    ret

seed:    dd 0
secret:  dd 0
tries:   dd 0
seedchar: db 0
nl:      db 0x0A

welcome_msg: db "=== Guess the Number (1-100) ===", 0x0A
welcome_len equ $ - welcome_msg

seed_prompt: db "Press any key to roll a secret number: "
seed_prompt_len equ $ - seed_prompt

guess_prompt: db "Your guess: "
guess_prompt_len equ $ - guess_prompt

high_msg: db "Too high.", 0x0A
high_msg_len equ $ - high_msg

low_msg: db "Too low.", 0x0A
low_msg_len equ $ - low_msg

win_msg1: db "Correct! You got it in "
win_msg1_len equ $ - win_msg1
win_msg2: db " tries.", 0x0A
win_msg2_len equ $ - win_msg2

lose_msg: db "Out of tries! The number was "
lose_msg_len equ $ - lose_msg

inputbuf: times INPUTMAX db 0
itoa_buf: times 12 db 0
