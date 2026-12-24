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

MAZE_W  equ 19
MAZE_H  equ 17
MAZE_CELLS equ MAZE_W * MAZE_H

MAZE_OFF_X equ 30
MAZE_OFF_Y equ 2

TICK_MS          equ 10
PAC_MOVE_EVERY   equ 10
GHOST_MOVE_EVERY equ 15
RENDER_EVERY     equ 5
TICK_WRAP        equ 9000

DIR_UP    equ 0
DIR_RIGHT equ 1
DIR_DOWN  equ 2
DIR_LEFT  equ 3

CT_EMPTY  equ 0
CT_WALL   equ 1
CT_PELLET equ 2
CT_POWER  equ 3

SGR_DEF_FG    equ 0
SGR_WALL_FG   equ 1
SGR_PELLET_FG equ 7
SGR_POWER_FG  equ 8
SGR_BG_BLACK  equ 10
SGR_PAC       equ 16
SGR_GHOST0    equ 17
SGR_GHOST1    equ 18
SGR_GHOST2    equ 19
SGR_GHOST3    equ 20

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
    call poll_input

    mov eax, SYS_SLEEP
    mov edi, TICK_MS
    int 0x80

    inc dword [tick]

    mov eax, [tick]
    xor edx, edx
    mov ecx, PAC_MOVE_EVERY
    div ecx
    test edx, edx
    jnz .no_pac
    call pac_move
.no_pac:

    mov eax, [tick]
    xor edx, edx
    mov ecx, GHOST_MOVE_EVERY
    div ecx
    test edx, edx
    jnz .no_ghost
    call ghosts_move
.no_ghost:

    mov eax, [tick]
    xor edx, edx
    mov ecx, RENDER_EVERY
    div ecx
    test edx, edx
    jnz .no_render
    call render
.no_render:

    cmp dword [tick], TICK_WRAP
    jl  .no_wrap
    mov dword [tick], 0
.no_wrap:

    cmp byte [game_over], 0
    jne .game_over
    jmp .loop

.game_over:
    call render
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
    mov eax, [score]
    call itoa
    mov rsi, rdi
    mov edx, ecx
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    int 0x80

.gowait:
    mov eax, SYS_READ
    mov edi, SYS_FD_STDIN
    mov rsi, keybuf
    mov edx, 1
    int 0x80
    movzx eax, byte [keybuf]
    cmp al, 'q'
    je  .quit
    cmp al, 'Q'
    je  .quit
    jmp .gowait

.quit:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_reset_clear
    mov edx, ansi_reset_clear_len
    int 0x80
    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80

poll_input:
.poll:
    mov eax, SYS_READ_NB
    mov edi, SYS_FD_STDIN
    mov rsi, keybuf
    mov edx, 1
    int 0x80
    cmp eax, 1
    jne .done
    movzx eax, byte [keybuf]
    cmp al, 'q'
    je  .quit
    cmp al, 'Q'
    je  .quit
    call handle_key
    jmp .poll
.quit:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_reset_clear
    mov edx, ansi_reset_clear_len
    int 0x80
    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80
.done:
    ret

handle_key:
    cmp al, 'w'
    je  .up
    cmp al, 'W'
    je  .up
    cmp al, 'a'
    je  .left
    cmp al, 'A'
    je  .left
    cmp al, 'd'
    je  .right
    cmp al, 'D'
    je  .right
    cmp al, 's'
    je  .down
    cmp al, 'S'
    je  .down
    ret
.up:
    mov byte [pac_next_dir], DIR_UP
    ret
.down:
    mov byte [pac_next_dir], DIR_DOWN
    ret
.left:
    mov byte [pac_next_dir], DIR_LEFT
    ret
.right:
    mov byte [pac_next_dir], DIR_RIGHT
    ret

init_game:

    lea rsi, [maze_data]
    lea rdi, [maze]
    mov ecx, MAZE_CELLS
