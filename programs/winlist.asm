BITS 64
org 0x10000000
%include "win.inc"

NITEMS   equ 6
ITEMLEN  equ 16
LISTROW  equ 2
LISTCOL  equ 2
GREY     equ 0xAAAAAA
CYAN     equ 0x55FFFF
YELLOW   equ 0xFFFF55

_start:
    mov eax, SYS_WIN_CREATE
    mov rdi, title
    xor esi, esi
    int 0x80
    test rax, rax
    js .fail
    mov r12, rax

    xor ebx, ebx
.tag:
    lea eax, [rbx + LISTROW]
    mov [tg + TAG_ROW], eax
    mov dword [tg + TAG_COL], LISTCOL
    mov dword [tg + TAG_LEN], ITEMLEN
    mov dword [tg + TAG_TYPE], WIN_TAG_CUSTOM
    lea eax, [rbx + 1]
    mov [tg + TAG_ID], eax
    mov eax, SYS_WIN_TAG
    mov rdi, r12
    mov rsi, tg
    int 0x80
    inc ebx
    cmp ebx, NITEMS
    jb .tag

    call redraw

.loop:
    mov eax, SYS_EVENT_WAIT
    mov rdi, ev
    int 0x80
    cmp rax, 1
    jne .quit
    mov eax, [ev + EV_TYPE]
    cmp eax, WIN_EV_CLOSE
    je .quit
    cmp eax, WIN_EV_KEY
    je .key
    cmp eax, WIN_EV_MOUSE
    je .mouse
    mov qword [lastev], s_other
    call redraw
    jmp .loop

.key:
    cmp byte [ev + EV_PRESSED], 0
    je .loop
    mov eax, [ev + EV_X]
    cmp eax, KEY_ESC
    je .quit
    cmp eax, 'q'
    je .quit
    cmp eax, KEY_UP
    je .up
    cmp eax, KEY_DOWN
    je .down
    cmp eax, KEY_ENTER
    jne .keydone
    mov eax, [sel]
    mov [chosen], eax
.keydone:
    mov qword [lastev], s_key
    call redraw
    jmp .loop
.up:
    dec dword [sel]
    jmp .clamp
.down:
    inc dword [sel]
.clamp:
    cmp dword [sel], 0
    jge .hi
    mov dword [sel], 0
.hi:
    cmp dword [sel], NITEMS - 1
    jle .keydone
    mov dword [sel], NITEMS - 1
    jmp .keydone

.mouse:
    movzx eax, byte [ev + EV_KIND]
    cmp eax, MOUSE_EV_WHEEL
    jne .notwheel
    movsx eax, byte [ev + EV_WHEEL]
    add [sel], eax
    jmp .clamp
.notwheel:
    cmp eax, MOUSE_EV_BUTTON
    jne .loop
    test byte [ev + EV_CHANGED], MOUSE_BTN_LEFT
    jz .loop
    test byte [ev + EV_BUTTONS], MOUSE_BTN_LEFT
    jz .loop
    mov eax, [ev + EV_TAG]
    test eax, eax
    jz .loop
    dec eax
    cmp eax, [sel]
    jne .select
    mov [chosen], eax
.select:
    mov [sel], eax
    mov qword [lastev], s_mouse
    call redraw
    jmp .loop

.quit:
    mov eax, SYS_WIN_CLOSE
    mov rdi, r12
    int 0x80
.fail:
    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80
    jmp $

redraw:
    mov eax, SYS_WIN_SIZE
    mov rdi, r12
    mov rsi, sz
    int 0x80

    mov dword [pt + PUT_ROW], 0
    mov dword [pt + PUT_COL], 0
    mov eax, [sz + SZ_COLS]
    mov [pt + PUT_LEN], eax
    mov eax, [sz + SZ_ROWS]
    mov [pt + PUT_HEIGHT], eax
    mov dword [pt + PUT_FG], GREY
    mov dword [pt + PUT_BG], 0
    mov dword [pt + PUT_STYLE], 0
    mov dword [pt + PUT_FLAGS], WIN_PUT_FILL
    call putcall

    mov edi, 0
    mov esi, 1
    mov rdx, s_title
    mov ecx, s_title_len
    mov r8d, YELLOW
    mov r9d, 0
    mov r10d, STYLE_BOLD
    call put

    xor ebx, ebx
.item:
    lea edi, [rbx + LISTROW]
    mov esi, LISTCOL
    mov eax, ebx
    shl eax, 4
    lea rdx, [items + rax]
    mov ecx, ITEMLEN
    mov r8d, GREY
    xor r9d, r9d
    xor r10d, r10d
    cmp ebx, [sel]
    jne .plain
    mov r8d, CYAN
    mov r10d, STYLE_REVERSE
.plain:
    call put
    inc ebx
    cmp ebx, NITEMS
    jb .item

    mov edi, LISTROW + NITEMS + 1
    mov esi, LISTCOL
    mov rdx, s_chosen
    mov ecx, s_chosen_len
    mov r8d, GREY
    xor r9d, r9d
    xor r10d, r10d
    call put
    mov eax, [chosen]
    test eax, eax
    js .nochoice
    shl eax, 4
    lea rdx, [items + rax]
    mov edi, LISTROW + NITEMS + 1
    mov esi, LISTCOL + s_chosen_len
    mov ecx, ITEMLEN
    mov r8d, 0x55FF55
    xor r9d, r9d
    mov r10d, STYLE_BOLD
    call put
.nochoice:
    mov edi, LISTROW + NITEMS + 2
    mov esi, LISTCOL
    mov rdx, s_last
    mov ecx, s_last_len
    mov r8d, 0x555555
    xor r9d, r9d
    xor r10d, r10d
    call put
    mov rdx, [lastev]
    mov edi, LISTROW + NITEMS + 2
    mov esi, LISTCOL + s_last_len
    mov ecx, 6
    mov r8d, 0x555555
    xor r9d, r9d
    xor r10d, r10d
    call put

    mov eax, SYS_WIN_FLUSH
    mov rdi, r12
    int 0x80
    ret

put:
    mov [pt + PUT_ROW], edi
    mov [pt + PUT_COL], esi
    mov [pt + PUT_FG], r8d
    mov [pt + PUT_BG], r9d
    mov [pt + PUT_STYLE], r10d
    mov dword [pt + PUT_FLAGS], WIN_PUT_TEXT
    mov [pt + PUT_LEN], ecx
    mov [pt + PUT_TEXT], rdx
putcall:
    mov eax, SYS_WIN_PUT
    mov rdi, r12
    mov rsi, pt
    int 0x80
    ret

title:      db "winlist", 0
s_title:    db "winlist: arrows / wheel / click, Enter chooses, q quits"
s_title_len equ $ - s_title
s_chosen:   db "chosen: "
s_chosen_len equ $ - s_chosen
s_last:     db "last event: "
s_last_len  equ $ - s_last
s_key:      db "key   "
s_mouse:    db "mouse "
s_other:    db "other "

%macro ITEM 1
%%s: db %1
     times ITEMLEN - ($ - %%s) db ' '
%endmacro
items:
    ITEM "Alpha"
    ITEM "Bravo"
    ITEM "Charlie"
    ITEM "Delta"
    ITEM "Echo"
    ITEM "Foxtrot"

sel:        dd 0
chosen:     dd -1
lastev:     dq s_other
pt:         times PUT_SIZE db 0
tg:         times TAG_SIZE db 0
sz:         times 28 db 0
ev:         times EV_SIZE db 0
