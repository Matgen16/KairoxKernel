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

BOARD_W   equ 10
BOARD_H   equ 20
WELL_X    equ 1
WELL_Y    equ 1
INFO_X    equ 14
TICK_MS   equ 10

start:

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, intro_msg
    mov edx, intro_len
    int 0x80

    mov eax, SYS_READ
    mov edi, SYS_FD_STDIN
    mov rsi, keybuf
    mov edx, 1
    int 0x80

    movzx eax, byte [keybuf]
    imul eax, eax, 2654435761
    add eax, 0x9E3779B9
    or  eax, 1
    mov [seed], eax

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_clear
    mov edx, ansi_clear_len
    int 0x80

    call init_game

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
    je .quit
    cmp al, 'Q'
    je .quit
    cmp al, 'a'
    je .k_left
    cmp al, 'A'
    je .k_left
    cmp al, 'd'
    je .k_right
    cmp al, 'D'
    je .k_right
    cmp al, 'w'
    je .k_rotate
    cmp al, 'W'
    je .k_rotate
    cmp al, 's'
    je .k_drop
    cmp al, 'S'
    je .k_drop
    jmp .no_input

.k_left:
    call try_move_left
    jmp .no_input
.k_right:
    call try_move_right
    jmp .no_input
.k_rotate:
    call try_rotate
    jmp .no_input
.k_drop:
    call try_move_down
    mov dword [drop_timer], 0
    call render
    cmp byte [game_over], 0
    jne .game_over
    jmp .loop

.no_input:
    mov eax, SYS_SLEEP
    mov edi, TICK_MS
    int 0x80

    inc dword [drop_timer]
    mov eax, [drop_interval]
    cmp [drop_timer], eax
    jl .loop

    mov dword [drop_timer], 0
    call try_move_down
    call render
    cmp byte [game_over], 0
    jne .game_over
    jmp .loop

.game_over:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_over_pos
    mov edx, ansi_over_pos_len
    int 0x80
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, over_msg
    mov edx, over_msg_len
    int 0x80

.gowait:
    mov eax, SYS_READ
    mov edi, SYS_FD_STDIN
    mov rsi, keybuf
    mov edx, 1
    int 0x80
    movzx eax, byte [keybuf]
    cmp al, 'q'
    je .quit
    cmp al, 'Q'
    je .quit
    jmp .gowait

.quit:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_reset
    mov edx, ansi_reset_len
    int 0x80
    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80

init_game:
    lea rdi, [board]
    mov ecx, BOARD_W * BOARD_H
    xor eax, eax
    rep stosb

    mov dword [score], 0
    mov dword [lines], 0
    mov dword [level], 1
    mov dword [drop_timer], 0
    mov dword [drop_interval], 50
    mov byte [game_over], 0

    call rand_piece
    mov [next_piece], al
    call spawn_piece
    ret

spawn_piece:
    movzx eax, byte [next_piece]
    mov [cur_piece], al
    mov byte [cur_rot], 0
    mov byte [cur_x], 3
    mov byte [cur_y], 0

    call rand_piece
    mov [next_piece], al

    call check_collision
    test al, al
    jz .ok
    mov byte [game_over], 1
.ok:
    ret

rand_piece:
    call rand_next
    xor edx, edx
    mov ecx, 7
    div ecx
    mov al, dl
    ret

rand_next:
    mov eax, [seed]
    imul eax, eax, 1103515245
    add eax, 12345
    mov [seed], eax
    ret

check_collision:
    push rbx
    push r12
    xor r12d, r12d
.cell_loop:
    cmp r12d, 4
    jge .no_collision

    movzx eax, byte [cur_piece]
    shl eax, 2
    movzx ecx, byte [cur_rot]
    add eax, ecx
    shl eax, 3
    mov ecx, r12d
    shl ecx, 1
    add eax, ecx
    lea rdi, [piece_table]
    movzx ecx, byte [rdi + rax]
    movzx ebx, byte [rdi + rax + 1]

    movzx edx, byte [cur_x]
    add edx, ecx
    movzx ecx, byte [cur_y]
    add ecx, ebx

    cmp edx, 0
    jl .collision
    cmp edx, BOARD_W
    jge .collision
    cmp ecx, BOARD_H
    jge .collision
    cmp ecx, 0
    jl .next_cell

    imul ecx, ecx, BOARD_W
    add ecx, edx
    lea rdi, [board]
    movzx eax, byte [rdi + rcx]
    test al, al
    jnz .collision