.copy:
    mov al, [rsi]
    cmp al, '#'
    je  .wall
    cmp al, '.'
    je  .pellet
    cmp al, 'o'
    je  .power
    xor al, al
    jmp .store
.wall:
    mov al, CT_WALL
    jmp .store
.pellet:
    mov al, CT_PELLET
    jmp .store
.power:
    mov al, CT_POWER
.store:
    mov [rdi], al
    inc rsi
    inc rdi
    dec ecx
    jnz .copy

    mov byte [pac_x], 9
    mov byte [pac_y], 14
    mov byte [pac_dir], DIR_LEFT
    mov byte [pac_next_dir], DIR_LEFT

    mov byte [g0_x], 5
    mov byte [g0_y], 9
    mov byte [g0_dir], DIR_UP
    mov byte [g1_x], 13
    mov byte [g1_y], 9
    mov byte [g1_dir], DIR_UP
    mov byte [g2_x], 5
    mov byte [g2_y], 5
    mov byte [g2_dir], DIR_DOWN
    mov byte [g3_x], 13
    mov byte [g3_y], 5
    mov byte [g3_dir], DIR_DOWN

    lea rsi, [maze]
    mov ecx, MAZE_CELLS
    xor edx, edx
.count:
    mov al, [rsi]
    cmp al, CT_PELLET
    je  .inc
    cmp al, CT_POWER
    jne .next
.inc:
    inc edx
.next:
    inc rsi
    dec ecx
    jnz .count
    mov [pellets_left], edx

    mov dword [score], 0
    mov dword [tick], 0
    mov byte [game_over], 0
    mov byte [pac_mouth], 0
    ret

get_cell:
    movzx eax, r9b
    imul eax, eax, MAZE_W
    movzx edx, r8b
    add eax, edx
    lea rdi, [maze]
    movzx eax, byte [rdi + rax]
    ret

pac_move:

    mov al, [pac_next_dir]
    movzx r8d, byte [pac_x]
    movzx r9d, byte [pac_y]
    call try_step
    test al, al
    jz  .try_current

    mov [pac_x], r8b
    mov [pac_y], r9b
    mov al, [pac_next_dir]
    mov [pac_dir], al
    jmp .eat
.try_current:
    mov al, [pac_dir]
    movzx r8d, byte [pac_x]
    movzx r9d, byte [pac_y]
    call try_step
    test al, al
    jz  .done
    mov [pac_x], r8b
    mov [pac_y], r9b
.eat:
    call pac_eat
.done:

    mov al, [pac_mouth]
    xor al, 1
    mov [pac_mouth], al
    ret

try_step:
    push rbx
    push rcx
    push rdx
    mov bl, al
    mov cl, r8b
    mov dl, r9b
    cmp bl, DIR_UP
    je  .up
    cmp bl, DIR_RIGHT
    je  .right
    cmp bl, DIR_DOWN
    je  .down
    dec cl
    jmp .check
.up:
    dec dl
    jmp .check
.right:
    inc cl
    jmp .check
.down:
    inc dl
.check:
    cmp cl, 0
    jl  .fail
    cmp cl, MAZE_W
    jge .fail
    cmp dl, 0
    jl  .fail
    cmp dl, MAZE_H
    jge .fail
    push r8
    push r9
    mov r8b, cl
    mov r9b, dl
    call get_cell
    pop r9
    pop r8
    cmp al, CT_WALL
    je  .fail
    mov r8b, cl
    mov r9b, dl
    mov al, 1
    pop rdx
    pop rcx
    pop rbx
    ret
.fail:
    xor al, al
    pop rdx
    pop rcx
    pop rbx
    ret

pac_eat:
    movzx r8d, byte [pac_x]
    movzx r9d, byte [pac_y]
    call get_cell
    cmp al, CT_PELLET
    je  .pellet
    cmp al, CT_POWER
    je  .power
    ret
.pellet:
    add dword [score], 10
    dec dword [pellets_left]
    call clear_pac_cell
    jmp .check_win
.power:
    add dword [score], 50
    dec dword [pellets_left]
    call clear_pac_cell
