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

N        equ 16
NX       equ N+2
NY       equ N+2
NCELLS   equ NX*NY
MAXP     equ 700
SUBSTEPS equ 3
PITERS   equ 50
HASHX    equ 27
HASHY    equ 27
HASHN    equ HASHX*HASHY
SETTLE   equ 150
BUB_MIN  equ 45

KQ_SIZE     equ 32
IDLE_FRAMES equ 600
REPICK      equ 240
NAPS        equ 2
NAP_MS      equ 4

FLUID equ 0
AIR   equ 1
SOLID equ 2

COLS   equ 80
FROWS  equ 24
FCELLS equ COLS*FROWS

CLS_WALL equ 1
CLS_CELL equ 2
CLS_PART equ 3
CLS_FOAM equ 4
CLS_MARK equ 5
CLS_BUB  equ 6

%macro CLAMPR 3
    cmp %1, %2
    jge %%a
    mov %1, %2
%%a:
    cmp %1, %3
    jle %%b
    mov %1, %3
%%b:
%endmacro

%macro SETOFF 2
    mov eax, [%1]
    mov [st_dx], eax
    mov eax, [%2]
    mov [st_dy], eax
%endmacro

start:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, intro
    mov edx, intro_len
    int 0x80

    mov eax, SYS_READ
    mov edi, SYS_FD_STDIN
    mov rsi, keybuf
    mov edx, 1
    int 0x80

    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_clear
    mov edx, ansi_clear_len
    int 0x80

    call build

.frame:
    call poll_keys
.key:
    cmp dword [kq_n], 0
    je  .keys_done
    mov eax, [kq_head]
    movzx ecx, byte [kq + rax]
    inc eax
    and eax, KQ_SIZE-1
    mov [kq_head], eax
    dec dword [kq_n]
    mov eax, ecx

    mov dword [idle], 0
    movzx edx, byte [spin]
    mov byte [spin], 0
    or  al, 0x20
    cmp al, 'x'
    je  .quit
    cmp al, 'j'
    jne .nj
    xor edx, 1
    mov [spin], dl
    jmp .key_next
.nj:
    cmp al, 'a'
    je  .k_a
    cmp al, 'd'
    je  .k_d
    cmp al, 'q'
    je  .k_q
    cmp al, 'e'
    je  .k_e
    cmp al, 'l'
    je  .k_l
    cmp al, 'v'
    je  .k_v
    cmp al, 'b'
    je  .k_b
    cmp al, 'p'
    je  .k_p
    cmp al, 'c'
    je  .k_c
    jmp .key_next
.k_a:
    movss xmm0, [target]
    subss xmm0, [c_turn15]
    movss [target], xmm0
    jmp .key_next
.k_d:
    movss xmm0, [target]
    addss xmm0, [c_turn15]
    movss [target], xmm0
    jmp .key_next
.k_q:
    movss xmm0, [target]
    subss xmm0, [c_turn45]
    movss [target], xmm0
    jmp .key_next
.k_e:
    movss xmm0, [target]
    addss xmm0, [c_turn45]
    movss [target], xmm0
    jmp .key_next
.k_l:
    movss xmm0, [theta]
    mulss xmm0, [c_invtau]
    cvtss2si eax, xmm0
    cvtsi2ss xmm0, eax
    mulss xmm0, [c_tau]
    movss [target], xmm0
    jmp .key_next
.k_v:
    movss xmm0, [f_visc]
    subss xmm0, [c_viscstep]
    maxss xmm0, [c_zero]
    movss [f_visc], xmm0
    jmp .key_next
.k_b:
    movss xmm0, [f_visc]
    addss xmm0, [c_viscstep]
    minss xmm0, [c_one]
    movss [f_visc], xmm0
    jmp .key_next
.k_c:
    xor byte [carb], 1
    jmp .key_next
.k_p:
    xor byte [showp], 1
.key_next:
    jmp .key
.keys_done:

    cmp byte [spin], 0
    je  .nospin
    movss xmm0, [target]
    addss xmm0, [c_spin]
    movss [target], xmm0
    jmp .autodone
.nospin:
    inc dword [idle]
    cmp dword [idle], IDLE_FRAMES
    jb  .autodone
    mov dword [idle], IDLE_FRAMES-REPICK
    call rand
    and eax, 0xFFFF
    cvtsi2ss xmm0, eax
    mulss xmm0, [c_rndk]
    subss xmm0, [c_pi]
    addss xmm0, [target]
    movss [target], xmm0
.autodone:

    movss xmm0, [target]
    subss xmm0, [theta]
    movss xmm1, [c_zero]
    subss xmm1, xmm0
    maxss xmm1, xmm0
    ucomiss xmm1, [c_eps]
    jae .ease
    mov eax, [target]
    mov [theta], eax
    jmp .eased
.ease:
    mulss xmm0, [c_animk]
    addss xmm0, [theta]
    movss [theta], xmm0
.eased:

    call calc_grav
    call simulate
    call render
    call draw_status

    mov dword [keycnt], NAPS
.nap:
    mov eax, SYS_SLEEP
    mov edi, NAP_MS
    int 0x80
    call poll_keys
    dec dword [keycnt]
    jnz .nap
    jmp .frame

.quit:
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, ansi_reset_and_home
    mov edx, ansi_reset_and_home_len
    int 0x80
    mov eax, SYS_EXIT
    xor edi, edi
    int 0x80

poll_keys:
    push rax
    push rcx
    push rdx
    push rsi
    push rdi
    push r8
    push r9
    push r10
    push r11
.p:
    cmp dword [kq_n], KQ_SIZE
    jae .pd
    mov eax, SYS_READ_NB
    mov edi, SYS_FD_STDIN
    mov rsi, keybuf
    mov edx, 1
    int 0x80
    cmp eax, 1
    jne .pd
    mov cl, [keybuf]
    test cl, cl
    jz  .pd
    mov eax, [kq_tail]
    mov [kq + rax], cl
    inc eax
    and eax, KQ_SIZE-1
    mov [kq_tail], eax
    inc dword [kq_n]
    jmp .p
.pd:
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rax
    ret

calc_grav:
    fld dword [theta]
    fsincos
    fstp dword [f_cos]
    fstp dword [f_sin]
    movss xmm0, [f_sin]
    mulss xmm0, [f_gravk]
    movss [f_gx], xmm0
    movss xmm0, [f_cos]
    mulss xmm0, [f_gravk]
    movss [f_gy], xmm0
    ret

