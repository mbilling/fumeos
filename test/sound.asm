; A hand-made Linux ELF wrapping src/t2.inc, src/t2chan.inc and src/sound.inc, for a simulated T2 (docs/t2-audio.md, sections 12
; and 13). The machine is behind descriptors 3 and 4, 16 bytes a request and a reply; the memory both sides see is
; descriptor 5. Standard input: commands of 16 bytes: op, a, b, c, then b bytes of data. Standard output, for each:
; 32 bytes: CF, rax, [snderr], [sndst], length of text, length of data, 1 if a register or the stack was lost, 0;
; then the text, then the data.
;   1 snd_look   2 snd_up   3 snd_play, a = Esc after so many polls   4 snd_rec, a = frames, c = Esc   5 snd_poll, a
;   times, c us apart   6 snd_off   7 the driver's variables and the room for recordings   8 snd_rd, a = place, c =
;   offset   9 snd_wr, and data = value
; and beyond the document: 10 cmd_sound, data = what follows /sound, a = 1: it came over the dev link, c = the key that
;   answers questions   11 a = 1: from now on the sign cannot be shown, 0: it can   12 snd_hello
;   13 os_tick of src/protect.inc, a times, c us apart: fumeos's turn from the clock interrupt   14 tc_mem of fumeos itself, with
;   made-up firmware calls, a = what they do wrong; data = what it asked of them   15 data = [sndthn], [sndthf]
;   16 stm_put, data = samples   17 stm_done, the program is over
; For 13 and 14 test/sound.py takes the routines out of src/ as they are, into parts.inc.
; The simulator can say that a firmware call is cut off, as a program's time limit does it: the command ends there.
; The firmware's channel is a protocol of this program's own, with the five functions of 17.1 in the Microsoft convention, and a
; table of boot services with RaiseTPL and RestoreTPL: so the calls of t2chan.inc themselves are tested. Each of them looks at the
; stack, asks the simulator, and then spoils whatever the firmware may spoil. Exit code 5: the stack was not aligned.
; After a recording the data are the frames, [sndpk], [sndrms], and the room is wiped here, as the caller has to; if it
; failed, only the two numbers, and the room stays as it is, for op 7.
; Left out of this build, so nothing here says anything about them: t2_find, t2_plc, t2_rd32, t2_wr32, t2_alloc, t2_free,
; t2_now, t2_who, t2_mark, t2_tell, tc_mem, tc_known, snd_ask, snd_sign, snd_draw, snd_key and snd_wait of fumeos itself, so no PciIo, no window
; address and no firmware call is tested. QEMU runs t2_find and the end of a look without a T2. The rest the Mac has to show.
; Exit code: 0 at the end of the input, 3 the simulator is gone, 4 it answered nonsense.
bits 64
default rel
org 0x400000
%define T2SIM
%include "macros.inc"
DATA_MAX equ 1920004
ROOM_N   equ 384000*4             ; the tune of cmd_sound
TEXT_MAX equ 1<<20
SSTACK   equ 65536
  db 0x7F,'ELF',2,1,1,0
  dq 0
  dw 2,62
  dd 1
  dq start,64,0
  dd 0
  dw 64,56,1,0,0,0
  dd 1,7
  dq 0,0x400000,0x400000,fsize,0x800000,0x1000
%macro sent 1                   ; a routine, and the registers it must keep
  mov rbx,0x1111111111111111
  mov rbp,0x2222222222222222
  mov r12,0x3333333333333333
  mov r13,0x4444444444444444
  mov r14,0x5555555555555555
  mov r15,0x6666666666666666
  mov [spsave],rsp
  call %1
  call after
%endmacro
start:
  lea rsp,[sstktop]
  lea rax,[room]
  mov [RESP],rax
  mov al,1                      ; HELLO
  xor esi,esi
  mov ecx,1
  xor edx,edx
  call ask
  cmp dword [rply+4],1
  jne bad
  mov rsi,[rply+8]
  mov eax,9                     ; mmap: all of it, shared
  xor edi,edi
  mov edx,3
  mov r10d,1
  mov r8d,5
  xor r9d,r9d
  syscall
  cmp rax,-4096
  ja bad
  mov [base],rax
  lea rax,[ch_if]
  mov [t2chp],rax
  lea rax,[bs_tab]
  mov [BS],rax
