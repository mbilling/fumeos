; ---- what a program can reach (PC) ----
; A program is given tables of its own in place of the firmware's: every function in them is one of
; those below, which look at each address before the firmware sees it. The gate (gate_ok) lets nothing
; else through, so no file, disk, device or settings function can be called, and no address of
; fumeos's or the firmware's can be handed in to be read or written on the program's behalf.
PT_ST   equ 0                   ; places in the page [ptab], which programs can read
PT_RT   equ 0x100
PT_BS   equ 0x200
PT_CIN  equ 0x400
PT_COUT equ 0x420
PT_COM  equ 0x480
PT_GOP  equ 0x4A0
PT_GM   equ 0x4C0
PT_GI   equ 0x4F0
PT_GI2  equ 0x520
PT_VEN  equ 0x560
PT_CFG  equ 0x600
PAL_N   equ 512                 ; blocks of memory a program can hold
PEV_N   equ 32                  ; and events
E_INVAL equ ERR|2
E_UNSUP equ ERR|3
E_NOMEM equ ERR|9
E_NONE  equ ERR|14

uend:                           ; rax = address, r8b = 1 for writing -> rdx = the end of the program's piece it is in
  mov rdx,[aend]                ; CF if in none. Clobbers rcx
  cmp rax,rdx
  jae .n1
  test r8b,r8b
  jz .rd
  cmp rax,[xcend]               ; its code is locked, for us as well
  jae .ok
  jmp .n1
.rd:
  cmp rax,[ARENA]
  jae .ok
.n1:
  mov rdx,[pstktop]
  cmp rax,rdx
  jae .n2
  cmp rax,[pstk]
  jae .ok
.n2:
  lea rcx,[outbuf]
  lea rdx,[rcx+OUT_SIZE]
  cmp rax,rdx
  jae .n3
  cmp rax,rcx
  jae .ok
.n3:
  test r8b,r8b
  jnz .own
  lea rcx,[svct]
  lea rdx,[rcx+4096]
  cmp rax,rdx
  jae .n4
  cmp rax,rcx
  jae .ok
.n4:
  lea rcx,[ptab]
  lea rdx,[rcx+4096]
  cmp rax,rdx
  jae .own
  cmp rax,rcx
  jae .ok
.own:                           ; memory it asked for
  push rsi
  lea rsi,[pal]
  mov ecx,[paln]
.l:
  dec ecx
  js .no
  mov rdx,[rsi+8]
  cmp rax,rdx
  jae .nx
  cmp rax,[rsi]
  jae .yes
.nx:
  add rsi,16
  jmp .l
.yes:
  pop rsi
.ok:
  clc
  ret
.no:
  pop rsi
  stc
  ret

ur_ok:                          ; [rsp+8] address, [rsp+16] length, both taken off the stack
  push r8
  xor r8d,r8d
  jmp uw_ok.go
uw_ok:
  push r8
  mov r8d,1
.go:
  push rax
  push rcx
  push rdx                      ; +0 rdx +8 rcx +16 rax +24 r8 +32 return +40 address +48 length
  cmp qword [rsp+48],0
  je .ok                        ; nothing at all is fine anywhere
  mov rax,[rsp+40]
  call uend
  jc .r
  sub rdx,rax                   ; room from there on
  cmp rdx,[rsp+48]
  jmp .r
.ok:
  clc
.r:
  pop rdx
  pop rcx
  pop rax
  pop r8
  ret 16

uz_ok:                          ; [rsp+8] a string of bytes
  push r8
  push rax
  push rcx
  push rdx
  mov rax,[rsp+40]
  xor r8d,r8d
  call uend
  jc .r
.l:
  cmp rax,rdx
  jae .no
  cmp byte [rax],0
  je .ok
  inc rax
  jmp .l
.ok:
  clc
  jmp .r
.no:
  stc
.r:
  pop rdx
  pop rcx
  pop rax
  pop r8
  ret 8