build:

    movsd xmm0, [d_two]
    movsd xmm1, [d_sqrt3]
    mulsd xmm1, [d_res]
    divsd xmm0, xmm1
    sqrtsd xmm0, xmm0
    movsd [d_dxp], xmm0
    mulsd xmm0, [d_half]
    movsd [d_R], xmm0
    movsd xmm1, xmm0
    addsd xmm1, xmm1
    cvtsd2ss xmm2, xmm1
    movss [f_minDist], xmm2
    mulsd xmm1, xmm1
    cvtsd2ss xmm2, xmm1
    movss [f_minDist2], xmm2
    movsd xmm1, [d_pinvk]
    mulsd xmm1, xmm0
    movsd xmm2, [d_one]
    divsd xmm2, xmm1
    cvtsd2ss xmm2, xmm2
    movss [f_pinv], xmm2
    movsd xmm1, [d_one]
    addsd xmm1, xmm0
    cvtsd2ss xmm2, xmm1
    movss [f_minX], xmm2
    movsd xmm1, [d_17]
    subsd xmm1, xmm0
    cvtsd2ss xmm2, xmm1
    movss [f_maxX], xmm2

    xor ebx, ebx
.si:
    xor ebp, ebp
.sj:
    mov dword [c_scratch1], 0x3F800000
    test ebx, ebx
    jz .wall
    cmp ebx, NX-1
    je .wall
    test ebp, ebp
    jz .wall
    cmp ebp, NY-1
    je .wall
    jmp .setsolid
.wall:
    mov dword [c_scratch1], 0
.setsolid:
    mov eax, ebx
    imul eax, eax, NY
    add eax, ebp
    mov ecx, [c_scratch1]
    mov [solid + rax*4], ecx
    inc ebp
    cmp ebp, NY
    jl .sj
    inc ebx
    cmp ebx, NX
    jl .si

    call fill_particles
    call transfer_to_grid
    call update_density

    call calc_grav
    mov dword [settle_i], 0
.settle:
    call simulate
    inc dword [settle_i]
    cmp dword [settle_i], SETTLE
    jl .settle
    ret

fill_particles:
    movsd xmm0, [d_dxp]
    movsd xmm1, [d_sqrt3h]
    mulsd xmm1, xmm0
    movsd xmm2, [d_R]
    movsd xmm3, [d_17]
    subsd xmm3, xmm2
    movsd xmm4, [d_17]
    subsd xmm4, xmm2
    mov dword [numP], 0
    xor ebx, ebx
.row:
    cvtsi2sd xmm5, ebx
    mulsd xmm5, xmm1
    movsd xmm6, xmm3
    subsd xmm6, xmm5
    ucomisd xmm6, [d_top]
    jb .done
    movsd xmm7, [d_one]
    addsd xmm7, xmm2
    test ebx, 1
    jz .noff
    addsd xmm7, xmm2
.noff:
.xl:
    ucomisd xmm7, xmm4
    ja .nextrow
    mov eax, [numP]
    cmp eax, MAXP
    jge .done
    cvtsd2ss xmm5, xmm7
    movss [pos + rax*8], xmm5
    cvtsd2ss xmm5, xmm6
    movss [pos + rax*8 + 4], xmm5
    mov dword [vel + rax*8], 0
    mov dword [vel + rax*8 + 4], 0
    inc eax
    mov [numP], eax
    addsd xmm7, xmm0
    jmp .xl
.nextrow:
    inc ebx
    jmp .row
.done:
    ret

simulate:
    movss xmm0, [f_visc]
    movss xmm1, xmm0
    mulss xmm1, [c_k45]
    movss xmm2, [c_p9]
    subss xmm2, xmm1
    movss [f_flip], xmm2
    movss xmm1, xmm0
    mulss xmm1, xmm0
    mulss xmm1, [c_nuk]
    mulss xmm1, [f_sdt]
    movss [f_alpha], xmm1
    call nucleate
    call nucleate
    mov dword [sub_i], 0
.sub:
    call integrate
    call push_apart
    call collide
    call transfer_to_grid
    call update_density
    call solve
    call transfer_from_grid
    call poll_keys
    inc dword [sub_i]
    cmp dword [sub_i], SUBSTEPS
    jl .sub
    ret

rand:
    mov eax, [rng]
    mov edx, eax
    shl edx, 13
    xor eax, edx
    mov edx, eax
    shr edx, 17
    xor eax, edx
    mov edx, eax
    shl edx, 5
    xor eax, edx
    mov [rng], eax
    ret

nucleate:
    cmp byte [carb], 0
    je  .done
    mov ecx, [numP]
    test ecx, ecx
    jz  .done
    call rand
    xor edx, edx
    div ecx
    mov ebx, edx
    cmp dword [bub + rbx*4], 0
    jne .done
    call rand
    and eax, 63
    add eax, BUB_MIN
    mov [bub + rbx*4], eax
.done:
    ret

integrate:
    movss xmm6, [f_sdt]
    movss xmm4, [f_gx]
    mulss xmm4, xmm6
    movss xmm5, [f_gy]
    mulss xmm5, xmm6
    movss xmm7, [f_vmax2]
    xor ebx, ebx
.l:
    cmp ebx, [numP]
    jge .done
    movss xmm0, [vel + rbx*8]
    addss xmm0, xmm4
    movss xmm1, [vel + rbx*8 + 4]
    addss xmm1, xmm5
    mov eax, [bub + rbx*4]
    test eax, eax
    jz  .nobub
    dec eax
    mov [bub + rbx*4], eax
    jz  .nobub

    movss xmm2, [pos + rbx*8]
    subss xmm2, [f_sin]
    cvttss2si eax, xmm2
    CLAMPR eax, 0, NX-1
    movss xmm3, [pos + rbx*8 + 4]
    subss xmm3, [f_cos]
    cvttss2si ecx, xmm3
    CLAMPR ecx, 0, NY-1
    imul eax, eax, NY
    add eax, ecx
    cmp dword [cellType + rax*4], AIR
    jne .lift
    mov dword [bub + rbx*4], 0
    jmp .nobub
.lift:
    movss xmm2, xmm4
    mulss xmm2, [c_lift]
    subss xmm0, xmm2
    movss xmm3, xmm5
    mulss xmm3, [c_lift]
    subss xmm1, xmm3