.check_win:
    cmp dword [pellets_left], 0
    jne .done
    mov byte [game_over], 1
.done:
    ret

clear_pac_cell:
    movzx eax, r9b
    imul eax, eax, MAZE_W
    movzx edx, r8b
    add eax, edx
    lea rdi, [maze]
    mov byte [rdi + rax], CT_EMPTY
    ret

ghosts_move:

    movzx r8d, byte [g0_x]
    movzx r9d, byte [g0_y]
    mov al, [g0_dir]
    call ghost_step
    mov [g0_x], r8b
    mov [g0_y], r9b
    mov [g0_dir], al

    movzx r8d, byte [g1_x]
    movzx r9d, byte [g1_y]
    mov al, [g1_dir]
    call ghost_step
    mov [g1_x], r8b
    mov [g1_y], r9b
    mov [g1_dir], al

    movzx r8d, byte [g2_x]
    movzx r9d, byte [g2_y]
    mov al, [g2_dir]
    call ghost_step
    mov [g2_x], r8b
    mov [g2_y], r9b
    mov [g2_dir], al

    movzx r8d, byte [g3_x]
    movzx r9d, byte [g3_y]
    mov al, [g3_dir]
    call ghost_step
    mov [g3_x], r8b
    mov [g3_y], r9b
    mov [g3_dir], al

    movzx eax, byte [pac_x]
    movzx edx, byte [pac_y]
    cmp al, [g0_x]
    jne .c1
    cmp dl, [g0_y]
    je  .caught
.c1:
    cmp al, [g1_x]
    jne .c2
    cmp dl, [g1_y]
    je  .caught
.c2:
    cmp al, [g2_x]
    jne .c3
    cmp dl, [g2_y]
    je  .caught
.c3:
    cmp al, [g3_x]
    jne .done
    cmp dl, [g3_y]
    je  .caught
    ret
.caught:
    mov byte [game_over], 1
.done:
    ret

ghost_step:
    push rbx
    push r12
    push r13
    push r14
    push r15

    mov r14b, r8b
    mov r15b, r9b
    mov r12b, al

    mov r8b, r14b
    mov r9b, r15b
    mov al, r12b
    call try_step
    test al, al
    jnz .success

    mov al, r12b
    xor al, 2
    mov r13b, al

    mov r11b, 8
.retry:
    dec r11b
    jz  .give_up

    call rand_next
    xor edx, edx
    mov ecx, 4
    div ecx
    mov al, dl
    cmp al, r13b
    je  .retry

    mov r8b, r14b
    mov r9b, r15b
    mov r10b, al
    call try_step
    test al, al
    jz  .retry

    mov r12b, r10b
    jmp .success

.give_up:
    mov r8b, r14b
    mov r9b, r15b

.success:
    mov al, r12b
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

rand_next:
    mov eax, [seed]
    imul eax, eax, 1103515245
    add eax, 12345
    mov [seed], eax
    ret

render:
    call clear_frame
    call draw_maze
    call draw_pac
    call draw_ghosts
    call draw_status
    call emit_frame
    ret

clear_frame:
    lea rdi, [cell_chars]
    mov ecx, 1920
    mov al, ' '
    rep stosb
    lea rdi, [cell_sgr]
    mov ecx, 1920
    mov al, SGR_BG_BLACK
    rep stosb
    ret

put_char:
    push rax
    push rcx
    push rdi
    movzx ecx, r9b
    imul ecx, ecx, 80
    movzx edx, r8b
    add ecx, edx
    lea rdi, [cell_chars]
    mov [rdi + rcx], r10b
    lea rdi, [cell_sgr]
    mov [rdi + rcx], al
    pop rdi
    pop rcx
    pop rax
    ret

draw_maze:
    xor r12d, r12d