lim_build:                      ; the program's tables, afresh for every run
  push rbx
  push rsi
  push rdi
  mov dword [paln],0
  mov dword [pevn],0
  mov dword [pfnn],0
  lea rdi,[ptab]
  xor eax,eax
  mov ecx,512
  rep stosq
  lea rbx,[ptab]
  mov rsi,[ST]
  mov rdi,rbx
  mov ecx,15
  rep movsq
  mov rsi,[ST]                  ; the maker's name
  mov rsi,[rsi+24]
  lea rdi,[rbx+PT_VEN]
  mov [rbx+24],rdi
  mov ecx,63
  test rsi,rsi
  jz .nv
.v:
  lodsw
  test ax,ax
  jz .nv
  stosw
  dec ecx
  jnz .v
.nv:
  mov rsi,[ST]                  ; and the list of what else there is
  mov ecx,[rsi+104]
  mov rsi,[rsi+112]
  cmp ecx,60
  jbe .cn
  mov ecx,60
.cn:
  mov [rbx+104],rcx
  lea rdi,[rbx+PT_CFG]
  mov [rbx+112],rdi
  lea ecx,[rcx+rcx*2]
  rep movsq
  xor eax,eax
  mov [rbx+16],eax              ; no checksum
  mov [rbx+40],rax              ; no handles
  mov [rbx+56],rax
  mov [rbx+72],rax
  lea rax,[rbx+PT_CIN]
  mov [rbx+48],rax
  lea rax,[rbx+PT_COUT]
  mov [rbx+64],rax
  mov [rbx+80],rax
  lea rax,[rbx+PT_RT]
  mov [rbx+88],rax
  lea rax,[rbx+PT_BS]
  mov [rbx+96],rax

%macro pfn 2                    ; place in the page, function
  lea rax,[%2]
  mov [rbx+%1],rax
  call .reg
%endmacro
  pfn PT_BS+24,pw_unsup         ; whatever is not named says it is not there
  lea rdi,[rbx+PT_BS+24]
  mov ecx,45
  rep stosq
  lea rdi,[rbx+PT_RT+24]
  mov ecx,14
  rep stosq
  pfn PT_BS+AllocatePages,pw_apages
  pfn PT_BS+48,pw_fpages
  pfn PT_BS+GetMemoryMap,pw_map
  pfn PT_BS+AllocatePool,pw_apool
  pfn PT_BS+FreePool,pw_fpool
  pfn PT_BS+CreateEvent,pw_cev
  pfn PT_BS+SetTimer,pw_timer
  pfn PT_BS+WaitForEvent,pw_wait
  pfn PT_BS+104,pw_signal
  pfn PT_BS+CloseEvent,pw_close
  pfn PT_BS+CheckEvent,pw_check
  pfn PT_BS+HandleProtocol,pw_handle
  pfn PT_BS+280,pw_handle       ; OpenProtocol begins with the same three
  pfn PT_BS+288,pw_nothing      ; CloseProtocol
  pfn PT_BS+LocateHandleBuffer,pw_none
  pfn PT_BS+LocateProtocol,pw_locate
  pfn PT_BS+Stall,pw_stall
  pfn PT_BS+SetWatchdogTimer,pw_nothing
  pfn PT_BS+352,pw_copy
  pfn PT_BS+360,pw_set
  pfn PT_RT+GetTime,pw_time
  pfn PT_CIN,pw_inreset
  pfn PT_CIN+ReadKeyStroke,pw_inkey
  mov rax,[CONIN]
  mov rax,[rax+16]
  mov [rbx+PT_CIN+16],rax
  pfn PT_COUT,pw_creset
  pfn PT_COUT+OutputString,pw_cout
  pfn PT_COUT+16,pw_ctest
  pfn PT_COUT+24,pw_cquery
  pfn PT_COUT+32,pw_csetmode
  pfn PT_COUT+SetAttribute,pw_cattr
  pfn PT_COUT+ClearScreen,pw_cclear
  pfn PT_COUT+SetCursorPosition,pw_cpos
  pfn PT_COUT+EnableCursor,pw_cenable
  lea rax,[rbx+PT_COM]
  mov [rbx+PT_COUT+72],rax
  call lim_com
  call fb_get                   ; also finds [gop]
  test rdi,rdi
  jz .r
  pfn PT_GOP,pw_gquery
  pfn PT_GOP+8,pw_unsup         ; SetMode: a Mac's Wi-Fi does not survive it
  pfn PT_GOP+16,pw_blt
  lea rax,[rbx+PT_GM]
  mov [rbx+PT_GOP+24],rax
  mov rsi,[gop]
  mov rsi,[rsi+24]
  push rsi
  lea rdi,[rbx+PT_GM]
  mov ecx,5
  rep movsq
  pop rsi
  lea rdi,[rbx+PT_GI]
  mov [rbx+PT_GM+8],rdi
  mov rsi,[rsi+8]
  mov ecx,9
  rep movsd