.nobub:
    movss xmm2, xmm0
    mulss xmm2, xmm0
    movss xmm3, xmm1
    mulss xmm3, xmm1
    addss xmm2, xmm3
    ucomiss xmm2, xmm7
    jbe .ok
    sqrtss xmm2, xmm2
    movss xmm3, [f_vmax]
    divss xmm3, xmm2
    mulss xmm0, xmm3
    mulss xmm1, xmm3
.ok:
    movss [vel + rbx*8], xmm0
    movss [vel + rbx*8 + 4], xmm1
    mulss xmm0, xmm6
    addss xmm0, [pos + rbx*8]
    movss [pos + rbx*8], xmm0
    mulss xmm1, xmm6
    addss xmm1, [pos + rbx*8 + 4]
    movss [pos + rbx*8 + 4], xmm1
    inc ebx
    jmp .l
.done:
    ret

cellof:
    movss xmm0, [pos + rbx*8]
    mulss xmm0, [f_pinv]
    cvttss2si eax, xmm0
    CLAMPR eax, 0, HASHX-1
    movss xmm0, [pos + rbx*8 + 4]
    mulss xmm0, [f_pinv]
    cvttss2si ecx, xmm0
    CLAMPR ecx, 0, HASHY-1
    imul eax, eax, HASHY
    add eax, ecx
    ret

push_apart:
    lea rdi, [numCell]
    mov ecx, HASHN
    xor eax, eax
    rep stosd
    xor ebx, ebx
.c1:
    cmp ebx, [numP]
    jge .c1d
    call cellof
    inc dword [numCell + rax*4]
    inc ebx
    jmp .c1
.c1d:
    xor eax, eax
    xor ebx, ebx
.cum:
    add eax, [numCell + rbx*4]
    mov [firstCell + rbx*4], eax
    inc ebx
    cmp ebx, HASHN
    jl .cum
    mov [firstCell + HASHN*4], eax
    xor ebx, ebx
.fill:
    cmp ebx, [numP]
    jge .filld
    call cellof
    dec dword [firstCell + rax*4]
    mov ecx, [firstCell + rax*4]
    mov [ids + rcx*4], ebx
    inc ebx
    jmp .fill
.filld:
    mov dword [pa_it], 2
.iter:
    xor ebx, ebx
.pl:
    cmp ebx, [numP]
    jge .pld
    movss xmm0, [pos + rbx*8]
    movss xmm1, [pos + rbx*8 + 4]
    movss xmm2, xmm0
    mulss xmm2, [f_pinv]
    cvttss2si eax, xmm2
    movss xmm2, xmm1
    mulss xmm2, [f_pinv]
    cvttss2si ecx, xmm2
    lea r15d, [rax - 1]
    test r15d, r15d
    jns .x0ok
    xor r15d, r15d
.x0ok:
    lea r12d, [rax + 1]
    cmp r12d, HASHX-1
    jle .x1ok
    mov r12d, HASHX-1
.x1ok:
    lea r13d, [rcx - 1]
    test r13d, r13d
    jns .y0ok
    xor r13d, r13d
.y0ok:
    lea r14d, [rcx + 1]
    cmp r14d, HASHY-1
    jle .y1ok
    mov r14d, HASHY-1
.y1ok:
.a_loop:
    mov ebp, r13d
.b_loop:
    imul eax, r15d, HASHY
    add eax, ebp
    mov esi, [firstCell + rax*4]
    mov edi, [firstCell + rax*4 + 4]
.k_loop:
    cmp esi, edi
    jge .k_done
    mov eax, [ids + rsi*4]
    inc esi
    cmp eax, ebx
    je .k_loop
    movss xmm2, [pos + rax*8]
    movss xmm3, [pos + rax*8 + 4]
    subss xmm2, xmm0
    subss xmm3, xmm1
    movss xmm4, xmm2
    mulss xmm4, xmm2
    movss xmm5, xmm3
    mulss xmm5, xmm3
    addss xmm4, xmm5
    ucomiss xmm4, [f_minDist2]
    ja  .k_loop
    ucomiss xmm4, [c_zero]
    je  .k_loop
    sqrtss xmm4, xmm4
    movss xmm5, [f_minDist]
    subss xmm5, xmm4
    mulss xmm5, [c_half]
    divss xmm5, xmm4
    mulss xmm2, xmm5
    mulss xmm3, xmm5
    movss xmm4, [pos + rbx*8]
    subss xmm4, xmm2
    movss [pos + rbx*8], xmm4
    movss xmm4, [pos + rbx*8 + 4]
    subss xmm4, xmm3
    movss [pos + rbx*8 + 4], xmm4
    movss xmm4, [pos + rax*8]
    addss xmm4, xmm2
    movss [pos + rax*8], xmm4
    movss xmm4, [pos + rax*8 + 4]
    addss xmm4, xmm3
    movss [pos + rax*8 + 4], xmm4
    movss xmm0, [pos + rbx*8]
    movss xmm1, [pos + rbx*8 + 4]
    jmp .k_loop
.k_done:
    inc ebp
    cmp ebp, r14d
    jle .b_loop
    inc r15d
    cmp r15d, r12d
    jle .a_loop
    inc ebx
    jmp .pl
.pld:
    dec dword [pa_it]
    jnz .iter
    ret

collide:
    movss xmm4, [f_minX]
    movss xmm5, [f_maxX]
    xor ebx, ebx
.l:
    cmp ebx, [numP]
    jge .done
    movss xmm0, [pos + rbx*8]
    movss xmm1, [pos + rbx*8 + 4]
    ucomiss xmm4, xmm0
    jbe .x1
    movss xmm0, xmm4
    mov dword [vel + rbx*8], 0
.x1:
    ucomiss xmm0, xmm5
    jbe .y0
    movss xmm0, xmm5
    mov dword [vel + rbx*8], 0
.y0:
    ucomiss xmm4, xmm1
    jbe .y1
    movss xmm1, xmm4
    mov dword [vel + rbx*8 + 4], 0
.y1:
    ucomiss xmm1, xmm5
    jbe .st
    movss xmm1, xmm5
    mov dword [vel + rbx*8 + 4], 0
.st:
    movss [pos + rbx*8], xmm0
    movss [pos + rbx*8 + 4], xmm1
    inc ebx
    jmp .l
.done:
    ret

