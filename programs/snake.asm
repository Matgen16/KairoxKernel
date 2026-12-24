BITS 64
DEFAULT ABS
org 0x10000000

SYS_EXIT      equ 1
SYS_WRITE     equ 2
SYS_READ      equ 3
SYS_SLEEP     equ 7
SYS_READ_NB   equ 8
SYS_FD_STDIN  equ 0
SYS_FD_STDOUT equ 1

COLS    equ 80
ROWS    equ 25
FIELD_H equ ROWS - 1
MAXLEN  equ 2048
CELLS   equ COLS * FIELD_H
TICK_MS equ 5

start:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, intro
    mov edx, intro_len
    int 0x80

    mov eax, SYS_READ
    mov edi, SYS_FD_STDIN
    mov rsi, seedbyte
    mov edx, 1
    int 0x80

    movzx eax, byte [seedbyte]
    imul eax, eax, 2654435761
    add eax, 0x9E3779B9
    or  eax, 1
    mov [seed], eax

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_clear
    mov edx, ansi_clear_len
    int 0x80

    mov word [snakelen], 4
    mov dword [dir], 1
    mov dword [score], 0
    mov dword [alive], 1
    mov dword [tick], 0

    xor rcx, rcx
.init_snake:
    mov eax, 40
    sub eax, ecx
    mov edx, 12
    call set_body
    inc rcx
    cmp rcx, 4
    jl .init_snake

    call place_food

.loop:

    mov eax, SYS_READ_NB
    mov edi, SYS_FD_STDIN
    mov rsi, keybuf
    mov edx, 1
    int 0x80
    cmp eax, 1
    jne .no_input

    movzx eax, byte [keybuf]
    cmp al, 'q'
    je  .quit
    cmp al, 'Q'
    je  .quit
    cmp al, 'w'
    je  .up
    cmp al, 'W'
    je  .up
    cmp al, 's'
    je  .down
    cmp al, 'S'
    je  .down
    cmp al, 'a'
    je  .left
    cmp al, 'A'
    je  .left
    cmp al, 'd'
    je  .right
    cmp al, 'D'
    je  .right
    jmp .no_input

.up:
    cmp dword [dir], 2
    je  .no_input
    mov dword [dir], 0
    jmp .no_input
.down:
    cmp dword [dir], 0
    je  .no_input
    mov dword [dir], 2
    jmp .no_input
.left:
    cmp dword [dir], 1
    je  .no_input
    mov dword [dir], 3
    jmp .no_input
.right:
    cmp dword [dir], 3
    je  .no_input
    mov dword [dir], 1

.no_input:

    mov eax, SYS_SLEEP
    mov edi, 10
    int 0x80

    inc dword [tick]
    cmp dword [tick], TICK_MS
    jl  .loop

    mov dword [tick], 0

    call advance
    cmp dword [alive], 0
    je  .dead

    call draw_full
    call draw_status
    jmp .loop

.dead:
    call draw_full
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_bottom
    mov edx, ansi_bottom_len
    int 0x80
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, dead_msg
    mov edx, dead_msg_len
    int 0x80
    mov eax, [score]
    call itoa
    mov rsi, rdi
    mov edx, ecx
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    int 0x80
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, dead_msg2
    mov edx, dead_msg2_len
    int 0x80

.quit:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_reset_and_home
    mov edx, ansi_reset_and_home_len
    int 0x80
    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80

set_body:
    mov r8, rcx
    shl r8, 2
    mov word [body + r8], ax
    mov word [body + r8 + 2], dx
    ret

get_body:
    mov r8, rcx
    shl r8, 2
    mov ax, word [body + r8]
    mov dx, word [body + r8 + 2]
    ret

advance:
    xor ecx, ecx
    call get_body
    mov r9w, ax
    mov r10w, dx

    mov eax, [dir]
    cmp eax, 0
    je  .mv_up
    cmp eax, 1
    je  .mv_right
    cmp eax, 2
    je  .mv_down
    dec r9w
    jmp .have_new