next:
  mov dword [esc_at],0
  mov dword [esc_n],0
  mov dword [text_n],0
  mov dword [data_n],0
  lea rax,[data]
  mov [data_p],rax
  lea rsi,[cmdb]
  mov edx,16
  xor edi,edi
  call rd
  jc quit
  mov edx,[cmdb+8]
  cmp edx,DATA_MAX
  ja bad
  lea rsi,[data]
  mov byte [rsi+rdx],0
  xor edi,edi
  call rd
  jc quit
  mov eax,[cmdb]
  dec eax
  cmp eax,17
  jae quit
  lea rcx,[ops]
  movsxd rax,dword [rcx+rax*4]
  add rax,rcx
  jmp rax
ops: dd do_look-ops,do_up-ops,do_play-ops,do_rec-ops,do_poll-ops,do_off-ops,do_vars-ops,do_rd-ops,do_wr-ops
  dd do_cmd-ops,do_nosign-ops,do_hello-ops,do_turn-ops,do_mem-ops,do_clock-ops,do_put-ops,do_done-ops
quit:
  xor edi,edi
exit:
  mov eax,60
  syscall
gone:
  mov edi,3
  jmp exit
bad:
  mov edi,4
  jmp exit

do_look:
  sent snd_look
  jmp answer
do_hello:
  sent snd_hello
  jmp answer
do_up:
  sent snd_up
  jmp answer
do_play:
  mov eax,[cmdb+4]
  mov [esc_at],eax
  lea rsi,[data]
  mov ecx,[cmdb+8]
  shr ecx,2
  sent snd_play
  jmp answer
do_rec:
  mov eax,[cmdb+12]
  mov [esc_at],eax
  lea rdi,[room]
  mov ecx,ROOM_N/8
  mov rax,0x5A5A5A5A5A5A5A5A
  rep stosq
  lea rdi,[room]
  mov ecx,[cmdb+4]
  sent snd_rec
  xor ecx,ecx
  cmp dword [head],0
  jne .n
  mov ecx,[head+4]
  shl ecx,2
.n:
  mov [data_n],ecx
  lea rsi,[room]
  lea rdi,[data]
  mov [data_p],rdi
  push rcx
  rep movsb
  mov eax,[sndpk]
  stosd
  mov eax,[sndrms]
  stosd
  add dword [data_n],8
  pop rcx
  jrcxz .k
  lea rdi,[room]
  xor eax,eax
  mov ecx,ROOM_N
  rep stosb
.k:
  jmp answer
do_poll:
  mov eax,[cmdb+4]
  mov [left_n],eax
.l:
  mov ecx,[cmdb+12]
  jrcxz .p
  call t2_stall
.p:
  sent snd_poll
  cmp dword [head+24],0
  jne answer
  dec dword [left_n]
  jg .l
  jmp answer
do_turn:
  mov eax,[cmdb+4]
  mov [left_n],eax
.l:
  mov ecx,[cmdb+12]
  call t2_stall
  sent os_tick
  dec dword [left_n]
  jg .l
  jmp answer
do_mem:                         ; the data: four numbers of 8 bytes for each call
  mov eax,[cmdb+4]
  mov [fk_how],eax
  lea rax,[fk_pci]
  mov [t2pio+8],rax
  lea rdi,[fk_pages]
  mov ecx,TM_SIZE
  mov al,0x5A
  rep stosb
  sent real_mem
  cmp dword [head],0
  jne answer
  lea rdi,[fk_pages]
  cmp rax,rdi
  jne bad
  mov ecx,TM_SIZE
  xor eax,eax
  repe scasb
  jne bad
  jmp answer
do_put:
  lea rsi,[data]
  mov ecx,[cmdb+8]
  shr ecx,2
  sent stm_put
  jmp answer
do_done:
  sent stm_done
  jmp answer
do_clock:
  mov rax,[sndthn]
  mov [data],rax
  mov rax,[sndthf]
  mov [data+8],rax
  mov dword [data_n],16
  clc
  call after0
  jmp answer