stencil:
    movss xmm4, [pos + rsi*8]
    movss xmm5, [pos + rsi*8 + 4]
    maxss xmm4, [c_one]
    minss xmm4, [c_nxm1]
    maxss xmm5, [c_one]
    minss xmm5, [c_nym1]
    subss xmm4, [st_dx]
    subss xmm5, [st_dy]
    cvttss2si eax, xmm4
    cmp eax, NX-2
    jle .a1
    mov eax, NX-2
.a1:
    cvttss2si ecx, xmm5
    cmp ecx, NY-2
    jle .a2
    mov ecx, NY-2
.a2:
    cvtsi2ss xmm0, eax
    subss xmm4, xmm0
    cvtsi2ss xmm0, ecx
    subss xmm5, xmm0
    lea edx, [rax + 1]
    cmp edx, NX-2
    jle .a3
    mov edx, NX-2
.a3:
    lea r12d, [rcx + 1]
    cmp r12d, NY-2
    jle .a4
    mov r12d, NY-2
.a4:
    movss xmm6, [c_one]
    subss xmm6, xmm4
    movss xmm7, [c_one]
    subss xmm7, xmm5
    movss xmm0, xmm6
    mulss xmm0, xmm7
    movss xmm1, xmm4
    mulss xmm1, xmm7
    movss xmm2, xmm4
    mulss xmm2, xmm5
    movss xmm3, xmm6
    mulss xmm3, xmm5
    imul eax, eax, NY
    imul edx, edx, NY
    lea r8d,  [rax + rcx]
    lea r9d,  [rdx + rcx]
    lea r10d, [rdx + r12]
    lea r11d, [rax + r12]
    ret

fv:
    mov edx, [cellType + rax*4]
    mov eax, [cellType + rcx*4]
    cmp edx, SOLID
    jne .a_ns
    cmp eax, SOLID
    jne .zero
    jmp .both
.a_ns:
    cmp eax, SOLID
    je  .zero
.both:
    cmp edx, AIR
    jne .one
    cmp eax, AIR
    jne .one
.zero:
    xor eax, eax
    ret
.one:
    mov eax, 1
    ret

%macro ACC 4
    movss xmm5, xmm4
    mulss xmm5, %4
    addss xmm5, [%1 + %3*4]
    movss [%1 + %3*4], xmm5
    movss xmm5, [%2 + %3*4]
    addss xmm5, %4
    movss [%2 + %3*4], xmm5
%endmacro

%macro TG 5
    SETOFF %4, %5
    xor ebx, ebx
%%l:
    cmp ebx, [numP]
    jge %%e
    mov esi, ebx
    call stencil
    movss xmm4, [vel + rbx*8 + %3*4]
    ACC %1, %2, r8,  xmm0
    ACC %1, %2, r9,  xmm1
    ACC %1, %2, r10, xmm2
    ACC %1, %2, r11, xmm3
    inc ebx
    jmp %%l
%%e:
    xor ebx, ebx
%%n:
    movss xmm0, [%2 + rbx*4]
    ucomiss xmm0, [c_zero]
    jbe %%s
    movss xmm1, [%1 + rbx*4]
    divss xmm1, xmm0
    movss [%1 + rbx*4], xmm1
%%s:
    inc ebx
    cmp ebx, NCELLS
    jl %%n
%endmacro

transfer_to_grid:
    lea rsi, [u]
    lea rdi, [prevU]
    mov ecx, NCELLS
    rep movsd
    lea rsi, [v]
    lea rdi, [prevV]
    mov ecx, NCELLS
    rep movsd
    xor eax, eax
    lea rdi, [du]
    mov ecx, NCELLS
    rep stosd
    lea rdi, [dv]
    mov ecx, NCELLS
    rep stosd
    lea rdi, [u]
    mov ecx, NCELLS
    rep stosd
    lea rdi, [v]
    mov ecx, NCELLS
    rep stosd

    xor ebx, ebx
.ct:
    cmp dword [solid + rbx*4], 0
    mov eax, AIR
    jne .ct1
    mov eax, SOLID
.ct1:
    mov [cellType + rbx*4], eax
    inc ebx
    cmp ebx, NCELLS
    jl .ct

    xor ebx, ebx
.mark:
    cmp ebx, [numP]
    jge .markd
    cvttss2si eax, [pos + rbx*8]
    CLAMPR eax, 0, NX-1
    cvttss2si ecx, [pos + rbx*8 + 4]
    CLAMPR ecx, 0, NY-1
    imul eax, eax, NY
    add eax, ecx
    cmp dword [cellType + rax*4], AIR
    jne .mk1
    mov dword [cellType + rax*4], FLUID
.mk1:
    inc ebx
    jmp .mark
.markd:

    TG u, du, 0, c_zero, c_half
    TG v, dv, 1, c_half, c_zero

    xor ebx, ebx
.i:
    xor ebp, ebp
.j:
    mov eax, ebx
    imul eax, eax, NY
    add eax, ebp
    cmp dword [cellType + rax*4], SOLID
    je  .ru
    test ebx, ebx
    jz  .nu
    mov ecx, eax
    sub ecx, NY
    cmp dword [cellType + rcx*4], SOLID
    jne .nu
.ru:
    mov ecx, [prevU + rax*4]
    mov [u + rax*4], ecx
.nu:
    cmp dword [cellType + rax*4], SOLID
    je  .rv
    test ebp, ebp
    jz  .nv
    cmp dword [cellType + rax*4 - 4], SOLID
    jne .nv
.rv:
    mov ecx, [prevV + rax*4]
    mov [v + rax*4], ecx
.nv:
    inc ebp
    cmp ebp, NY
    jl .j
    inc ebx
    cmp ebx, NX
    jl .i
    call mirror_walls
    ret

%macro FG 6
    SETOFF %5, %6
    xor ebx, ebx