.next_cell:
    inc r12d
    jmp .cell_loop

.no_collision:
    xor eax, eax
    pop r12
    pop rbx
    ret
.collision:
    mov eax, 1
    pop r12
    pop rbx
    ret

try_move_left:
    dec byte [cur_x]
    call check_collision
    test al, al
    jz .ok
    inc byte [cur_x]
.ok:
    ret

try_move_right:
    inc byte [cur_x]
    call check_collision
    test al, al
    jz .ok
    dec byte [cur_x]
.ok:
    ret

try_move_down:
    inc byte [cur_y]
    call check_collision
    test al, al
    jz .ok
    dec byte [cur_y]
    call lock_piece
.ok:
    ret

try_rotate:
    movzx eax, byte [cur_rot]
    mov [saved_rot], al
    movzx eax, byte [cur_x]
    mov [saved_x], al

    movzx eax, byte [cur_rot]
    inc al
    and al, 3
    mov [cur_rot], al

    call check_collision
    test al, al
    jz .ok

    dec byte [cur_x]
    call check_collision
    test al, al
    jz .ok

    movzx eax, byte [saved_x]
    inc al
    mov [cur_x], al
    call check_collision
    test al, al
    jz .ok

    movzx eax, byte [saved_rot]
    mov [cur_rot], al
    movzx eax, byte [saved_x]
    mov [cur_x], al
.ok:
    ret

lock_piece:
    push r12
    push rbx
    xor r12d, r12d
.cell_loop:
    cmp r12d, 4
    jge .done

    movzx eax, byte [cur_piece]
    shl eax, 2
    movzx ecx, byte [cur_rot]
    add eax, ecx
    shl eax, 3
    mov ecx, r12d
    shl ecx, 1
    add eax, ecx
    lea rdi, [piece_table]
    movzx ecx, byte [rdi + rax]
    movzx ebx, byte [rdi + rax + 1]

    movzx edx, byte [cur_x]
    add edx, ecx
    movzx ecx, byte [cur_y]
    add ecx, ebx

    cmp ecx, 0
    jl .next

    imul ecx, ecx, BOARD_W
    add ecx, edx
    lea rdi, [board]
    movzx eax, byte [cur_piece]
    inc al
    mov [rdi + rcx], al
.next:
    inc r12d
    jmp .cell_loop
.done:
    pop rbx
    pop r12
    call clear_lines
    call spawn_piece
    ret

clear_lines:
    push r15
    push r14
    push rbx
    mov dword [cleared_this_call], 0
.rescan:
    mov r12d, BOARD_H - 1
.scan:
    cmp r12d, 0
    jl .scan_done

    mov eax, r12d
    imul eax, eax, BOARD_W
    lea r15, [board]
    add r15, rax
    xor ecx, ecx
.check_full:
    cmp ecx, BOARD_W
    jge .full
    movzx edx, byte [r15 + rcx]
    test dl, dl
    jz .not_full
    inc ecx
    jmp .check_full

.not_full:
    dec r12d
    jmp .scan

.full:

    mov r13d, r12d
.shift:
    cmp r13d, 0
    jle .clear0
    lea rbx, [board]
    mov eax, r13d
    dec eax
    imul eax, eax, BOARD_W
    add rbx, rax
    lea r14, [board]
    mov eax, r13d
    imul eax, eax, BOARD_W
    add r14, rax
    xor ecx, ecx
.shift_cell:
    cmp ecx, BOARD_W
    jge .shift_done
    movzx eax, byte [rbx + rcx]
    mov [r14 + rcx], al
    inc ecx
    jmp .shift_cell
.shift_done:
    dec r13d
    jmp .shift

.clear0:
    lea rdi, [board]
    xor ecx, ecx
.clear0_loop:
    cmp ecx, BOARD_W
    jge .clear0_done
    mov byte [rdi + rcx], 0
    inc ecx
    jmp .clear0_loop
.clear0_done:

    inc dword [cleared_this_call]
    inc dword [lines]
    jmp .scan

.scan_done:
    mov eax, [cleared_this_call]
    test eax, eax
    jz .score_done
    cmp eax, 1
    je .s1
    cmp eax, 2
    je .s2
    cmp eax, 3
    je .s3
    add dword [score], 800
    jmp .lvl