cut:                            ; the firmware call never came back: xabort of fumeos, seen from here
  mov rsp,[spsave]
  stc
  call after0
  jmp answer
do_off:
  sent snd_off
  jmp answer
do_vars:                        ; the driver's memory and the room, one after the other
  lea rax,[snd_vars]
  mov [data_p],rax
  mov dword [data_n],vars_n
  clc
  call after0
  jmp answer
do_rd:
  mov esi,[cmdb+4]
  mov edi,[cmdb+12]
  sent snd_rd
  jmp answer
do_wr:
  mov esi,[cmdb+4]
  mov edi,[cmdb+12]
  mov ecx,[data]
  sent snd_wr
  jmp answer
do_cmd:
  mov eax,[cmdb+4]
  mov [fromdev],al
  mov eax,[cmdb+12]
  mov [yes_key],al
  lea rsi,[data]
  lea rdi,[inb]
  mov ecx,255
  rep movsb
  lea rsi,[inb]
  sent cmd_sound
  jmp answer
do_nosign:
  mov eax,[cmdb+4]
  mov [no_sign],al              ; the simulator hears of the sign, and when: operation 9 of the seam
  clc
  call after0
  jmp answer

after:                          ; what became of it -> [head]. Its caller's registers do not matter any more
  setc cl
  lea rdx,[rsp+8]
  cmp rdx,[spsave]
  jne .lost
  pushfq                        ; the direction flag is part of it
  pop rdx
  test edx,1<<10
  jnz .lost
  mov rdx,0x1111111111111111
  cmp rbx,rdx
  jne .lost
  mov rdx,0x2222222222222222
  cmp rbp,rdx
  jne .lost
  mov rdx,0x3333333333333333
  cmp r12,rdx
  jne .lost
  mov rdx,0x4444444444444444
  cmp r13,rdx
  jne .lost
  mov rdx,0x5555555555555555
  cmp r14,rdx
  jne .lost
  mov rdx,0x6666666666666666
  cmp r15,rdx
  jne .lost
  bt ecx,0
  jmp after0
.lost:
  cld
  bt ecx,0
  call after0
  mov dword [head+24],1
  ret
after0:
  setc cl
  movzx ecx,cl
  mov [head],ecx
  mov [head+4],eax
  mov dword [head+24],0
  mov dword [head+28],0
  ret
answer:
  mov eax,[snderr]
  mov [head+8],eax
  mov eax,[sndst]
  mov [head+12],eax
  mov eax,[text_n]
  mov [head+16],eax
  mov eax,[data_n]
  mov [head+20],eax
  lea rsi,[head]
  mov edx,32
  mov edi,1
  call wr
  lea rsi,[text]
  mov edx,[text_n]
  mov edi,1
  call wr
  mov rsi,[data_p]
  mov edx,[data_n]
  mov edi,1
  call wr
  jmp next

rd:                             ; edx bytes from edi to rsi. CF at the end of it
  test edx,edx
  jz .r
  xor eax,eax
  syscall
  test rax,rax
  jle .e
  add rsi,rax
  sub edx,eax
  jmp rd
.e:
  stc
.r: ret
wr:                             ; edx bytes from rsi to edi. CF if nobody takes them
  test edx,edx
  jz .r
  mov eax,1
  syscall
  test rax,rax
  jle .e
  add rsi,rax
  sub edx,eax
  jmp wr
.e:
  stc
.r: ret

; ---- the machine: everything is asked of the simulator ----
ask:                            ; al = operation, esi = place, ecx = A, edx = B -> [rply]. CF if refused. Preserves all
  push rax
  push rcx
  push rdx
  push rsi
  push rdi
  push r11
  mov [req],al
  mov [req+1],sil
  mov [req+4],ecx
  mov [req+8],edx
  mov dword [req+12],0
  mov ax,[reqno]
  mov [req+2],ax
  inc word [reqno]
  lea rsi,[req]
  mov edx,16
  mov edi,3
  call wr
  jc gone
  lea rsi,[rply]
  mov edx,16
  mov edi,4
  call rd
  jc gone
  mov al,[req]
  cmp al,[rply]
  jne bad
  mov ax,[req+2]
  cmp ax,[rply+2]
  jne bad
  cmp byte [rply+1],1
  ja bad
  cmc                           ; 1: refused
  cmp byte [rply+1],0
  je .ok
  stc
