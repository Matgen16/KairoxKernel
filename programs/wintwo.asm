BITS 64
org 0x10000000
%include "win.inc"

ST_HANDLE equ 0
ST_FOCUS  equ 8
ST_KEY    equ 9
ST_NAME   equ 16
ST_SIZE   equ 32

_start:
    mov rdi, nameA
    call open_window
    mov [winA + ST_HANDLE], rax
    mov rdi, nameB
    call open_window
    mov [winB + ST_HANDLE], rax
    cmp qword [winA + ST_HANDLE], 0
    jle .exit
    cmp qword [winB + ST_HANDLE], 0
    jle .exit
    call redraw_all

.loop:
    mov eax, SYS_EVENT_WAIT
    mov rdi, ev
    int 0x80
    cmp rax, 1
    jne .exit
    mov eax, [ev + EV_WIN]
    lea r14, [winA]
    cmp rax, [r14 + ST_HANDLE]
    je .have
    lea r14, [winB]
    cmp rax, [r14 + ST_HANDLE]
    jne .loop
.have:
    mov eax, [ev + EV_TYPE]
    cmp eax, WIN_EV_FOCUS
    je .focus
    cmp eax, WIN_EV_CLOSE
    je .close
    cmp eax, WIN_EV_KEY
    jne .redraw
    cmp byte [ev + EV_PRESSED], 0
    je .loop
    mov al, [ev + EV_TEXT]
    test al, al
    jz .loop
    cmp al, 'q'
    je .exit
    mov [r14 + ST_KEY], al
    jmp .redraw
.focus:
    mov eax, [ev + EV_X]
    mov [r14 + ST_FOCUS], al
    jmp .redraw
.close:
    mov eax, SYS_WIN_CLOSE
    mov rdi, [r14 + ST_HANDLE]
    int 0x80
    mov qword [r14 + ST_HANDLE], 0
.redraw:
    call redraw_all
    jmp .loop
.exit:
    mov eax, SYS_WIN_CLOSE
    mov rdi, [winA + ST_HANDLE]
    int 0x80
    mov eax, SYS_WIN_CLOSE
    mov rdi, [winB + ST_HANDLE]
    int 0x80
    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80
    jmp $

open_window:
    mov eax, SYS_WIN_CREATE
    xor esi, esi
    int 0x80
    ret

redraw_all:
    lea r14, [winA]
    call redraw_one
    lea r14, [winB]
    call redraw_one
    ret

redraw_one:
    mov r15, [r14 + ST_HANDLE]
    test r15, r15
    jz .done
    mov eax, SYS_WIN_SIZE
    mov rdi, r15
    mov rsi, sz
    int 0x80

    mov dword [pt + PUT_ROW], 0
    mov dword [pt + PUT_COL], 0
    mov eax, [sz + SZ_COLS]
    mov [pt + PUT_LEN], eax
    mov eax, [sz + SZ_ROWS]
    mov [pt + PUT_HEIGHT], eax
    mov dword [pt + PUT_FG], 0xAAAAAA
    mov dword [pt + PUT_BG], 0
    mov dword [pt + PUT_STYLE], 0
    mov dword [pt + PUT_FLAGS], WIN_PUT_FILL
    call putcall

    mov edi, 1
    mov rdx, [r14 + ST_NAME]
    mov ecx, 8
    mov r8d, 0xFFFF55
    mov r10d, STYLE_BOLD
    call put
    mov edi, 3
    mov rdx, s_nofocus
    mov ecx, 11
    xor r10d, r10d
    mov r8d, 0xAAAAAA
    cmp byte [r14 + ST_FOCUS], 0
    je .f
    mov rdx, s_focus
    mov r8d, 0x55FFFF
    mov r10d, STYLE_REVERSE
.f: call put
    mov edi, 5
    mov rdx, s_key
    mov ecx, 10
    mov r8d, 0xAAAAAA
    xor r10d, r10d
    call put
    lea rdx, [r14 + ST_KEY]
    mov edi, 5
    mov esi, 12
    mov ecx, 1
    mov r8d, 0x55FF55
    mov r10d, STYLE_BOLD
    call put0

    mov eax, SYS_WIN_FLUSH
    mov rdi, r15
    int 0x80
.done:
    ret

put:
    mov esi, 2
put0:
    mov [pt + PUT_ROW], edi
    mov [pt + PUT_COL], esi
    mov [pt + PUT_FG], r8d
    mov dword [pt + PUT_BG], 0
    mov [pt + PUT_STYLE], r10d
    mov dword [pt + PUT_FLAGS], WIN_PUT_TEXT
    mov [pt + PUT_LEN], ecx
    mov [pt + PUT_TEXT], rdx
putcall:
    mov eax, SYS_WIN_PUT
    mov rdi, r15
    mov rsi, pt
    int 0x80
    ret

nameA:      db "window A", 0
nameB:      db "window B", 0
s_focus:    db "has focus  "
s_nofocus:  db "no focus   "
s_key:      db "last key:  "

winA:        dq 0, 0, nameA, 0
winB:        dq 0, 0, nameB, 0
pt:         times PUT_SIZE db 0
sz:         times 28 db 0
ev:         times EV_SIZE db 0