.s1:
    add dword [score], 100
    jmp .lvl
.s2:
    add dword [score], 300
    jmp .lvl
.s3:
    add dword [score], 500
.lvl:
    mov eax, [lines]
    xor edx, edx
    mov ecx, 10
    div ecx
    inc eax
    mov [level], eax
    dec eax
    imul eax, eax, 3
    mov ecx, 15
    sub ecx, eax
    cmp ecx, 5
    jge .ok
    mov ecx, 5
.ok:
    mov [drop_interval], ecx
.score_done:
    pop rbx
    pop r14
    pop r15
    ret

render:
    call clear_frame
    call draw_border
    call draw_board
    call draw_piece
    call draw_info
    call draw_next_preview
    call draw_help
    call emit_frame
    ret

clear_frame:
    lea rdi, [frame_chars]
    mov ecx, 2000
    mov al, ' '
    rep stosb
    lea rdi, [frame_colors]
    mov ecx, 2000
    xor al, al
    rep stosb
    ret

put_char:
    push rax
    push rdi
    push rcx
    mov ecx, r9d
    imul ecx, ecx, 80
    add ecx, r8d
    lea rdi, [frame_chars]
    mov [rdi + rcx], r10b
    lea rdi, [frame_colors]
    mov [rdi + rcx], al
    pop rcx
    pop rdi
    pop rax
    ret

draw_border:

    mov r8b, 0
    mov r9b, 0
    mov r10b, 0xC9
    mov al, 8
    call put_char

    mov r8b, 1
    mov r10b, 0xCD
    mov ecx, 10
.tl:
    call put_char
    inc r8b
    dec ecx
    jnz .tl

    mov r8b, 11
    mov r10b, 0xBB
    call put_char

    mov r8b, 0
    mov r9b, 21
    mov r10b, 0xC8
    call put_char

    mov r8b, 1
    mov r10b, 0xCD
    mov ecx, 10
.bl:
    call put_char
    inc r8b
    dec ecx
    jnz .bl

    mov r8b, 11
    mov r10b, 0xBC
    call put_char

    mov r9b, 1
    mov ecx, 20
.side:
    mov r8b, 0
    mov r10b, 0xBA
    call put_char
    mov r8b, 11
    call put_char
    inc r9b
    dec ecx
    jnz .side
    ret

draw_board:
    push r12
    push r13
    xor r13d, r13d
.y:
    cmp r13d, BOARD_H
    jge .done
    xor r12d, r12d
.x:
    cmp r12d, BOARD_W
    jge .next_y
    mov eax, r13d
    imul eax, eax, BOARD_W
    add eax, r12d
    lea rdi, [board]
    movzx eax, byte [rdi + rax]
    test al, al
    jz .next_x

    mov r8d, r12d
    add r8d, WELL_X
    mov r9d, r13d
    add r9d, WELL_Y
    mov r10b, 0x20
    call put_char
.next_x:
    inc r12d
    jmp .x
.next_y:
    inc r13d
    jmp .y
.done:
    pop r13
    pop r12
    ret

draw_piece:
    cmp byte [game_over], 0
    jne .skip
    push r12
    xor r12d, r12d
.cell:
    cmp r12d, 4
    jge .done
    movzx eax, byte [cur_piece]
    shl eax, 2
    movzx ecx, byte [cur_rot]
    add eax, ecx
    shl eax, 3
    mov ecx, r12d
    shl ecx, 1
    add eax, ecx
    lea rdi, [piece_table]
    movzx ecx, byte [rdi + rax]
    movzx edx, byte [rdi + rax + 1]
    movzx r8d, byte [cur_x]
    add r8d, ecx
    movzx r9d, byte [cur_y]
    add r9d, edx
    cmp r9d, 0
    jl .next
    cmp r8d, 0
    jl .next
    cmp r8d, BOARD_W
    jge .next
    cmp r9d, BOARD_H
    jge .next
    add r8d, WELL_X
    add r9d, WELL_Y
    mov r10b, 0xDB
    movzx eax, byte [cur_piece]
    inc al
    call put_char
.next:
    inc r12d
    jmp .cell
.done:
    pop r12
.skip:
    ret