.r:
  pop rdi
  pop rsi
  pop rbx
  ret
.reg:
  mov ecx,[pfnn]
  lea rdx,[pfns]
  mov [rdx+rcx*8],rax
  inc dword [pfnn]
  ret

lim_com:                        ; the console's state, copied to where programs see it. Preserves all but rcx
  push rsi
  push rdi
  mov rsi,[CONOUT]
  mov rsi,[rsi+72]
  lea rdi,[ptab+PT_COM]
  mov ecx,6
  rep movsd
  pop rdi
  pop rsi
  ret

lim_end:                        ; a program is gone: so are its memory and its events
  push rbx
  push rsi
.m:
  mov ebx,[paln]
  dec ebx
  js .e
  mov [paln],ebx
  shl ebx,4
  lea rsi,[pal]
  add rsi,rbx
  mov rbx,[rsi+8]
  sub rbx,[rsi]
  shr rbx,12
  bs 48,[rsi],rbx               ; FreePages
  jmp .m
.e:
  mov ebx,[pevn]
  dec ebx
  js .r
  mov [pevn],ebx
  lea rsi,[pev]
  bs CloseEvent,[rsi+rbx*8]
  jmp .e
.r:
  pop rsi
  pop rbx
  ret

lim_live:                       ; a program waits: the network goes on. CF if the program is to stop
  cmp byte [ownbcm],0
  je .n
  call bcm_idle
.n:
  call snd_poll
  cmp byte [xkill],0
  jne .y
  cmp byte [xstop],0
  jne .y
  rdtsc
  shl rdx,32
  or rax,rdx
  cmp rax,[xdeadline]
  cmc
  ret
.y:
  stc
  ret

pw_inval:
  mov rax,E_INVAL
  jmp svc_ret
service pw_unsup
  mov rax,E_UNSUP
  jmp svc_ret
service pw_none                 ; LocateHandleBuffer
  mov rax,E_NONE
  jmp svc_ret
service pw_nothing
  xor eax,eax
  jmp svc_ret

; Memory. Whole pages, emptied first: what was there before may have been somebody's secret
pal_new:                        ; ecx = how, rdi = pages, [pamem] = where to -> rax = status
  cmp dword [paln],PAL_N
  jae .full
  cmp ecx,2
  ja .full
  lea rax,[rdi-1]
  cmp rax,1<<20
  jae .full
  mov esi,ecx
  bs AllocatePages,rsi,2,rdi,@pamem
  test rax,rax
  jnz .r
  mov rsi,[pamem]
  push rdi
  shl rdi,12
  add rdi,rsi
  mov ecx,[paln]
  inc dword [paln]
  shl ecx,4
  lea rax,[pal]
  add rax,rcx
  mov [rax],rsi
  mov [rax+8],rdi
  mov rcx,rdi
  sub rcx,rsi
  shr rcx,3
  mov rdi,rsi
  xor eax,eax
  rep stosq
  pop rdi
  cmp byte [xprot],0
  je .z
  shl rdi,12
  add rdi,rsi
  mov rdx,U_RW
  call map_range