.ok:
  pop r11
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rax
  ret

t2_rd32:
  push rcx
  push rdx
  mov ecx,edi
  xor edx,edx
  mov eax,2
  call ask
  mov eax,[rply+4]
  jnc .r
  mov eax,-1
.r:
  pop rdx
  pop rcx
  ret
t2_wr32:
  push rax
  push rcx
  push rdx
  mov edx,ecx
  mov ecx,edi
  mov eax,3
  call ask
  pop rdx
  pop rcx
  pop rax
  ret
t2_alloc:
  push rcx
  push rsi
  mov ecx,esi
  mov esi,edi
  xor edx,edx
  mov eax,4
  call ask
  mov eax,[rply+4]
  mov rdx,[rply+8]
  jc .r
  add rax,[base]
  clc
.r:
  pop rsi
  pop rcx
  ret
t2_free:
  push rax
  push rcx
  push rdx
  push rsi
  mov rcx,rsi
  sub rcx,[base]
  xor esi,esi
  xor edx,edx
  mov eax,5
  call ask
  pop rsi
  pop rdx
  pop rcx
  pop rax
  ret
t2_stall:
  push rax
  push rdx
  push rsi
  xor esi,esi
  xor edx,edx
  mov eax,6
  call ask
  cmp dword [rply+4],2
  je cut
  pop rsi
  pop rdx
  pop rax
  ret
t2_now:
  mov eax,7
  jmp ask0
t2_who:
  mov eax,8
ask0:
  push rcx
  push rdx
  push rsi
  xor ecx,ecx
  xor edx,edx
  xor esi,esi
  call ask
  mov rax,[rply+8]
  pop rsi
  pop rdx
  pop rcx
  ret
t2_mark:                        ; rsi = 0: read it
  push rcx
  push rdx
  push rsi
  mov ecx,esi
  xor esi,esi
  xor edx,edx
  mov eax,10
  call ask
  mov eax,[rply+8]
  pop rsi
  pop rdx
  pop rcx
  ret
t2_tell:
  ret

; ---- the firmware's driver of the channel, and its level ----
tc_mem:
  push rcx
  push rdx
  push rsi
  mov ecx,TM_SIZE
  xor esi,esi
  xor edx,edx
  mov eax,4
  call ask
  mov eax,[rply+4]
  jc .r
  add rax,[base]
  clc
.r:
  pop rsi
  pop rdx
  pop rcx
  ret
align 8, db 0
ch_if: dq 0,0,ch_create,ch_submit,ch_poll,ch_destroy,ch_flush
bs_tab: dq 0,0,0,tpl_up,tpl_down,fk_alloc,fk_free        ; at 24, 32, 40, 48
tpl_up:
  mov eax,1
  jmp tpl
tpl_down:
  xor eax,eax
tpl:                            ; cl = the level
  lea r10,[rsp+8]
  test r10,15
  jnz crooked
  push rbx
  push rsi
  push rdi
  push r10
  mov edx,eax
  movzx ecx,cl
  xor esi,esi
  mov [tpl_now],ecx
  mov eax,12
  call ask
  cmp dword [rply+4],2
  je cut
  mov rax,[rply+8]
  pop r10
  jmp spoil
crooked:
  mov edi,5
  jmp exit
ch_create:
  mov eax,0x10
  jmp chan
ch_submit:
  mov eax,0x18
  jmp chan
ch_poll:
  mov eax,0x20
  jmp chan
ch_destroy:
  mov eax,0x28
  jmp chan
ch_flush:
  mov eax,0x30
chan:                           ; eax = which: what was passed goes into the first page of the file
  lea r10,[rsp+8]
  test r10,15
  jnz crooked
  push rbx
  push rsi
  push rdi
  push r10
  lea r11,[ch_if]
  cmp rcx,r11
  jne bad
  mov rdi,[base]
  mov [rdi],rcx
  mov [rdi+8],rdx
  mov [rdi+16],r8
  mov [rdi+24],r9
  mov r11,[r10+32]
  mov [rdi+32],r11
  mov r11,[r10+40]
  mov [rdi+40],r11
  mov r11,[r10+48]
  mov [rdi+48],r11
  mov ebx,eax
  cmp ebx,0x18
  je .buf
  ja .go
  xor ecx,ecx                   ; the name