%%l:
    cmp ebx, [numP]
    jge %%e
    mov esi, ebx
    call stencil
    mov eax, r8d
    mov ecx, r8d
    sub ecx, %4
    call fv
    cvtsi2ss xmm4, eax
    mov eax, r9d
    mov ecx, r9d
    sub ecx, %4
    call fv
    cvtsi2ss xmm5, eax
    mov eax, r10d
    mov ecx, r10d
    sub ecx, %4
    call fv
    cvtsi2ss xmm6, eax
    mov eax, r11d
    mov ecx, r11d
    sub ecx, %4
    call fv
    cvtsi2ss xmm7, eax
    mulss xmm0, xmm4
    mulss xmm1, xmm5
    mulss xmm2, xmm6
    mulss xmm3, xmm7
    movss xmm4, xmm0
    addss xmm4, xmm1
    addss xmm4, xmm2
    addss xmm4, xmm3
    ucomiss xmm4, [c_zero]
    jbe %%skip
    movss xmm5, xmm0
    mulss xmm5, [%1 + r8*4]
    movss xmm6, xmm1
    mulss xmm6, [%1 + r9*4]
    addss xmm5, xmm6
    movss xmm6, xmm2
    mulss xmm6, [%1 + r10*4]
    addss xmm5, xmm6
    movss xmm6, xmm3
    mulss xmm6, [%1 + r11*4]
    addss xmm5, xmm6
    divss xmm5, xmm4
    movss xmm6, [%1 + r8*4]
    subss xmm6, [%2 + r8*4]
    mulss xmm6, xmm0
    movss xmm7, [%1 + r9*4]
    subss xmm7, [%2 + r9*4]
    mulss xmm7, xmm1
    addss xmm6, xmm7
    movss xmm7, [%1 + r10*4]
    subss xmm7, [%2 + r10*4]
    mulss xmm7, xmm2
    addss xmm6, xmm7
    movss xmm7, [%1 + r11*4]
    subss xmm7, [%2 + r11*4]
    mulss xmm7, xmm3
    addss xmm6, xmm7
    divss xmm6, xmm4
    addss xmm6, [vel + rbx*8 + %3*4]
    mulss xmm6, [f_flip]
    movss xmm7, [c_one]
    subss xmm7, [f_flip]
    mulss xmm5, xmm7
    addss xmm5, xmm6
    movss [vel + rbx*8 + %3*4], xmm5
%%skip:
    inc ebx
    jmp %%l
%%e:
%endmacro

transfer_from_grid:
    FG u, prevU, 0, NY, c_zero, c_half
    FG v, prevV, 1, 1,  c_half, c_zero
    ret

%macro DADD 4
    movss %4, %2
    mulss %4, %3
    addss %4, [dens + %1*4]
    movss [dens + %1*4], %4
%endmacro

update_density:
    lea rdi, [dens]
    mov ecx, NCELLS
    xor eax, eax
    rep stosd
    xor ebx, ebx
.l:
    cmp ebx, [numP]
    jge .done
    movss xmm0, [pos + rbx*8]
    movss xmm1, [pos + rbx*8 + 4]
    maxss xmm0, [c_one]
    minss xmm0, [c_nxm1]
    maxss xmm1, [c_one]
    minss xmm1, [c_nym1]
    subss xmm0, [c_half]
    subss xmm1, [c_half]
    cvttss2si eax, xmm0
    cvttss2si ecx, xmm1
    cvtsi2ss xmm2, eax
    subss xmm0, xmm2
    cvtsi2ss xmm2, ecx
    subss xmm1, xmm2
    lea edx, [rax + 1]
    CLAMPR edx, 1, NX-2
    lea r12d, [rcx + 1]
    CLAMPR r12d, 1, NY-2
    CLAMPR eax, 1, NX-2
    CLAMPR ecx, 1, NY-2
    movss xmm2, [c_one]
    subss xmm2, xmm0
    movss xmm3, [c_one]
    subss xmm3, xmm1
    imul eax, eax, NY
    imul edx, edx, NY
    lea r8d,  [rax + rcx]
    lea r9d,  [rdx + rcx]
    lea r10d, [rdx + r12]
    lea r11d, [rax + r12]
    DADD r8,  xmm2, xmm3, xmm4
    DADD r9,  xmm0, xmm3, xmm4
    DADD r10, xmm0, xmm1, xmm4
    DADD r11, xmm2, xmm1, xmm4
    inc ebx
    jmp .l
.done:
    ret

mirror_walls:
    xor ebx, ebx
.a:
    mov eax, [v + rbx*4 + NY*4]
    mov [v + rbx*4], eax
    mov eax, [v + rbx*4 + (NX-2)*NY*4]
    mov [v + rbx*4 + (NX-1)*NY*4], eax
    inc ebx
    cmp ebx, NY
    jl .a
    xor ebx, ebx
.b:
    imul ecx, ebx, NY
    mov eax, [u + rcx*4 + 4]
    mov [u + rcx*4], eax
    mov eax, [u + rcx*4 + (NY-2)*4]
    mov [u + rcx*4 + (NY-1)*4], eax
    inc ebx
    cmp ebx, NX
    jl .b
    ret

%macro MASKLOOP 4
    mov ebx, 1
%%i:
    mov ebp, 1
%%j:
    mov r8d, ebx
    imul r8d, r8d, NY
    add r8d, ebp
    mov eax, r8d
    sub eax, %2
    mov ecx, [cellType + rax*4]
    mov edx, [cellType + r8*4]
    xor esi, esi
    cmp ecx, SOLID
    je  %%two
    cmp edx, SOLID
    je  %%two
    cmp ecx, FLUID
    je  %%one
    cmp edx, FLUID
    jne %%set
%%one:
    mov esi, 1
    jmp %%set
%%two:
    mov esi, 2
%%set:
    mov [%1 + r8], sil
    inc ebp
    cmp ebp, %4
    jl  %%j
    inc ebx
    cmp ebx, %3
    jl  %%i
%endmacro

%macro NB 3
    lea eax, [r8 + (%3)]
    cmp byte [%2 + rax], 0
    jbe %%skip
    addss xmm0, [%1 + rax*4]
    inc ecx
%%skip:
%endmacro

%macro DIFF 5
    mov ebx, 1
%%i:
    mov ebp, 1
%%j:
    mov r8d, ebx
    imul r8d, r8d, NY
    add r8d, ebp
    cmp byte [%3 + r8], 1
    jne %%skip
    movss xmm0, [c_zero]
    xor ecx, ecx
    NB %1, %3, -NY
    NB %1, %3, NY
    NB %1, %3, -1
    NB %1, %3, 1
    mulss xmm0, [f_alpha]
    addss xmm0, [%2 + r8*4]
    cvtsi2ss xmm1, ecx
    mulss xmm1, [f_alpha]
    addss xmm1, [c_one]
    divss xmm0, xmm1
    movss [%1 + r8*4], xmm0
%%skip:
    inc ebp
    cmp ebp, %5
    jl  %%j
    inc ebx
    cmp ebx, %4
    jl  %%i
%endmacro