.z:
  xor eax,eax
.r: ret
.full:
  mov rax,E_NOMEM
  ret

pal_free:                       ; rdi = where a block starts -> rax = status
  lea rsi,[pal]
  mov ecx,[paln]
.l:
  dec ecx
  js .no
  cmp [rsi],rdi
  je .got
  add rsi,16
  jmp .l
.got:
  mov rbx,[rsi+8]
  dec dword [paln]              ; the last one takes its place
  mov ecx,[paln]
  shl ecx,4
  lea rax,[pal]
  add rax,rcx
  mov rcx,[rax]
  mov [rsi],rcx
  mov rcx,[rax+8]
  mov [rsi+8],rcx
  push rdi
  push rbx
  cmp byte [xprot],0
  je .um
  mov rsi,rdi
  mov rdi,rbx
  xor edx,edx                   ; not there
  call map_range
.um:
  pop rbx
  pop rdi
  sub rbx,rdi
  shr rbx,12
  bs 48,rdi,rbx
  ret
.no:
  mov rax,E_INVAL
  ret

service pw_apages               ; ecx how, edx kind, r8 pages, r9 -> where
  ckw r9,8
  jc pw_inval
  mov rax,[r9]
  mov [pamem],rax
  mov rdi,r8
  mov rbx,r9
  call pal_new
  test rax,rax
  jnz svc_ret
  mov rcx,[pamem]
  mov [rbx],rcx
  jmp svc_ret

service pw_apool                ; ecx kind, rdx bytes, r8 -> where
  ckw r8,8
  jc pw_inval
  mov rbx,r8
  mov rdi,rdx
  add rdi,4095
  jc pw_inval
  shr rdi,12
  jnz .n
  inc edi
.n:
  xor ecx,ecx
  call pal_new
  test rax,rax
  jnz svc_ret
  mov rcx,[pamem]
  mov [rbx],rcx
  jmp svc_ret

service pw_fpages               ; rcx where, rdx pages (always the whole block)
  mov rdi,rcx
  call pal_free
  jmp svc_ret
service pw_fpool
  mov rdi,rcx
  call pal_free
  jmp svc_ret

service pw_map                  ; rcx -> size, rdx map, r8 -> key, r9 -> size of one, then -> version
  mov r10,[rsp+72]
  ckw rcx,8
  jc pw_inval
  ckw r8,8
  jc pw_inval
  ckw r9,8
  jc pw_inval
  ckw r10,4
  jc pw_inval
  test rdx,rdx
  jz .go
  ckw rdx,qword [rcx]
  jc pw_inval
.go:
  mov rsi,rcx
  mov rdi,rdx
  mov rbx,r8
  mov r12,r9
  bs GetMemoryMap,rsi,rdi,rbx,r12,r10
  jmp svc_ret

service pw_copy                 ; rcx to, rdx from, r8 bytes
  ckw rcx,r8
  jc pw_inval
  ckr rdx,r8
  jc pw_inval
  bs 352,rcx,rdx,r8
  jmp svc_ret
service pw_set                  ; rcx to, rdx bytes, r8b what
  ckw rcx,rdx
  jc pw_inval
  mov rdi,rcx
  mov rcx,rdx
  mov eax,r8d
  rep stosb
  jmp svc_ret

; Events: timers and the keyboard's. None that call the program back: that would run it with the
; firmware half-way through something, and the firmware's return addresses within its reach
pev_ok:                         ; rcx = an event: CF unless the program made it. Preserves all
  push rax
  push rdx
  mov eax,[pevn]
  lea rdx,[pev]