.c:
  mov al,[rdx+rcx]
  mov [rdi+rcx+64],al
  inc ecx
  cmp ecx,64
  jae .go
  test al,al
  jnz .c
  jmp .go
.buf:
  sub r9,rdi
  mov [rdi+24],r9
.go:
  push r9
  push r8
  mov ecx,ebx
  xor edx,edx
  xor esi,esi
  mov eax,11
  call ask
  cmp dword [rply+4],2
  je cut
  pop r8
  pop r9
  mov rdi,[base]
  cmp dword [rply+4],1
  jne .d
  mov rax,[rdi+128]
  mov rcx,[r10+32]
  cmp ebx,0x10
  jne .p
  mov [rcx],rax
  jmp .d
.p:
  mov [r8],rax
  mov rax,[rdi+136]
  mov [r9],rax
  mov rax,[rdi+144]
  mov [rcx],rax
  mov rcx,[r10+40]
  mov rax,[rdi+152]
  mov [rcx],rax
.d:
  mov rax,[rply+8]
  pop r10
spoil:                          ; r10 = the caller's stack at the call: the 32 bytes there are ours, and these registers
  mov rcx,0xDEADBEEFCAFE0001
  mov [r10],rcx
  mov [r10+8],rcx
  mov [r10+16],rcx
  mov [r10+24],rcx
  movq xmm0,rcx
  movq xmm1,rcx
  movq xmm2,rcx
  movq xmm3,rcx
  movq xmm4,rcx
  movq xmm5,rcx
  mov rdx,rcx
  mov r8,rcx
  mov r9,rcx
  mov r11,rcx
  pop rdi
  pop rsi
  pop rbx
  mov r10,rcx
  ret

; ---- made-up firmware calls for tc_mem. [fk_how]: 0 good, 1 no memory, 2 Map refuses, 3 it maps elsewhere, 4 less than asked for,
; 5 elsewhere if the length is not whole pages, 6 the same, only towards the T2, 7 only from it ----
%macro fake 1                   ; its number; then the log has it, and rbx = [fk_how]
  lea r10,[rsp+8]
  test r10,15
  jnz crooked
  push rbx
  push rsi
  push rdi
  mov ebx,[fk_how]
  mov esi,[data_n]
  lea rdi,[data]
  add rdi,rsi
  add dword [data_n],32
  mov qword [rdi],%1
%endmacro
fk_alloc:                       ; how, kind of memory, pages, place for the address, which holds the limit
  fake 1
  mov [rdi+8],rdx
  mov [rdi+16],r8
  mov rax,[r9]
  mov [rdi+24],rax
  mov eax,1
  cmp ebx,1
  je spoil
  lea rax,[fk_pages]
  mov [r9],rax
  xor eax,eax
  jmp spoil
fk_free:                        ; address, pages
  fake 2
  mov [rdi+8],rdx
  lea rax,[fk_pages]
  sub rcx,rax
  mov [rdi+16],rcx
  xor eax,eax
  jmp spoil
fk_pci: times 9 dq 0
  dq fk_map,fk_unmap            ; at 72 and 80
fk_map:                         ; this, operation, address, place for the length; for the T2's address; for the mapping
  fake 3
  mov [rdi+8],rdx
  lea rax,[fk_pages]
  mov rcx,r8
  sub rcx,rax
  mov [rdi+16],rcx
  mov rax,[r9]
  mov [rdi+24],rax
  mov eax,1
  cmp ebx,2
  je spoil
  cmp ebx,4
  jne .n
  dec qword [r9]
.n:
  cmp ebx,3
  je .else
  cmp ebx,5
  jb .as
  je .part
  cmp ebx,6
  sete al                       ; towards the T2 it is asked for operation 1
  cmp al,dl
  jne .as
.part:
  test dword [r9],4095
  jz .as
.else:
  add r8,0x100000