draw_info:

    mov r8b, INFO_X
    mov r9b, 0
    mov al, 9
    lea rsi, [title_text]
    call draw_string

    mov r8b, INFO_X
    mov r9b, 2
    mov al, 7
    lea rsi, [lbl_score]
    call draw_string
    mov eax, [score]
    call itoa
    mov r8b, INFO_X + 7
    mov r9b, 2
    mov al, 7
    call draw_string

    mov r8b, INFO_X
    mov r9b, 3
    mov al, 7
    lea rsi, [lbl_lines]
    call draw_string
    mov eax, [lines]
    call itoa
    mov r8b, INFO_X + 7
    mov r9b, 3
    mov al, 7
    call draw_string

    mov r8b, INFO_X
    mov r9b, 4
    mov al, 7
    lea rsi, [lbl_level]
    call draw_string
    mov eax, [level]
    call itoa
    mov r8b, INFO_X + 7
    mov r9b, 4
    mov al, 7
    call draw_string

    mov r8b, INFO_X
    mov r9b, 6
    mov al, 9
    lea rsi, [lbl_next]
    call draw_string
    ret

draw_next_preview:
    push r12
    xor r12d, r12d
.cell:
    cmp r12d, 4
    jge .done
    movzx eax, byte [next_piece]
    shl eax, 2
    shl eax, 3
    mov ecx, r12d
    shl ecx, 1
    add eax, ecx
    lea rdi, [piece_table]
    movzx ecx, byte [rdi + rax]
    movzx edx, byte [rdi + rax + 1]
    mov r8d, ecx
    add r8d, INFO_X
    mov r9d, edx
    add r9d, 8
    mov r10b, 0xDB
    movzx eax, byte [next_piece]
    inc al
    call put_char
    inc r12d
    jmp .cell
.done:
    pop r12
    ret

draw_help:
    mov r8b, 0
    mov r9b, 23
    mov al, 9
    lea rsi, [help_text]
    call draw_string
    ret

draw_string:
    push rsi
.loop:
    mov r10b, [rsi]
    test r10b, r10b
    jz .done
    call put_char
    inc rsi
    inc r8b
    jmp .loop
.done:
    pop rsi
    ret

itoa:
    push rbx
    lea rdi, [num_buf + 10]
    mov byte [rdi], 0
    mov ebx, 10
.loop:
    xor edx, edx
    div ebx
    add dl, '0'
    dec rdi
    mov [rdi], dl
    test eax, eax
    jnz .loop
    mov rsi, rdi
    pop rbx
    ret

emit_frame:
    push r12
    push r13
    push r14

    mov dword [scratch_pos], 0
    mov al, 0x1B
    call emit_al
    mov al, '['
    call emit_al
    mov al, 'H'
    call emit_al

    mov byte [last_color], 0xFF
    xor r12d, r12d
.loop:
    cmp r12d, 1920
    jge .done

    lea rdi, [frame_chars]
    movzx r10d, byte [rdi + r12]
    lea rdi, [frame_colors]
    movzx r14d, byte [rdi + r12]

    cmp r14b, [last_color]
    je .no_sgr
    mov [last_color], r14b
    call emit_sgr
.no_sgr:
    mov al, r10b
    call emit_al
    inc r12d
    jmp .loop
.done:

    mov al, 0x1B
    call emit_al
    mov al, '['
    call emit_al
    mov al, '0'
    call emit_al
    mov al, 'm'
    call emit_al

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    lea rsi, [scratch]
    mov edx, [scratch_pos]
    int 0x80

    pop r14
    pop r13
    pop r12
    ret

emit_al:
    push rbx
    push rcx
    push rdi
    mov ebx, [scratch_pos]
    lea rdi, [scratch]
    mov [rdi + rbx], al
    inc ebx
    mov [scratch_pos], ebx
    pop rdi
    pop rcx
    pop rbx
    ret

emit_sgr:
    push rax
    push rcx
    push rdi
    push rsi
    movzx eax, r14b
    imul eax, eax, 6
    lea rsi, [sgr_table]
    add rsi, rax
    mov ecx, [scratch_pos]
    lea rdi, [scratch]
    add rdi, rcx
    mov al, [rsi+0]
    mov [rdi+0], al
    mov al, [rsi+1]
    mov [rdi+1], al
    mov al, [rsi+2]
    mov [rdi+2], al
    mov al, [rsi+3]
    mov [rdi+3], al
    mov al, [rsi+4]
    mov [rdi+4], al
    mov al, [rsi+5]
    mov [rdi+5], al
    add ecx, 6
    mov [scratch_pos], ecx
    pop rsi
    pop rdi
    pop rcx
    pop rax
    ret