.l:
  dec eax
  js .no
  cmp [rdx+rax*8],rcx
  jne .l
  clc
  jmp .r
.no:
  stc
.r:
  pop rdx
  pop rax
  ret

service pw_cev                  ; ecx kind, rdx level, r8 callback, r9 its argument, then -> event
  mov rdi,[rsp+72]
  ckw rdi,8
  jc pw_inval
  test ecx,0x7FFFFFFF
  jnz .cb
  test r8,r8
  jnz .cb
  cmp dword [pevn],PEV_N
  jae .full
  mov esi,ecx
  bs CreateEvent,rsi,8,0,0,@pevt
  test rax,rax
  jnz svc_ret
  mov rax,[pevt]
  mov [rdi],rax
  mov ecx,[pevn]
  inc dword [pevn]
  lea rdx,[pev]
  mov [rdx+rcx*8],rax
  xor eax,eax
  jmp svc_ret
.cb:
  mov rax,E_UNSUP
  jmp svc_ret
.full:
  mov rax,E_NOMEM
  jmp svc_ret

service pw_timer                ; rcx event, edx how, r8 when
  call pev_ok
  jc pw_inval
  bs SetTimer,rcx,rdx,r8
  jmp svc_ret
service pw_signal
  call pev_ok
  jc pw_inval
  bs 104,rcx
  jmp svc_ret
service pw_close
  call pev_ok
  jc pw_inval
  lea rsi,[pev]
  xor eax,eax
.l:
  cmp [rsi+rax*8],rcx
  je .got
  inc eax
  jmp .l
.got:
  dec dword [pevn]
  mov edx,[pevn]
  mov rdx,[rsi+rdx*8]
  mov [rsi+rax*8],rdx
  bs CloseEvent,rcx
  jmp svc_ret

pev_any:                        ; the same, or the keyboard's
  push rax
  mov rax,[CONIN]
  cmp rcx,[rax+16]
  pop rax
  jne pev_ok
  clc
  ret

service pw_check
  call pev_any
  jc pw_inval
  bs CheckEvent,rcx
  jmp svc_ret

service pw_wait                 ; rcx how many, rdx which, r8 -> the one that came
  lea rax,[rcx-1]
  cmp rax,PEV_N
  jae pw_inval
  lea rax,[rcx*8]
  ckr rdx,rax
  jc pw_inval
  ckw r8,8
  jc pw_inval
  mov rsi,rdx
  mov rdi,rcx
  mov r12,r8
  xor ebx,ebx
.ck:
  mov rcx,[rsi+rbx*8]
  call pev_any
  jc pw_inval
  inc ebx
  cmp rbx,rdi
  jb .ck
.l:
  xor ebx,ebx
.e:
  bs CheckEvent,[rsi+rbx*8]
  test rax,rax
  jz .got
  inc ebx
  cmp rbx,rdi
  jb .e
  call lim_live
  jc svc_kill
  bs Stall,1000
  jmp .l
.got:
  mov [r12],rbx
  jmp svc_ret

service pw_stall                ; rcx microseconds, in pieces, so that the network goes on and Ctrl+Q works
  mov rbx,rcx
.l:
  call lim_live
  jc svc_kill
  mov ecx,10000
  cmp rbx,rcx
  cmovb rcx,rbx
  sub rbx,rcx
  bs Stall,rcx
  test rbx,rbx
  jnz .l
  xor eax,eax
  jmp svc_ret

; Protocols: the screen, the console and the keyboard are all there is
service pw_handle               ; rcx handle, rdx guid, r8 -> interface
  mov rcx,rdx
  jmp pw_locate.go
service pw_locate               ; rcx guid, rdx, r8 -> interface
.go:
  ckr rcx,16
  jc pw_inval
  ckw r8,8
  jc pw_inval
  mov rax,[rcx]
  mov rdx,[rcx+8]
  lea rbx,[ptab+PT_GOP]
  cmp qword [rbx],0
  je .ng
  cmp rax,[g_gop]
  jne .ng
  cmp rdx,[g_gop+8]
  je .yes