diffuse:
    lea rdi, [uMask]
    mov ecx, NCELLS
    xor eax, eax
    rep stosb
    lea rdi, [vMask]
    mov ecx, NCELLS
    rep stosb
    MASKLOOP uMask, NY, NX,   NY-1
    MASKLOOP vMask, 1,  NX-1, NY
    lea rsi, [u]
    lea rdi, [du]
    mov ecx, NCELLS
    rep movsd
    lea rsi, [v]
    lea rdi, [dv]
    mov ecx, NCELLS
    rep movsd
    mov dword [df_it], 8
.it:
    DIFF u, du, uMask, NX,   NY-1
    DIFF v, dv, vMask, NX-1, NY
    dec dword [df_it]
    jnz .it
    ret

solve:
    lea rdi, [press]
    mov ecx, NCELLS
    xor eax, eax
    rep stosd
    lea rsi, [u]
    lea rdi, [prevU]
    mov ecx, NCELLS
    rep movsd
    lea rsi, [v]
    lea rdi, [prevV]
    mov ecx, NCELLS
    rep movsd
    movss xmm0, [f_alpha]
    ucomiss xmm0, [c_alphamin]
    jbe .nodiff
    call diffuse
    call mirror_walls
.nodiff:
    mov dword [pr_it], PITERS
.it:
    mov ebx, 1
.i:
    mov ebp, 1
.j:
    mov r8d, ebx
    imul r8d, r8d, NY
    add r8d, ebp
    cmp dword [cellType + r8*4], FLUID
    jne .next
    lea r9d,  [r8 - NY]
    lea r10d, [r8 + NY]
    lea r11d, [r8 - 1]
    lea r12d, [r8 + 1]
    movss xmm0, [solid + r9*4]
    addss xmm0, [solid + r10*4]
    addss xmm0, [solid + r11*4]
    addss xmm0, [solid + r12*4]
    ucomiss xmm0, [c_zero]
    je  .next
    movss xmm1, [u + r10*4]
    subss xmm1, [u + r8*4]
    addss xmm1, [v + r12*4]
    subss xmm1, [v + r8*4]
    movss xmm2, [dens + r8*4]
    movss xmm3, xmm2
    subss xmm3, [f_rest108]
    ucomiss xmm3, [c_zero]
    jbe .gap
    subss xmm1, xmm3
    jmp .divdone
.gap:
    movss xmm3, [f_rest095]
    subss xmm3, xmm2
    ucomiss xmm3, [c_zero]
    jbe .divdone
    movss xmm4, [f_lo]
    ucomiss xmm2, xmm4
    jbe .divdone
    movss xmm5, [dens + r9*4]
    ucomiss xmm5, xmm4
    jbe .divdone
    movss xmm5, [dens + r10*4]
    ucomiss xmm5, xmm4
    jbe .divdone
    movss xmm5, [dens + r11*4]
    ucomiss xmm5, xmm4
    jbe .divdone
    movss xmm5, [dens + r12*4]
    ucomiss xmm5, xmm4
    jbe .divdone
    mulss xmm3, [c_gapk]
    addss xmm1, xmm3
.divdone:
    movss xmm2, [c_zero]
    subss xmm2, xmm1
    divss xmm2, xmm0
    mulss xmm2, [c_over]
    movss xmm3, [press + r8*4]
    addss xmm3, xmm2
    movss xmm4, [c_zero]
    ucomiss xmm4, xmm3
    jbe .okp
    cmp dword [cellType + r9*4],  FLUID
    jne .clampit
    cmp dword [cellType + r10*4], FLUID
    jne .clampit
    cmp dword [cellType + r11*4], FLUID
    jne .clampit
    cmp dword [cellType + r12*4], FLUID
    je  .okp
.clampit:
    movss xmm2, [c_zero]
    subss xmm2, [press + r8*4]
    movss xmm3, [c_zero]
.okp:
    movss [press + r8*4], xmm3
    movss xmm4, [solid + r9*4]
    mulss xmm4, xmm2
    movss xmm5, [u + r8*4]
    subss xmm5, xmm4
    movss [u + r8*4], xmm5
    movss xmm4, [solid + r10*4]
    mulss xmm4, xmm2
    movss xmm5, [u + r10*4]
    addss xmm5, xmm4
    movss [u + r10*4], xmm5
    movss xmm4, [solid + r11*4]
    mulss xmm4, xmm2
    movss xmm5, [v + r8*4]
    subss xmm5, xmm4
    movss [v + r8*4], xmm5
    movss xmm4, [solid + r12*4]
    mulss xmm4, xmm2
    movss xmm5, [v + r12*4]
    addss xmm5, xmm4
    movss [v + r12*4], xmm5
.next:
    inc ebp
    cmp ebp, NY-1
    jl  .j
    inc ebx
    cmp ebx, NX-1
    jl  .i
    dec dword [pr_it]
    jnz .it
    call mirror_walls
    ret

update_cell_on:
    xor ebx, ebx
.l:
    cmp dword [solid + rbx*4], 0
    jne .fl
    mov byte [cellOn + rbx], 0
    jmp .nx
.fl:
    movss xmm0, [dens + rbx*4]
    cmp byte [cellOn + rbx], 0
    je  .off
    ucomiss xmm0, [f_offT]
    jae .nx
    mov byte [cellOn + rbx], 0
    jmp .nx
.off:
    ucomiss xmm0, [f_onT]
    jb  .nx
    mov byte [cellOn + rbx], 1
.nx:
    inc ebx
    cmp ebx, NCELLS
    jl  .l
    ret

splat:
    subss xmm0, [c_9]
    subss xmm1, [c_9]
    movss xmm2, xmm0
    mulss xmm2, [f_cos]
    movss xmm3, xmm1
    mulss xmm3, [f_sin]
    subss xmm2, xmm3
    mulss xmm0, [f_sin]
    mulss xmm1, [f_cos]
    addss xmm0, xmm1
    mulss xmm2, [c_2]
    addss xmm2, [c_140]
    addss xmm0, [c_112]
    cvttss2si eax, xmm2
    sub eax, 100
    cvttss2si ecx, xmm0
    sub ecx, 100
    cmp eax, COLS
    jae .out
    cmp ecx, FROWS
    jae .out
    imul ecx, ecx, COLS
    add ecx, eax
    mov [cbuf + rcx], r13b
    mov [kbuf + rcx], r14b
.out:
    ret