.mv_up:    dec r10w
           jmp .have_new
.mv_right: inc r9w
           jmp .have_new
.mv_down:  inc r10w

.have_new:
    cmp r9w, 0
    jl  .die
    cmp r9w, COLS
    jge .die
    cmp r10w, 0
    jl  .die
    cmp r10w, FIELD_H
    jge .die

    movzx r11, word [snakelen]
    mov r12, 1
.self_check:
    cmp r12, r11
    jge .self_ok
    mov ecx, r12d
    call get_body
    cmp ax, r9w
    jne .sc_next
    cmp dx, r10w
    je  .die
.sc_next:
    inc r12
    jmp .self_check
.self_ok:

    movzx eax, word [food_x]
    movzx edx, word [food_y]
    cmp ax, r9w
    jne .no_grow
    cmp dx, r10w
    jne .no_grow

    movzx r11, word [snakelen]
    cmp r11, MAXLEN
    jge .no_grow
    mov r12, r11
.shift_loop:
    cmp r12, 0
    jle .shift_done
    mov ecx, r12d
    dec ecx
    call get_body
    mov ecx, r12d
    call set_body
    dec r12
    jmp .shift_loop
.shift_done:
    xor ecx, ecx
    mov ax, r9w
    mov dx, r10w
    call set_body
    movzx r11, word [snakelen]
    inc r11
    mov [snakelen], r11w
    add dword [score], 10
    call place_food
    ret

.no_grow:
    movzx r11, word [snakelen]
    mov r12, r11
.shift2_loop:
    cmp r12, 0
    jle .shift2_done
    mov ecx, r12d
    dec ecx
    call get_body
    mov ecx, r12d
    call set_body
    dec r12
    jmp .shift2_loop
.shift2_done:
    xor ecx, ecx
    mov ax, r9w
    mov dx, r10w
    call set_body
    ret

.die:
    mov dword [alive], 0
    ret

place_food:
    mov r13d, 64
.retry:
    call rand_next
    xor edx, edx
    mov ecx, COLS
    div ecx
    mov [food_x], dx

    call rand_next
    xor edx, edx
    mov ecx, FIELD_H
    div ecx
    mov [food_y], dx

    movzx r11, word [snakelen]
    xor r12, r12
.overlap:
    cmp r12, r11
    jge .free
    mov ecx, r12d
    call get_body
    cmp ax, word [food_x]
    jne .ov_next
    cmp dx, word [food_y]
    je  .occupied
.ov_next:
    inc r12
    jmp .overlap
.free:
    ret
.occupied:
    dec r13d
    jnz .retry
    ret

draw_full:
    lea rdi, [cell_chars]
    mov ecx, CELLS
    mov al, ' '
    rep stosb

    movzx r11, word [snakelen]
    xor r12, r12
.body_place:
    cmp r12, r11
    jge .body_done
    mov ecx, r12d
    call get_body
    cmp ax, 0
    jl .body_next
    cmp ax, COLS
    jge .body_next
    cmp dx, 0
    jl .body_next
    cmp dx, FIELD_H
    jge .body_next
    movzx r13d, ax
    movzx r14d, dx
    mov eax, r14d
    imul eax, eax, COLS
    add eax, r13d
    mov cl, 'o'
    cmp r12, 0
    jne .not_head
    mov cl, 'O'
.not_head:
    lea rdi, [cell_chars]
    mov [rdi + rax], cl
.body_next:
    inc r12
    jmp .body_place
.body_done:

    cmp dword [alive], 0
    je .food_done
    movzx eax, word [food_y]
    imul eax, eax, COLS
    movzx edx, word [food_x]
    add eax, edx
    lea rdi, [cell_chars]
    mov byte [rdi + rax], '*'
.food_done:

    mov dword [scratch_pos], 0

    mov al, 0x1B
    call emit_al
    mov al, '['
    call emit_al
    mov al, 'H'
    call emit_al

    call emit_green

    xor r12, r12