seed:          dd 0xC0FFEE
keybuf:        db 0

cur_piece:     db 0
cur_rot:       db 0
cur_x:         db 3
cur_y:         db 0
next_piece:    db 0
saved_rot:     db 0
saved_x:       db 0

score:         dd 0
lines:         dd 0
level:         dd 1
drop_timer:    dd 0
drop_interval: dd 50
game_over:     db 0
cleared_this_call: dd 0

board:         times BOARD_W * BOARD_H db 0
frame_chars:   times 2000 db ' '
frame_colors:  times 2000 db 0
scratch:       times 32768 db 0
scratch_pos:   dd 0
last_color:    db 0xFF
num_buf:       times 16 db 0

piece_table:

    db 0,1, 1,1, 2,1, 3,1
    db 2,0, 2,1, 2,2, 2,3
    db 0,2, 1,2, 2,2, 3,2
    db 1,0, 1,1, 1,2, 1,3

    db 1,0, 2,0, 1,1, 2,1
    db 1,0, 2,0, 1,1, 2,1
    db 1,0, 2,0, 1,1, 2,1
    db 1,0, 2,0, 1,1, 2,1

    db 1,0, 0,1, 1,1, 2,1
    db 3,1, 2,0, 2,1, 2,2
    db 2,3, 3,2, 2,2, 1,2
    db 0,2, 1,3, 1,2, 1,1

    db 1,0, 2,0, 0,1, 1,1
    db 2,0, 3,1, 2,1, 3,2
    db 3,2, 2,3, 2,2, 1,3
    db 1,3, 0,2, 1,2, 0,1

    db 0,0, 1,0, 1,1, 2,1
    db 3,0, 3,1, 2,1, 2,2
    db 3,3, 2,3, 2,2, 1,2
    db 0,3, 0,2, 1,2, 1,1

    db 0,0, 0,1, 1,1, 2,1
    db 3,0, 2,0, 2,1, 2,2
    db 3,3, 3,2, 2,2, 1,2
    db 0,3, 1,3, 1,2, 1,1

    db 2,0, 0,1, 1,1, 2,1
    db 3,2, 2,0, 2,1, 2,2
    db 1,3, 3,2, 2,2, 1,2
    db 0,1, 1,3, 1,2, 1,1

sgr_table:

    db 0x1B, '[', '0', '4', '0', 'm'
    db 0x1B, '[', '1', '0', '6', 'm'
    db 0x1B, '[', '1', '0', '3', 'm'
    db 0x1B, '[', '1', '0', '5', 'm'
    db 0x1B, '[', '1', '0', '2', 'm'
    db 0x1B, '[', '1', '0', '1', 'm'
    db 0x1B, '[', '1', '0', '4', 'm'
    db 0x1B, '[', '1', '0', '7', 'm'
    db 0x1B, '[', '0', '4', '0', 'm'
    db 0x1B, '[', '0', '4', '0', 'm'

intro_msg:  db "=== TETRIS ===", 10
            db "A/D move  W rotate  S soft drop  Q quit", 10
            db "Press any key to start: "
intro_len   equ $ - intro_msg

title_text: db "TETRIS", 0
lbl_score:  db "Score: ", 0
lbl_lines:  db "Lines: ", 0
lbl_level:  db "Level: ", 0
lbl_next:   db "Next:", 0
help_text:  db "A/D move  W rotate  S soft drop  Q quit", 0

over_msg:   db 10, 10, "  GAME OVER -- press Q to quit", 10, 0
over_msg_len equ $ - over_msg

ansi_clear:     db 0x1B, '[', '2', 'J', 0x1B, '[', 'H'
ansi_clear_len  equ $ - ansi_clear
ansi_over_pos:  db 0x1B, '[', '1', '2', ';', '3', '0', 'H'
ansi_over_pos_len equ $ - ansi_over_pos
ansi_reset:     db 0x1B, '[', '0', 'm'
ansi_reset_len  equ $ - ansi_reset