.ng:
  lea rbx,[ptab+PT_CIN]
  cmp rax,[g_cin]
  jne .ni
  cmp rdx,[g_cin+8]
  je .yes
.ni:
  lea rbx,[ptab+PT_COUT]
  cmp rax,[g_cout]
  jne .no
  cmp rdx,[g_cout+8]
  je .yes
.no:
  mov qword [r8],0
  mov rax,E_NONE
  jmp svc_ret
.yes:
  mov [r8],rbx
  xor eax,eax
  jmp svc_ret
align 8
g_cin:  guid 0x387477C1,0x69C7,0x11D2,0x8E3900A0C969723B
g_cout: guid 0x387477C2,0x69C7,0x11D2,0x8E3900A0C969723B

service pw_gquery               ; This, edx mode, r8 -> size, r9 -> description
  ckw r8,8
  jc pw_inval
  ckw r9,8
  jc pw_inval
  mov esi,edx
  mov rdi,r8
  mov r12,r9
  proto 0,[gop],rsi,@pgsz,@pginf
  test rax,rax
  jnz svc_ret
  mov qword [rdi],36
  lea rdi,[ptab+PT_GI2]
  mov [r12],rdi
  mov rsi,[pginf]
  mov ecx,9
  rep movsd
  bs FreePool,[pginf]
  xor eax,eax
  jmp svc_ret

service pw_blt                  ; This, rdx buffer, r8d what, r9 from x, then y, to x, y, width, height, bytes a row
  mov eax,r8d
  mov [pblt],rax
  mov [pblt+8],r9
  mov [pblt+64],rdx
  lea rsi,[rsp+72]
  lea rdi,[pblt+16]
  mov ecx,6
  rep movsq
  lea rsi,[pblt]
  mov ecx,7                     ; no number so large that the sums below run over
.big:
  cmp qword [rsi+rcx*8-8],65536
  jae pw_inval
  loop .big
  mov r8,[pblt+56]
  cmp r8,1<<26
  jae pw_inval
  mov rcx,[pblt+40]             ; width
  test rcx,rcx
  jz .inv
  mov r9,[pblt+48]              ; height
  test r9,r9
  jz .inv
  test r8,r8
  jnz .d
  lea r8,[rcx*4]
.d:
  mov r10,[pblt+8]              ; where in the buffer: 2 reads it, 1 writes it
  mov r11,[pblt+16]
  mov eax,[pblt]
  cmp eax,2
  je .sum
  mov r10,[pblt+24]
  mov r11,[pblt+32]
  cmp eax,1
  je .sum
  cmp eax,3
  je .go
  test eax,eax
  jnz .inv
  ckr rdx,4                     ; 0: one pixel
  jc .inv
  jmp .go
.sum:
  lea r11,[r11+r9-1]
  imul r11,r8
  add r10,rcx
  lea r11,[r11+r10*4]
  cmp eax,1
  je .w
  ckr rdx,r11
  jc .inv
  jmp .go
.w:
  ckw rdx,r11
  jc .inv
.go:
  proto 16,[gop],[pblt+64],[pblt],[pblt+8],[pblt+16],[pblt+24],[pblt+32],[pblt+40],[pblt+48],[pblt+56]
  jmp svc_ret
.inv:
  jmp pw_inval

service pw_time                 ; rcx -> time, rdx -> what the clock can do, or 0
  ckw rcx,16
  jc pw_inval
  test rdx,rdx
  jz .go
  ckw rdx,12
  jc pw_inval
.go:
  rt GetTime,rcx,rdx
  jmp svc_ret

service pw_inreset
  proto 0,[CONIN],0
  jmp svc_ret