render:
    lea rdi, [cbuf]
    mov ecx, FCELLS
    mov al, ' '
    rep stosb
    lea rdi, [kbuf]
    mov ecx, FCELLS
    xor eax, eax
    rep stosb
    call update_cell_on

    cmp byte [carb], 0
    je  .nofz
    mov dword [cbuf], 'FIZZ'
    mov dword [kbuf], CLS_BUB * 0x01010101
.nofz:

    mov r13b, '.'
    cmp byte [showp], 0
    jne .cc
    mov r13b, '#'
.cc:
    mov r14b, CLS_CELL
    xor ebx, ebx
.rr:
    cvtsi2ss xmm3, ebx
    subss xmm3, [c_11p5]
    xor ebp, ebp
.cl:
    cvtsi2ss xmm2, ebp
    subss xmm2, [c_39p5]
    mulss xmm2, [c_half]
    movss xmm0, xmm2
    mulss xmm0, [f_cos]
    movss xmm1, xmm3
    mulss xmm1, [f_sin]
    addss xmm0, xmm1
    addss xmm0, [c_9]
    movss xmm4, xmm3
    mulss xmm4, [f_cos]
    movss xmm5, xmm2
    mulss xmm5, [f_sin]
    subss xmm4, xmm5
    addss xmm4, [c_9]
    ucomiss xmm0, [c_one]
    jb  .nc
    ucomiss xmm0, [c_17]
    jae .nc
    ucomiss xmm4, [c_one]
    jb  .nc
    ucomiss xmm4, [c_17]
    jae .nc
    cvttss2si eax, xmm0
    cvttss2si ecx, xmm4
    imul eax, eax, NY
    add eax, ecx
    cmp byte [cellOn + rax], 0
    je  .nc
    imul eax, ebx, COLS
    add eax, ebp
    mov [cbuf + rax], r13b
    mov [kbuf + rax], r14b
.nc:
    inc ebp
    cmp ebp, COLS
    jl  .cl
    inc ebx
    cmp ebx, FROWS
    jl  .rr

    mov r13b, '+'
    mov r14b, CLS_WALL
    movss xmm6, [c_one]
.wl:
    movss xmm0, xmm6
    movss xmm1, [c_one]
    call splat
    movss xmm0, xmm6
    movss xmm1, [c_17]
    call splat
    movss xmm0, [c_one]
    movss xmm1, xmm6
    call splat
    movss xmm0, [c_17]
    movss xmm1, xmm6
    call splat
    addss xmm6, [c_wstep]
    ucomiss xmm6, [c_17]
    jbe .wl
    mov r13b, '^'
    mov r14b, CLS_MARK
    movss xmm0, [c_9]
    movss xmm1, [c_p03]
    call splat

    cmp byte [showp], 0
    je  .nopart
    mov eax, [c_foam]
    cmp byte [carb], 0
    je  .fts
    mov eax, [c_foamfizz]
.fts:
    mov [f_foamT], eax
    xor ebx, ebx
.pl:
    cmp ebx, [numP]
    jge .bubs
    movss xmm6, [vel + rbx*8]
    mulss xmm6, xmm6
    movss xmm7, [vel + rbx*8 + 4]
    mulss xmm7, xmm7
    addss xmm6, xmm7
    sqrtss xmm6, xmm6
    subss xmm6, [spd + rbx*4]
    mulss xmm6, [c_p12]
    addss xmm6, [spd + rbx*4]
    movss [spd + rbx*4], xmm6
    mov r13b, 'o'
    mov r14b, CLS_PART
    ucomiss xmm6, [f_foamT]
    jb  .nf
    mov r13b, 'O'
    mov r14b, CLS_FOAM
.nf:
    cmp dword [bub + rbx*4], 0
    jne .skb
    movss xmm0, [pos + rbx*8]
    movss xmm1, [pos + rbx*8 + 4]
    call splat
.skb:
    inc ebx
    jmp .pl
.bubs:
    mov r13b, '*'
    mov r14b, CLS_BUB
    xor ebx, ebx
.bl:
    cmp ebx, [numP]
    jge .nopart
    cmp dword [bub + rbx*4], 0
    je  .bn
    movss xmm0, [pos + rbx*8]
    movss xmm1, [pos + rbx*8 + 4]
    call splat
.bn:
    inc ebx
    jmp .bl
.nopart:

    lea rdi, [scratch]
    mov byte [rdi], 0x1B
    mov byte [rdi + 1], '['
    mov byte [rdi + 2], 'H'
    add rdi, 3
    xor ebp, ebp
    xor ebx, ebx
.e:

    mov eax, ebx
    xor edx, edx
    mov ecx, COLS
    div ecx
    test edx, edx
    jnz .nopos
    test eax, eax
    jz  .nopos
    mov byte [rdi], 0x1B
    mov byte [rdi + 1], '['
    add rdi, 2
    inc eax
    call put_num
    mov byte [rdi], ';'
    mov byte [rdi + 1], '1'
    mov byte [rdi + 2], 'H'
    add rdi, 3
.nopos:
    movzx eax, byte [kbuf + rbx]
    test eax, eax
    jz  .ch
    cmp eax, ebp
    je  .ch
    mov ebp, eax
    mov ecx, [ctab + rax*8]
    mov [rdi], ecx
    mov cl, [ctab + rax*8 + 4]
    mov [rdi + 4], cl
    add rdi, 5
.ch:
    mov al, [cbuf + rbx]
    mov [rdi], al
    inc rdi
    inc ebx
    cmp ebx, FCELLS
    jl  .e
    mov byte [rdi], 0x1B
    mov byte [rdi + 1], '['
    mov byte [rdi + 2], '0'
    mov byte [rdi + 3], 'm'
    add rdi, 4
    mov rdx, rdi
    sub rdx, scratch
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, scratch
    int 0x80
    ret

put_num:
    lea r8, [itoa_buf + 11]
    mov r9, r8
    mov ecx, 10
.l:
    xor edx, edx
    div ecx
    add dl, '0'
    dec r8
    mov [r8], dl
    test eax, eax
    jnz .l
    mov rcx, r9
    sub rcx, r8
    mov rsi, r8
    rep movsb
    ret