.loop:
    cmp r12d, MAZE_CELLS
    jge .done

    lea rdi, [maze]
    movzx eax, byte [rdi + r12]

    mov eax, r12d
    xor edx, edx
    mov ecx, MAZE_W
    div ecx

    mov r13b, dl
    mov r15b, al

    lea rdi, [maze]
    movzx eax, byte [rdi + r12]

    cmp al, CT_WALL
    je  .wall
    cmp al, CT_PELLET
    je  .pellet
    cmp al, CT_POWER
    je  .power

    jmp .next
.wall:
    mov r8b, r13b
    add r8b, MAZE_OFF_X
    mov r9b, r15b
    add r9b, MAZE_OFF_Y
    mov r10b, 0xDB
    mov al, SGR_WALL_FG
    call put_char
    jmp .next
.pellet:
    mov r8b, r13b
    add r8b, MAZE_OFF_X
    mov r9b, r15b
    add r9b, MAZE_OFF_Y
    mov r10b, '.'
    mov al, SGR_PELLET_FG
    call put_char
    jmp .next
.power:
    mov r8b, r13b
    add r8b, MAZE_OFF_X
    mov r9b, r15b
    add r9b, MAZE_OFF_Y
    mov r10b, 'o'
    mov al, SGR_POWER_FG
    call put_char
.next:
    inc r12d
    jmp .loop
.done:
    ret

draw_pac:
    movzx r8d, byte [pac_x]
    add r8d, MAZE_OFF_X
    movzx r9d, byte [pac_y]
    add r9d, MAZE_OFF_Y
    mov r10b, ' '
    mov al, SGR_PAC
    call put_char
    ret

draw_ghosts:
    movzx r8d, byte [g0_x]
    add r8d, MAZE_OFF_X
    movzx r9d, byte [g0_y]
    add r9d, MAZE_OFF_Y
    mov r10b, ' '
    mov al, SGR_GHOST0
    call put_char

    movzx r8d, byte [g1_x]
    add r8d, MAZE_OFF_X
    movzx r9d, byte [g1_y]
    add r9d, MAZE_OFF_Y
    mov r10b, ' '
    mov al, SGR_GHOST1
    call put_char

    movzx r8d, byte [g2_x]
    add r8d, MAZE_OFF_X
    movzx r9d, byte [g2_y]
    add r9d, MAZE_OFF_Y
    mov r10b, ' '
    mov al, SGR_GHOST2
    call put_char

    movzx r8d, byte [g3_x]
    add r8d, MAZE_OFF_X
    movzx r9d, byte [g3_y]
    add r9d, MAZE_OFF_Y
    mov r10b, ' '
    mov al, SGR_GHOST3
    call put_char
    ret

draw_status:

    mov r8b, 30
    mov r9b, 23
    mov al, SGR_DEF_FG
    lea rsi, [score_label]
    call draw_string

    mov eax, [score]
    call itoa
    mov r8b, 37
    mov r9b, 23
    mov al, SGR_DEF_FG
    call draw_string

    mov r8b, 30
    mov r9b, 24
    mov al, SGR_DEF_FG
    lea rsi, [help_label]
    call draw_string
    ret

draw_string:
.loop:
    mov r10b, [rsi]
    test r10b, r10b
    jz  .done
    call put_char
    inc rsi
    inc r8b
    jmp .loop
.done:
    ret

itoa:
    lea rdi, [itoa_buf + 10]
    mov byte [rdi], 0
    xor ecx, ecx
    mov ebx, 10
.loop:
    xor edx, edx
    div ebx
    add dl, '0'
    dec rdi
    mov [rdi], dl
    inc ecx
    test eax, eax
    jnz .loop
    ret

emit_frame:
    mov dword [scratch_pos], 0
    mov al, 0x1B
    call emit_al
    mov al, '['
    call emit_al
    mov al, 'H'
    call emit_al

    mov byte [last_sgr], 0xFF

    xor r12d, r12d
.loop:
    cmp r12d, 1920
    jge .done

    lea rdi, [cell_sgr]
    movzx r14d, byte [rdi + r12]
    cmp r14b, [last_sgr]
    je  .no_sgr
    mov [last_sgr], r14b
    call emit_sgr