service pw_inkey                ; This, rdx -> key
  ckw rdx,4
  jc pw_inval
  proto ReadKeyStroke,[CONIN],rdx
  jmp svc_ret

pw_cdone:
  call lim_com
  jmp svc_ret
service pw_creset
  proto 0,[CONOUT],0
  jmp pw_cdone
service pw_ctest
  xor eax,eax
  jmp svc_ret
service pw_cout                 ; This, rdx = UTF-16
  mov rax,rdx
  mov rbx,rdx
  xor r8d,r8d
  call uend
  jc pw_inval
.l:
  lea rcx,[rax+2]
  cmp rcx,rdx
  ja pw_inval
  cmp word [rax],0
  je .go
  mov rax,rcx
  jmp .l
.go:
  proto OutputString,[CONOUT],rbx
  jmp pw_cdone
service pw_cquery               ; This, rdx mode, r8 -> columns, r9 -> rows
  ckw r8,8
  jc pw_inval
  ckw r9,8
  jc pw_inval
  proto 24,[CONOUT],rdx,r8,r9
  jmp svc_ret
service pw_csetmode             ; only the one it is in: another may change the screen's
  mov rax,[CONOUT]
  mov rax,[rax+72]
  cmp edx,[rax+4]
  mov rax,E_UNSUP
  jne svc_ret
  proto ClearScreen,[CONOUT]
  jmp pw_cdone
service pw_cattr
  proto SetAttribute,[CONOUT],rdx
  jmp pw_cdone
service pw_cclear
  proto ClearScreen,[CONOUT]
  jmp pw_cdone
service pw_cpos
  proto SetCursorPosition,[CONOUT],rdx,r8
  jmp pw_cdone
service pw_cenable
  movzx edx,dl
  proto EnableCursor,[CONOUT],rdx
  jmp pw_cdone

port_ok:                        ; al = the instruction (EC-EF), dx = port, r8b = 1 for 16 bits, [prax] = the
  test al,1                     ; program's rax: CF unless it is the speaker's or reads the clock
  jnz .no                       ; one byte at a time: a wider one reaches the next port as well
  cmp dx,0x61
  je .ok
  cmp dx,0x42
  je .ok
  test al,2
  jz .in
  cmp dx,0x70
  je .ok
  cmp dx,0x43                   ; the timer's settings: the speaker's channel only
  jne .no
  mov cl,[prax]
  and cl,0xC0
  cmp cl,0x80
  je .ok
.no:
  stc
  ret
.in:
  cmp dx,0x71
  jne .no
.ok:
  clc
  ret

sure:                           ; rsi = question: CF unless whoever is at the keyboard says y. A minute to answer,
  push qword [xdeadline]        ; which does not count as the program's time
  push qword [xdead2]
  rdtsc
  shl rdx,32
  or rax,rdx
  push rax
  mov rcx,[tschz]
  imul rcx,rcx,60
  add rax,rcx
  mov [xdeadline],rax
  or rax,-1
  mov [xdead2],rax
  call puts
  print ` Press y for yes, any other key for no: `
  call flush
.old:                           ; not a key pressed before it was asked
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .old
.l:
  call lim_live
  jc .no
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .key
  bs Stall,1000
  jmp .l
.key:
  mov ax,[keystroke+2]
  or al,0x20
  cmp ax,'y'
  jne .no
  print `yes\n`
  call .back
  clc
  ret
.no:
  print `no\n`
  call .back
  stc
  ret
.back:                          ; the program's clock goes on from where it stood
  pop r8
  pop rcx
  rdtsc
  shl rdx,32
  or rax,rdx
  sub rax,rcx
  pop rcx
  add rcx,rax
  jnc .b2
  or rcx,-1                     ; (no limit stays none)
.b2:
  mov [xdead2],rcx
  pop rcx
  add rcx,rax
  jnc .b1
  or rcx,-1
.b1:
  mov [xdeadline],rcx
  jmp r8