draw_status:
    lea rdi, [scratch]
    mov rsi, st_head
    mov ecx, st_head_len
    rep movsb

    movss xmm0, [theta]
    mulss xmm0, [c_degk]
    cvtss2si eax, xmm0
    add eax, 180
    cdq
    mov ecx, 360
    idiv ecx
    lea eax, [rdx + 360]
    xor edx, edx
    div ecx
    lea eax, [rdx - 180]
    test eax, eax
    jns .pos
    neg eax
    mov byte [rdi], '-'
    inc rdi
.pos:
    call put_num
    mov rsi, st_mid
    mov ecx, st_mid_len
    rep movsb
    movss xmm0, [f_visc]
    mulss xmm0, [c_100]
    cvtss2si eax, xmm0
    call put_num
    mov rsi, st_tail
    mov ecx, st_tail_len
    rep movsb
    mov rdx, rdi
    sub rdx, scratch
    mov eax, SYS_WRITE
    mov edi, SYS_FD_STDOUT
    mov rsi, scratch
    int 0x80
    ret

align 4

theta:       dd 0.38397244
target:      dd 0.38397244
f_visc:      dd 0.05
showp:       db 1
carb:        db 0
keybuf:      db 0
align 4
keycnt:      dd 0
idle:        dd 0
spin:        db 0
align 4
kq_head:     dd 0
kq_tail:     dd 0
kq_n:        dd 0
kq:          times KQ_SIZE db 0
c_spin:      dd 0.015
c_rndk:      dd 0.000095873799
c_pi:        dd 3.14159265
sub_i:       dd 0
settle_i:    dd 0
pa_it:       dd 0
df_it:       dd 0
pr_it:       dd 0
numP:        dd 0
st_dx:       dd 0
st_dy:       dd 0
c_scratch1:  dd 0
f_cos:       dd 1.0
f_sin:       dd 0.0
f_gx:        dd 0.0
f_gy:        dd 0.0
f_flip:      dd 0.0
f_alpha:     dd 0.0
f_R:         dd 0.0
f_minDist:   dd 0.0
f_minDist2:  dd 0.0
f_pinv:      dd 0.0
f_minX:      dd 0.0
f_maxX:      dd 0.0
f_foamT:     dd 16.06
rng:         dd 0x9E3779B9

f_gravk:     dd 200.0
f_sdt:       dd 0.0055555557
f_vmax:      dd 162.0
f_vmax2:     dd 26244.0
f_rest108:   dd 3.24
f_rest095:   dd 2.85
f_lo:        dd 1.8
f_onT:       dd 1.2
f_offT:      dd 0.6
c_nuk:       dd 204.8
c_k45:       dd 0.45
c_p9:        dd 0.9
c_gapk:      dd 10.0
c_over:      dd 1.9
c_alphamin:  dd 0.0001
c_zero:      dd 0.0
c_one:       dd 1.0
c_half:      dd 0.5
c_nxm1:      dd 17.0
c_nym1:      dd 17.0
c_17:        dd 17.0
c_9:         dd 9.0
c_2:         dd 2.0
c_140:       dd 140.0
c_112:       dd 112.0
c_11p5:      dd 11.5
c_39p5:      dd 39.5
c_p03:       dd 0.3
c_p12:       dd 0.12
c_wstep:     dd 0.25
c_foam:      dd 16.06
c_100:       dd 100.0
c_degk:      dd 57.29578
c_turn15:    dd 0.2617994
c_turn45:    dd 0.7853982
c_tau:       dd 6.2831855
c_invtau:    dd 0.15915494
c_animk:     dd 0.139292
c_eps:       dd 0.0008
c_viscstep:  dd 0.05
c_lift:      dd 2.5
c_foamfizz:  dd 9.0

align 8
d_two:       dq 2.0
d_one:       dq 1.0
d_half:      dq 0.5
d_res:       dq 3.0
d_17:        dq 17.0
d_top:       dq 9.0
d_pinvk:     dq 2.2
d_sqrt3:     dq 1.7320508075688772
d_sqrt3h:    dq 0.8660254037844386
d_dxp:       dq 0.0
d_R:         dq 0.0

intro:       db "Tilt Tank (FLIP) -- A/D turn 15, Q/E turn 45, L level,", 10
             db "V/B viscosity, P particles, C carbonate, X quit.", 10
             db "Press any key to start: "
intro_len    equ $ - intro
ansi_clear:  db 0x1B, '[', '2', 'J', 0x1B, '[', 'H'
ansi_clear_len equ $ - ansi_clear
ansi_reset_and_home: db 0x1B, '[', '2', 'J', 0x1B, '[', 'H', 0x1B, '[', '0m'
ansi_reset_and_home_len equ $ - ansi_reset_and_home
st_head:     db 0x1B, '[', '2', '5', ';', '1', 'H', 0x1B, '[', '0', 'm', 0x1B, '[', 'K', "Tilt "
st_head_len  equ $ - st_head
st_mid:      db " deg  visc "
st_mid_len   equ $ - st_mid
st_tail:     db "%  A/D/Q/E tilt  L lvl  V/B visc  P prt  C fizz  X quit"
st_tail_len  equ $ - st_tail

align 8
ctab:        db 0, 0, 0, 0, 0, 0, 0, 0
             db 0x1B, '[', '9', '0', 'm', 0, 0, 0
             db 0x1B, '[', '3', '4', 'm', 0, 0, 0
             db 0x1B, '[', '9', '4', 'm', 0, 0, 0
             db 0x1B, '[', '9', '6', 'm', 0, 0, 0
             db 0x1B, '[', '9', '3', 'm', 0, 0, 0
             db 0x1B, '[', '9', '7', 'm', 0, 0, 0

align 4
u:           times NCELLS dd 0
v:           times NCELLS dd 0
du:          times NCELLS dd 0
dv:          times NCELLS dd 0
prevU:       times NCELLS dd 0
prevV:       times NCELLS dd 0
press:       times NCELLS dd 0
solid:       times NCELLS dd 0
cellType:    times NCELLS dd 0
dens:        times NCELLS dd 0
uMask:       times NCELLS db 0
vMask:       times NCELLS db 0
cellOn:      times NCELLS db 0
align 4
pos:         times 2*MAXP dd 0
vel:         times 2*MAXP dd 0
spd:         times MAXP dd 0
bub:         times MAXP dd 0
ids:         times MAXP dd 0
numCell:     times HASHN dd 0
firstCell:   times HASHN+1 dd 0
cbuf:        times FCELLS db 0
kbuf:        times FCELLS db 0
scratch:     times 12288 db 0
itoa_buf:    times 16 db 0