.emit_loop:
    cmp r12, CELLS
    jge .emit_done
    lea rdi, [cell_chars]
    mov al, [rdi + r12]
    cmp al, 'O'
    je .emit_head
    cmp al, '*'
    je .emit_food
    call emit_al
    jmp .emit_next

.emit_head:
    call emit_bright_green
    mov al, 'O'
    call emit_al
    call emit_green
    jmp .emit_next

.emit_food:
    call emit_bright_red
    mov al, '*'
    call emit_al
    call emit_green

.emit_next:
    inc r12
    jmp .emit_loop
.emit_done:

    call emit_reset

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, scratch
    mov edx, [scratch_pos]
    int 0x80
    ret

emit_al:
    mov ecx, [scratch_pos]
    lea rdi, [scratch]
    mov [rdi + rcx], al
    inc ecx
    mov [scratch_pos], ecx
    ret

emit_green:
    mov al, 0x1B
    call emit_al
    mov al, '['
    call emit_al
    mov al, '3'
    call emit_al
    mov al, '2'
    call emit_al
    mov al, 'm'
    call emit_al
    ret

emit_bright_green:
    mov al, 0x1B
    call emit_al
    mov al, '['
    call emit_al
    mov al, '9'
    call emit_al
    mov al, '2'
    call emit_al
    mov al, 'm'
    call emit_al
    ret

emit_bright_red:
    mov al, 0x1B
    call emit_al
    mov al, '['
    call emit_al
    mov al, '9'
    call emit_al
    mov al, '1'
    call emit_al
    mov al, 'm'
    call emit_al
    ret

emit_reset:
    mov al, 0x1B
    call emit_al
    mov al, '['
    call emit_al
    mov al, '0'
    call emit_al
    mov al, 'm'
    call emit_al
    ret

draw_status:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_bottom_green
    mov edx, ansi_bottom_green_len
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, status_prefix
    mov edx, status_prefix_len
    int 0x80

    mov eax, [score]
    call itoa
    mov rsi, rdi
    mov edx, ecx
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, status_suffix
    mov edx, status_suffix_len
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_reset
    mov edx, ansi_reset_len
    int 0x80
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

seed:        dd 0xC0FFEE
seedbyte:    db 0
keybuf:      db 0
dir:         dd 1
score:       dd 0
alive:       dd 1
tick:        dd 0
snakelen:    dw 4
food_x:      dw 40
food_y:      dw 12

body:        times MAXLEN*4 db 0
cell_chars:  times CELLS db ' '
scratch:     times 16384 db 0
scratch_pos: dd 0
itoa_buf:    times 12 db 0

intro:       db "Snake -- WASD to move, Q to quit.", 10
             db "Press any key to start: "
intro_len    equ $ - intro

ansi_clear:        db 0x1B, '[', '2', 'J', 0x1B, '[', 'H'
ansi_clear_len     equ $ - ansi_clear
ansi_bottom:       db 0x1B, '[', '2', '5', ';', '1', 'H'
ansi_bottom_len    equ $ - ansi_bottom
ansi_bottom_green: db 0x1B, '[', '2', '5', ';', '1', 'H', 0x1B, '[', '92m', 0x1B, '[', 'K'
ansi_bottom_green_len equ $ - ansi_bottom_green
ansi_reset:        db 0x1B, '[', '0m'
ansi_reset_len     equ $ - ansi_reset
ansi_reset_and_home: db 0x1B, '[', '2', 'J', 0x1B, '[', 'H', 0x1B, '[', '0m'
ansi_reset_and_home_len equ $ - ansi_reset_and_home

status_prefix: db "Score: "
status_prefix_len equ $ - status_prefix
status_suffix: db "    WASD move  Q quit"
status_suffix_len equ $ - status_suffix

dead_msg:  db "  GAME OVER -- score "
dead_msg_len equ $ - dead_msg
dead_msg2: db " -- press Q"
dead_msg2_len equ $ - dead_msg2