.no_sgr:
    lea rdi, [cell_chars]
    mov al, [rdi + r12]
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
    ret

emit_al:
    mov ecx, [scratch_pos]
    lea rdi, [scratch]
    mov [rdi + rcx], al
    inc ecx
    mov [scratch_pos], ecx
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
tick:          dd 0
score:         dd 0
pellets_left:  dd 0
game_over:     db 0
pac_mouth:     db 0

pac_x:         db 0
pac_y:         db 0
pac_dir:       db 0
pac_next_dir:  db 0

g0_x:          db 0
g0_y:          db 0
g0_dir:        db 0
g1_x:          db 0
g1_y:          db 0
g1_dir:        db 0
g2_x:          db 0
g2_y:          db 0
g2_dir:        db 0
g3_x:          db 0
g3_y:          db 0
g3_dir:        db 0

scratch_pos:   dd 0
last_sgr:      db 0xFF
itoa_buf:      times 16 db 0

maze:          times MAZE_CELLS db 0
cell_chars:    times 1920 db ' '
cell_sgr:      times 1920 db 0
scratch:       times 24000 db 0

maze_data:
    db "###################"
    db "#.................#"
    db "#.##.####.####.##.#"
    db "#o##.####.####.##o#"
    db "#.##.####.####.##.#"
    db "#.................#"
    db "#.##.#.#####.#.##.#"
    db "#.....#..#..#.....#"
    db "####.#.#####.#.####"
    db "#.................#"
    db "####.#.#####.#.####"
    db "#.................#"
    db "#.##.####.####.##.#"
    db "#o##.####.####.##o#"
    db "#.................#"
    db "#.##.####.####.##.#"
    db "###################"

sgr_table:
    db 0x1B, '[', '0', '3', '7', 'm'
    db 0x1B, '[', '0', '3', '4', 'm'
    db 0x1B, '[', '0', '3', '3', 'm'
    db 0x1B, '[', '0', '3', '2', 'm'
    db 0x1B, '[', '0', '3', '1', 'm'
    db 0x1B, '[', '0', '3', '5', 'm'
    db 0x1B, '[', '0', '3', '6', 'm'
    db 0x1B, '[', '1', '3', '7', 'm'
    db 0x1B, '[', '1', '3', '3', 'm'
    db 0x1B, '[', '1', '3', '2', 'm'
    db 0x1B, '[', '0', '4', '0', 'm'
    db 0x1B, '[', '0', '4', '4', 'm'
    db 0x1B, '[', '0', '4', '3', 'm'
    db 0x1B, '[', '0', '4', '2', 'm'
    db 0x1B, '[', '0', '4', '1', 'm'
    db 0x1B, '[', '1', '0', '4', 'm'
    db 0x1B, '[', '1', '0', '3', 'm'
    db 0x1B, '[', '1', '0', '1', 'm'
    db 0x1B, '[', '1', '0', '5', 'm'
    db 0x1B, '[', '1', '0', '6', 'm'
    db 0x1B, '[', '1', '0', '2', 'm'

intro_msg:  db "=== PAC-MAN ===", 10
            db "WASD to move, Q to quit.", 10
            db "Eat all pellets. Avoid the ghosts.", 10
            db "Press any key to start: "
intro_len   equ $ - intro_msg

score_label: db "Score: ", 0
help_label:  db "WASD move  Q quit    ", 0

over_msg:   db " -- press Q", 10, 0
over_msg_len equ $ - over_msg

ansi_clear:         db 0x1B, '[', '2', 'J', 0x1B, '[', 'H'
ansi_clear_len      equ $ - ansi_clear
ansi_over_pos:      db 0x1B, '[', '1', '7', ';', '3', '0', 'H'
ansi_over_pos_len   equ $ - ansi_over_pos
ansi_reset_clear:   db 0x1B, '[', '2', 'J', 0x1B, '[', 'H', 0x1B, '[', '0', 'm'
ansi_reset_clear_len equ $ - ansi_reset_clear