.as:
  mov rcx,[r10+32]
  mov [rcx],r8
  mov rcx,[r10+40]
  mov qword [rcx],0x4D41
  xor eax,eax
  jmp spoil
fk_unmap:                       ; this, mapping
  fake 4
  mov [rdi+8],rdx
  mov eax,[tpl_now]
  mov [rdi+16],rax
  xor eax,eax
  jmp spoil

; ---- the screen and the keyboard ----
snd_key:                        ; Esc at the poll asked for
  push rax
  mov eax,[esc_n]
  inc eax
  mov [esc_n],eax
  cmp eax,[esc_at]
  pop rax
  jne .no
  clc
  ret
.no:
  stc
  ret
snd_ask:
  cmp byte [yes_key],'y'
  jne .no
  print `y\n`
  clc
  ret
.no:
  print `no\n`
  stc
  ret
snd_sign:
  push rsi
  test rsi,rsi
  jz .off
  cmp byte [no_sign],0
  jne .no
  call .tell
  print `<mic on>`
  pop rsi
  clc
  ret
.off:
  call .tell
  print `<mic off>`
  pop rsi
  clc
  ret
.no:
  pop rsi
  stc
  ret
.tell:                          ; rsi = 1 or 0
  push rax
  push rcx
  push rdx
  push rsi
  mov ecx,esi
  xor esi,esi
  xor edx,edx
  mov eax,9
  call ask
  pop rsi
  pop rdx
  pop rcx
  pop rax
  ret
flush:
  ret
outc:                           ; al. Preserves all
  push rcx
  push rdx
  mov ecx,[text_n]
  cmp ecx,TEXT_MAX
  jae .r
  lea rdx,[text]
  mov [rdx+rcx],al
  inc dword [text_n]
.r:
  pop rdx
  pop rcx
  ret
puts:                           ; rsi = asciz
  push rax
  push rsi
.l:
  lodsb
  test al,al
  jz .e
  call outc
  jmp .l
.e:
  pop rsi
  pop rax
  ret
putdec:                         ; eax
  push rax
  push rcx
  push rdx
  mov ecx,10
  xor edx,edx
  div ecx
  test eax,eax
  jz .d
  call putdec
.d:
  lea eax,[rdx+'0']
  call outc
  pop rdx
  pop rcx
  pop rax
  ret
puthex64:
  push rax
  shr rax,32
  call puthex32
  pop rax
puthex32:
  push rax
  shr eax,16
  call puthex16
  pop rax
puthex16:
  push rax
  shr eax,8
  call puthexb
  pop rax
puthexb:
  push rax
  shr eax,4
  call .d
  pop rax
.d:
  push rax
  and eax,15
  add eax,'0'
  cmp eax,'9'
  jbe .o
  add eax,7
.o:
  call outc
  pop rax
  ret

%include "t2.inc"
%include "t2chan.inc"
%include "sound.inc"
%include "stream.inc"
bcm_poll:                       ; for os_tick: the network is not here
  ret
%define PciMap 72
%define PciUnmap 80
%define FreePages 48
%include "parts.inc"
align 16, db 0
fsize equ $-$$
absolute $
alignb 16
cmdb: resb 16
head: resb 32
req: resb 16
rply: resb 16
reqno: resd 1
tpl_now: resd 1
fk_how: resd 1
osticks: resd 1
esc_at: resd 1
esc_n: resd 1
text_n: resd 1
data_n: resd 1
left_n: resd 1
alignb 8
data_p: resq 1
base: resq 1
spsave: resq 1
RESP: resq 1
BS: resq 1
fromdev: resb 1
yes_key: resb 1
no_sign: resb 1
muted: resb 1
inb: resb 256
%include "sound_bss.inc"
room: resb ROOM_N
vars_n equ $-snd_vars
alignb 16
data: resb DATA_MAX+16
text: resb TEXT_MAX
alignb 8
t2pio: resq 3                   ; what tc_mem of fumeos uses
t2ap: resq 2*4
t2aq: resq 4
t2mp: resq 1
t2tmp: resq 1
alignb 4096
fk_pages: resb TM_SIZE
alignb 16
sstk: resb SSTACK
sstktop:
