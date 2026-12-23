; ---- the T2 chip: the machine, the one gate to it, mailbox, queues, messages ----
; Written from docs/t2-audio.md; the sections named here are its. Nothing of this has run on a Mac.
; Polling only, all in the foreground, nothing called from an event. Audio itself is in sound.inc.
; What the T2 sends is copied first, then checked, then used: it may say anything.
;
; The memory given to the T2 is never freed (it goes on knowing the addresses), so nothing it may
; still write to is ever used for something else. Before the first address is given, it is freed.
; However a session ends, the T2 can write nowhere afterwards by function 3: that is no bus master any more.

SE_ARM     equ 1                ; [snderr]
SE_NONE    equ 2
SE_BUSY    equ 3
SE_UNKNOWN equ 4
SE_STATE   equ 5
SE_MEM     equ 6
SE_MBOX    equ 7
SE_VER     equ 8
SE_CMD     equ 9
SE_SYNC    equ 10
SE_ALIVE   equ 11
SE_MSG     equ 12
SE_STATUS  equ 13
SE_BAD     equ 14
SE_DEV     equ 15
SE_FORMAT  equ 16
SE_NOTS    equ 17
SE_LATE    equ 18
SE_CLOCK   equ 19
SE_LONG    equ 20
SE_RANGE   equ 21
SE_CHAN    equ 22               ; the shared way (17, t2chan.inc)
SE_LIMIT   equ 23

SS_NEW  equ 0                   ; [sndst]
SS_UP   equ 1
SS_PLAY equ 2
SS_REC  equ 3
SS_OFF  equ 4
SS_DEAD equ 5

%ifndef ARM
T2_C0 equ 0x00                  ; places: configuration of functions 0, 1, 3
T2_C1 equ 0x10
T2_C3 equ 0x30
T2_DB equ 0x12                  ; function 1: doorbells; mailbox and time
T2_MB equ 0x14
T2_SM equ 0x32                  ; function 3: shared memory; the words that say where
T2_SW equ 0x34

T2_BELL  equ 0x44000
T2_THI   equ 0xC000             ; the time
T2_TLO   equ 0xC008
T2_WIN   equ 0x400000           ; the shared memory's window
T2_TABN  equ 0xED680            ; the buffer table
T2_DEVN  equ 48620              ; a device in it
T2_CAP   equ 838860             ; THE CAP: no sample goes to the speaker above one tenth of full scale, -20 dBFS.
                                ; A constant, on purpose: there is no variable, no command and no option for it

TM_CFG equ 0                    ; the block, 46 pages
TM_CQ0 equ 0x1000
TM_SQ1 equ 0x2000
TM_CQ2 equ 0x3000
TM_SQ3 equ 0x4000
TM_SQ4 equ 0x5000
TM_OUT equ 0x6000
TM_IN  equ 0x1A000
TM_SIZE equ 0x2E000

MS equ 1000000                  ; nanoseconds

%macro t2rd 2                   ; place, offset -> eax. Clobbers rsi rdi
  mov edi,%2
  mov esi,%1
  call snd_rd
%endmacro
%macro t2wr 3                   ; place, offset, value. Clobbers rsi rdi rcx
  mov ecx,%3
  mov edi,%2
  mov esi,%1
  call snd_wr
%endmacro

%macro t2save 0
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
%endmacro
%macro t2back 0
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rdx
  pop rcx
%endmacro

; ---- the one gate (10.1) ----
; snd_rd and snd_wr are the only routines that reach the T2: sg_rd is snd_rd without the
; punishment, for the look. A place that is not in the list ends the session.
snd_rd:                         ; rsi = place, rdi = offset -> eax. CF if refused. Preserves the rest
  call sg_rd
  jnc .r
  mov eax,SE_RANGE
  call t2_die
  or eax,-1
  stc
.r: ret

sg_rd:                          ; the same, but nothing happens if it is refused
  call sg_rok
  jc .no
  call t2_rd32
  jc .no
  ret
.no:
  or eax,-1
  stc
  ret

sg_rok:                         ; may this be read? CF if not. Preserves all
  push rax
  cmp byte [t2ses],2            ; the session is over: not at all any more
  je .no
  test edi,3
  jnz .no
  mov rax,rdi
  shr rax,32
  jnz .no
  cmp rsi,T2_MB                 ; the shared way: the mailbox and the time are the firmware's, not even read
  jne .own
  cmp byte [t2way],2
  je .no
.own:
  cmp rsi,T2_C0
  je .c0
  cmp rsi,T2_C1
  je .c
  cmp rsi,T2_C3
  je .c
  cmp rsi,T2_MB
  je .mb
  cmp byte [t2ses],1            ; the rest only in a session
  jne .no
  cmp rsi,T2_SW
  je .sw
  cmp rsi,T2_SM
  jne .no
  cmp byte [t2tabk],0           ; the table, once we know where it is
  je .no
  mov eax,edi
  sub eax,[t2tab]
  jb .no
  cmp eax,T2_TABN
  jae .no
  jmp .ok
.c0:                            ; the SSD: who it is, and may it master the bus. Nothing else, ever
  cmp edi,4
  ja .no
  jmp .ok
.c:
  cmp edi,0xFC
  ja .no
  jmp .ok
.sw:
  cmp edi,0xC000
  je .ok
  cmp edi,0xC004
  je .ok
  cmp edi,0xC008
  je .ok
  jmp .no
.mb:
  cmp edi,0x108
  je .ok
  cmp edi,T2_THI
  je .ok
  cmp edi,T2_TLO
  je .ok
  cmp byte [t2ses],1            ; reading a reply takes it away: only our own
  jne .no
  cmp edi,0x810
  jb .no
  cmp edi,0x81C
  ja .no
.ok:
  pop rax
  clc
  ret
.no:
  pop rax
  stc
  ret

snd_wr:                         ; rsi = place, rdi = offset, ecx = value. CF if refused. Preserves all
  push rcx
  call sg_wok
  jc .no
  call t2_wr32
  jc .no
  pop rcx
  ret
.no:
  push rax
  mov eax,SE_RANGE
  call t2_die
  pop rax
  pop rcx
  stc
  ret

sg_wok:                         ; may this be written? CF if not. For the speaker ecx comes back limited
  push rax
  push rdx
  cmp byte [t2wrt],0
  je .no
  cmp byte [t2ses],2
  je .no
  test edi,3
  jnz .no
  mov rax,rdi
  shr rax,32
  jnz .no
  cmp byte [t2way],2            ; the shared way: function 1 is the firmware's, all of it
  jne .own
  cmp rsi,T2_C1
  je .no
  cmp rsi,T2_DB
  je .no
  cmp rsi,T2_MB
  je .no
.own:
  cmp rsi,T2_C1
  je .cfg
  cmp rsi,T2_C3
  je .cfg
  cmp byte [t2ses],1
  jne .no
  cmp rsi,T2_SM
  je .sm
  cmp rsi,T2_DB
  je .db
  cmp rsi,T2_MB
  jne .no
  cmp edi,T2_THI
  je .ok
  cmp edi,T2_TLO
  je .ok
  cmp edi,0x820
  jb .no
  cmp edi,0x82C
  ja .no
  jmp .ok
.db:
  cmp edi,T2_BELL
  jb .no
  cmp edi,T2_BELL+4*4
  ja .no
  jmp .ok
.cfg:                           ; the command register: only to set bits 1 and 2, and at the end to clear them
  cmp edi,4
  jne .no
  call t2_rd32
  jc .no
  mov edx,eax
  xor eax,ecx
  movzx eax,ax
  test eax,~6
  jnz .no
  test eax,ecx                  ; is something set? In the shared way bus master of function 3 only for a recording
  jz .clear
  test al,4
  jz .clear
  cmp byte [t2way],2
  jne .clear
  cmp byte [t2bmok],0
  je .no
.clear:
  test eax,edx                  ; is something cleared?
  jz .ok
  cmp byte [t2putb],0           ; only t2_cmdb may
  je .no
  jmp .ok
.sm:
  mov eax,edi
  sub eax,[t2spk]
  jb .mic
  cmp eax,[t2spkn]
  jae .mic
  test ecx,ecx                  ; silence: always
  jz .ok
  cmp dword [sndst],SS_PLAY
  jne .no
  push rcx
  xor edx,edx
  mov ecx,24
  div ecx
  pop rcx
  cmp edx,2*4                   ; the tweeters get nothing
  je .mute
  cmp edx,5*4
  je .mute
  cmp ecx,T2_CAP
  jle .lo
  mov ecx,T2_CAP
.lo:
  cmp ecx,-T2_CAP
  jge .ok
  mov ecx,-T2_CAP
  jmp .ok
.mute:
  xor ecx,ecx
  jmp .ok
.mic:                           ; the microphone's entry: name, counts, the ring of input stream 0
  cmp byte [t2clr],0
  jne .clr
  cmp byte [t2micw],0
  je .no
  cmp byte [t2tabk],0
  je .no
  mov eax,[t2tab]
  add eax,12                    ; the number of devices
  cmp edi,eax
  je .ok
  cmp dword [t2mic],0
  je .no
  mov eax,edi
  sub eax,[t2mic]
  jb .no
  cmp eax,132+20
  jae .no
  jmp .ok
.clr:                           ; sd_stale: any entry's number of input streams and its input stream 0, to 0 only
  cmp byte [t2tabk],0
  je .no
  mov eax,edi
  sub eax,[t2tab]
  sub eax,16
  jb .no
  push rcx
  xor edx,edx
  mov ecx,T2_DEVN
  div ecx
  pop rcx
  cmp eax,20
  jae .no
  sub edx,128
  jz .cnt
  cmp edx,4
  jb .no
  cmp edx,24
  jae .no
  test ecx,ecx
  jnz .no
  jmp .ok
.cnt:
  call t2_rd32
  jc .no
  xor al,al                     ; the number of output streams beside it stays
  cmp eax,ecx
  jne .no
.ok:
  pop rdx
  pop rax
  clc
  ret
.no:
  pop rdx
  pop rax
  stc
  ret

snd_err:                        ; eax = why: remembered, if it is the first reason. Preserves all
  cmp dword [snderr],0
  jne .r
  mov [snderr],eax
.r: ret

t2_die:                         ; eax = why. If a session was begun: silence, the stop value, nothing more.
  pushall                       ; Nothing is freed. Preserves all
  call snd_err
  cmp byte [t2dyg],0
  jne .r
  cmp byte [t2ses],1
  jne .r
  mov byte [t2dyg],1
  mov ebx,eax
  cmp byte [t2way],2
  jne .own
  call tc_limit
  call snd_hush
  call t2_plead
  call tc_down                  ; the state and the mark too
  jmp .end
.own:
  call snd_hush                 ; the ring, if there is something in it
  call t2_plead
  call t2_stopv
  mov dword [sndst],SS_DEAD
  movzx esi,byte [sndbeg]       ; for a version of fumeos started from this one
  lea esi,[rsi*4+3]
  call t2_mset
.end:
  mov byte [t2dyg],0
.r:
  popall
  ret

t2_plead:                       ; ebx = why it ends. If a device runs, or may: STOP_IO and access off, once, not
  cmp ebx,SE_MBOX               ; waiting for more than half a second each. What goes wrong here changes nothing.
  je .r                         ; Not if the queues are out of step
  cmp ebx,SE_SYNC
  je .r
  cmp byte [tcstop],0
  jne .r
  cmp byte [t2q2],0
  je .r
  mov rsi,[sndio]
  test rsi,rsi
  jz .was
  mov qword [sndio],0
  mov byte [sndhlt],1
  mov ecx,2
  call t2_new
  mov ecx,21
  call t2_call
  jc .acc
  cmp dword [t2rst],0
  jne .acc
  mov byte [sndhlt],0
  mov byte [sndbeg],0           ; surely stopped: the sign may go
  jmp .acc
.was:
  cmp byte [sndhlt],0           ; STOP_IO was sent, and not answered well
  jne .acc
  cmp byte [t2way],2            ; the shared way: this session may end in good order, and then access must be off
  jne .r
  cmp byte [t2acc],0
  je .r
.acc:
  xor esi,esi
  mov ecx,32
  call t2_new
  mov ecx,29
  call t2_call
  jc .un
  print `[access off: status `
  mov eax,[t2rst]
  call puthex32
  print `]\n`
  cmp dword [t2rst],0           ; it may also refuse
  je .r
.un:
  mov byte [t2unan],1
.r: ret

t2_mset:                        ; esi = the mark to leave, bits 0-2; the others stay (17.6). CF: no memory
  or esi,[t2mkhi]
  jmp t2_mark

t2_stopv:                       ; the last thing the T2 hears
  t2wr T2_MB,T2_TLO,0xFFFFFFFE
  t2wr T2_MB,T2_THI,0xFFFFFFFF
  mov byte [t2ses],3            ; nothing but the command registers any more
  call t2_cmdb
  mov byte [t2ses],2
  mov byte [t2wrt],0
  ret

t2_cmdb:                        ; the command registers: clear what we set (bits 1, 2), and bus master of function 3
  mov byte [t2putb],1           ; in any case. If that is all it does, the T2 cannot reach this Mac's memory by it
  mov esi,T2_C1
  mov edx,[t2c1]
  call .one
  mov esi,T2_C3
  mov edx,[t2c3]
  and edx,~4
  call .one
  mov byte [t2putb],0
  ret
.one:                           ; esi = place, edx = what was there, and bit 16; 0: we never changed it
  bt edx,16
  jnc .r
  mov edi,4
  call sg_rd
  jc .r
  movzx eax,ax
  cmp eax,0xFFFF                ; gone
  je .r
  or edx,~6
  and edx,eax
  cmp edx,eax
  je .r
  mov ecx,edx
  jmp snd_wr
.r: ret

t2_over:                        ; rbx = since when, rax = nanoseconds: CF if they are over, or snd_off's time is.
  push rcx                      ; Clobbers rax
  mov rcx,rax
  call t2_now
  cmp qword [t2end],0
  je .n
  cmp [t2end],rax
  jb .r
.n:
  sub rax,rbx
  cmp rcx,rax
.r:
  pop rcx
  ret

; ---- time and mailbox (3) ----
t2_tick:                        ; the time for the T2, every 100 ms. Preserves all but rax
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  call t2_now
  mov r8,rax
  mov rdx,[t2last]
  cmp byte [t2way],2            ; the shared way: only how long nobody looked. The time is not ours to tell
  je .gap
  test rdx,rdx
  jz .w
  sub rax,rdx
  cmp rax,100*MS
  jb .r
  xor edx,edx
  mov ecx,1000
  div rcx
  mov ecx,-1
  cmp rax,rcx
  cmova rax,rcx
  cmp eax,[sndgap]
  jbe .w
  mov [sndgap],eax
.w:
  mov [t2last],r8
  t2rd T2_MB,T2_TLO
  t2wr T2_MB,T2_TLO,r8d
  shr r8,32
  t2wr T2_MB,T2_THI,r8d
  jmp .r
.gap:
  mov [t2last],r8
  test rdx,rdx
  jz .r
  sub rax,rdx
  xor edx,edx
  mov ecx,1000
  div rcx
  mov ecx,-1
  cmp rax,rcx
  cmova rax,rcx
  cmp eax,[sndgap]
  jbe .r
  mov [sndgap],eax
.r:
  pop r8
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  ret

t2_mcnt:                        ; -> eax = replies waiting. CF if it could not be read
  t2rd T2_MB,0x108
  jc .r
  shr eax,20
  and eax,15                    ; clears CF
.r: ret

t2_mbox:                        ; rax = message -> rax = the reply. CF: the session is over
  push rbx
  push r12
  push r13
  mov rbx,rax
  call t2_mcnt
  jc .dead
  test eax,eax
  jnz .bad                      ; a reply nobody asked for
  t2wr T2_MB,0x820,ebx
  shr rbx,32
  t2wr T2_MB,0x824,ebx
  t2wr T2_MB,0x828,0
  t2wr T2_MB,0x82C,0
  call t2_now
  mov r12,rax
.l:
  cmp byte [t2ses],1
  jne .dead
  call t2_mcnt
  jc .dead
  mov r13d,eax
  test eax,eax
  jnz .got
  call t2_now
  sub rax,r12
  cmp rax,1000*MS
  ja .bad
  call t2_tick
  mov ecx,100
  call t2_stall
  jmp .l
.got:                           ; all of them, in order; the last one counts
  t2rd T2_MB,0x810
  mov ebx,eax
  t2rd T2_MB,0x814
  shl rax,32
  or rbx,rax
  t2rd T2_MB,0x818
  t2rd T2_MB,0x81C
  jc .dead
  dec r13d
  jnz .got
  mov rax,rbx
  clc
  jmp .r
.bad:
  mov eax,SE_MBOX
  call t2_die
.dead:
  stc
.r:
  pop r13
  pop r12
  pop rbx
  ret

t2_mreg:                        ; ecx = queue, edx = elements, r8d = its completion queue, r9d = place in the
  mov rdi,[t2mem]               ; block, r10d = bytes, r11 = kind of message: a queue made by mailbox
  mov [rdi],cx
  mov [rdi+2],dx
  mov [rdi+4],r8w
  mov word [rdi+6],0
  mov eax,r9d
  add rax,[t2dma]
  mov [rdi+8],rax
  mov eax,r10d
  mov [rdi+16],rax
  mfence
  mov rax,[t2dma]
  or rax,r11
  call t2_mbox
  jc .r
  shr rax,58
  cmp eax,0x0B
  je .r
  mov eax,SE_MBOX
  call t2_die
  stc
.r: ret

; ---- queues (4) ----
t2_poll:                        ; time, receive, answer. CF if there is no session. Preserves all
  pushall
  cmp byte [t2ses],1
  jne .no
  call t2_tick
  cmp byte [t2way],2
  je .shared
  cmp byte [t2q0],0
  je .r
  xor ebx,ebx
  call t2_cq
  jc .no
  cmp byte [t2q2],0
  je .r
  mov ebx,1
  call t2_cq
  jc .no
  cmp byte [t2rdb],0
  je .o
  mov byte [t2rdb],0
  mfence
  t2wr T2_DB,T2_BELL+4*4,[t2t+8]
  jmp .o
.shared:
  cmp byte [t2q2],0
  je .r
  call tc_poll
  jc .no
.o:
  call t2_owed
.r:
  cmp byte [t2ses],1
  jne .no
  popall
  clc
  ret
.no:
  popall
  stc
  ret

t2_cq:                          ; ebx = 0: completion queue 0, 1: number 2. CF: the session is over
  lea r12,[t2ci]
  lea r12,[r12+rbx*4]
  mov r13,[t2mem]
  mov r14d,32
  add r13,TM_CQ0
  test ebx,ebx
  jz .q
  add r13,TM_CQ2-TM_CQ0
  mov r14d,128
.q:
  xor r15d,r15d                 ; once around at most, whatever it writes meanwhile
.l:
  cmp r15d,r14d
  jae .d
  mov eax,[r12]
  lea rax,[rax+rax*2]
  lea rsi,[r13+rax*8]
  test byte [rsi+23],0x80
  jz .d
  lfence
  mov rax,[rsi+8]
  mov [t2cn],rax
  movzx eax,word [rsi+16]
  mov [t2cq],eax
  movzx eax,word [rsi+18]
  mov [t2cx],eax
  movzx eax,word [rsi+20]
  mov [t2cs],eax
  mov word [rsi+22],0
  mov eax,[r12]
  inc eax
  cmp eax,r14d
  jb .n
  xor eax,eax
.n:
  mov [r12],eax
  inc r15d
  call t2_done
  jnc .l
  ret
.d:
  test r15d,r15d
  jz .ok
  mfence
  mov edi,T2_BELL
  lea edi,[rdi+rbx*8]           ; queue 0 or 2
  mov ecx,[r12]
  mov esi,T2_DB
  jmp snd_wr
.ok:
  clc
  ret

t2_done:                        ; one completion, in [t2cn]... CF: the session is over
  push r12
  mov eax,[t2cq]
  xor r12d,r12d                 ; which of ours: queue 1 in completion queue 0, 3 and 4 in number 2
  test ebx,ebx
  jnz .a
  cmp eax,1
  jne .bad
  jmp .h
.a:
  lea r12d,[rax-2]
  cmp eax,3
  je .h
  cmp eax,4
  jne .bad
.h:
  lea rdx,[t2h]
  lea rcx,[t2t]
  mov eax,[rdx+r12*4]
  cmp eax,[rcx+r12*4]           ; nothing is out
  je .bad
  cmp eax,[t2cx]                ; in order, always
  jne .bad
  mov ecx,eax
  inc eax
  lea rsi,[t2qn]
  cmp eax,[rsi+r12*4]
  jb .w
  xor eax,eax
.w:
  mov [rdx+r12*4],eax
  test r12d,r12d
  jz .cmd
  mov eax,[t2cs]
  test eax,eax
  jz .st
  inc dword [t2lost]
  cmp byte [t2clos],0           ; closing: they come back unused. Otherwise a message was lost, or half of it
  je .fail
.st:
  cmp r12d,2
  jne .ok
  lea rdx,[t2inb]
  mov r12d,[rdx+rcx*4]          ; its buffer
  cmp dword [t2cs],0
  jne .again
  mov rcx,[t2cn]
  cmp rcx,4096
  ja .sense
  mov [t2rxn],ecx
  mov esi,r12d
  shl esi,12
  add rsi,TM_IN
  add rsi,[t2mem]
  lea rdi,[t2rx]
  rep movsb
  call t2_msg
  jc .sense
.again:
  cmp byte [t2clos],0
  jne .ok
  mov eax,r12d
  call t2_offer
.ok:
  clc
  jmp .r
.cmd:
  mov eax,[t2cs]
  mov [t2cst],eax
  mov byte [t2cdn],1
  jmp .ok
.fail:
  mov [sndsts],eax
  mov eax,SE_CMD
  jmp .die
.sense:
  mov eax,SE_BAD
  jmp .die
.bad:
  mov eax,SE_SYNC
.die:
  call t2_die
  stc
.r:
  pop r12
  ret
t2qn: dd 32,21,21

t2_elem:                        ; edx = 1 or 2 (queue 3 or 4), rcx = bytes, eax = place of the buffer in the
  push rdi                      ; block: the next element of that queue. The caller knows that there is one
  push rsi
  lea rsi,[t2t]
  cmp byte [t2way],2
  jne .own
  add rax,[t2mem]               ; the firmware's driver fills its own ring
  call tc_submit
  jmp .n
.own:
  mov edi,[rsi+rdx*4]
  shl edi,5
  add rdi,[t2mem]
  add rdi,TM_SQ3
  cmp edx,2
  jne .q
  add rdi,TM_SQ4-TM_SQ3
.q:
  add rax,[t2dma]
  mov [rdi],rcx
  mov [rdi+8],rax
  xor eax,eax
  mov [rdi+16],rax
  mov [rdi+24],rax
.n:
  mov eax,[rsi+rdx*4]
  inc eax
  cmp eax,21
  jb .w
  xor eax,eax
.w:
  mov [rsi+rdx*4],eax
  pop rsi
  pop rdi
  ret

t2_offer:                       ; eax = buffer: offer it for receiving. The doorbell comes later
  mov ecx,[t2t+8]
  lea rdx,[t2inb]
  mov [rdx+rcx*4],eax
  shl eax,12
  add eax,TM_IN
  mov edx,2
  mov ecx,4096
  call t2_elem
  mov byte [t2rdb],1
  ret

t2_out:                         ; -> eax = messages on their way out
  mov eax,[t2t+4]
  sub eax,[t2h+4]
  jns .r
  add eax,21
.r: ret

t2_put:                         ; rsi = message, ecx = length, at most 4096. CF if there is no room. Preserves
  push rax                      ; all
  push rcx
  push rdx
  push rsi
  push rdi
  cmp byte [t2clos],0
  jne .no
  call t2_out
  cmp eax,20
  jae .no
  mov eax,[t2ob]
  shl eax,12
  add eax,TM_OUT
  mov rdi,[t2mem]
  add rdi,rax
  push rcx
  rep movsb
  pop rcx
  mov edx,1
  call t2_elem
  mov eax,[t2ob]
  inc eax
  cmp eax,20
  jb .w
  xor eax,eax
.w:
  mov [t2ob],eax
  cmp byte [t2way],2            ; CF clear
  je .r
  mfence
  t2wr T2_DB,T2_BELL+3*4,[t2t+4]
  jmp .r
.no:
  stc
.r:
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rax
  ret

t2_cmd:                         ; [t2cb] = a command for the command queue: done. CF: the session is over
  push rbx
  mov eax,[t2t]                 ; one at a time: there is always room
  mov edi,eax
  shl edi,6
  add rdi,[t2mem]
  add rdi,TM_SQ1
  lea rsi,[t2cb]
  mov ecx,8
  rep movsq
  inc eax
  and eax,31
  mov [t2t],eax
  mov byte [t2cdn],0
  mfence
  t2wr T2_DB,T2_BELL+4,eax
  call t2_now
  mov rbx,rax
.l:
  call t2_poll
  jc .r
  cmp byte [t2cdn],0
  jne .done
  mov rax,5000*MS
  call t2_over
  jc .bad
  mov ecx,200
  call t2_stall
  jmp .l
.done:
  mov eax,[t2cst]
  test eax,eax                  ; clears CF
  jz .r
  mov [sndsts],eax
.bad:
  mov eax,SE_CMD
  call t2_die
  stc
.r:
  pop rbx
  ret

t2_cb0:                         ; eax = code, ecx = queue: [t2cb] begins with them, the rest is zero
  push rcx
  push rax
  lea rdi,[t2cb]
  xor eax,eax
  mov ecx,8
  rep stosq
  pop rax
  pop rcx
  mov [t2cb],ax
  mov [t2cb+4],cx
  ret

t2_reg:                         ; ecx = queue, edx = elements, r8d = completion queue, r9d = place, r10d = bytes,
  mov eax,0x20                  ; r11d = flags, rsi = name of 32 characters or 0
  call t2_cb0
  mov [t2cb+2],r11w
  mov [t2cb+8],dx
  mov [t2cb+10],r8w
  test rsi,rsi
  jz .nn
  mov word [t2cb+14],32
  lea rdi,[t2cb+16]
  mov ecx,4
  rep movsq
.nn:
  mov eax,r9d
  add rax,[t2dma]
  mov [t2cb+48],rax
  mov eax,r10d
  mov [t2cb+56],rax
  jmp t2_cmd

t2_nout: db 'com.apple.BridgeAudio.IntelToARM'
t2_nin:  db 'com.apple.BridgeAudio.ARMToIntel'

; ---- messages (5) ----
t2_msg:                         ; the message in t2rx, [t2rxn] bytes. CF if it cannot be one
  mov ecx,[t2rxn]
  cmp ecx,21
  jae .long
  cmp byte [t2clos],0           ; closing: the empty buffers come back
  je .bad
  jmp .ok
.bad:
  stc
  ret
.long:
  mov al,[t2rx+4]
  mov edx,[t2rx+13]
  cmp al,2
  je .resp
  cmp al,3
  je .note
  cmp al,1
  jne .odd
  cmp edx,4                     ; the T2 asks one thing only: UPDATE_TIMESTAMP. Answered whatever is in it
  jne .odd
  mov eax,[t2pt]
  mov edx,eax
  inc eax
  and eax,127
  cmp eax,[t2ph]
  je .bad                       ; 127 unanswered
  mov [t2pt],eax
  lea rcx,[t2pend]
  mov eax,[t2rx]
  mov [rcx+rdx*4],eax
  inc dword [t2four]
  push rsi
  push rdi
  lea rsi,[t2rx]
  lea rdi,[t2fmsg]
  mov ecx,6
  rep movsq
  pop rdi
  pop rsi
  cmp dword [t2rxn],45
  jb .odd
  call snd_stamp
.ok:
  clc
  ret
.resp:
  mov eax,[t2want]
  test eax,eax
  jz .odd                       ; too late, or for nobody
  cmp eax,[t2rx]
  jne .odd
  cmp edx,[t2wnum]
  jne .odd
  mov dword [t2want],0
  mov [t2rpn],ecx
  mov eax,[t2rx+17]
  mov [t2rst],eax
  lea rsi,[t2rx]
  lea rdi,[t2rp]
  rep movsb
  mov byte [t2got],1
  jmp .ok
.note:
  cmp ecx,29
  jb .odd
  cmp edx,100
  je .alive
  cmp edx,104
  je .boot
  cmp edx,13
  jne .odd
  inc dword [t2chg]
  cmp ecx,41
  jb .ok
  cmp dword [t2rx+37],PR_PFT
  jne .ok
  mov rax,[t2rx+5]
  cmp rax,[sndfdv]
  jne .ok
  mov byte [sndfch],1           ; the format of the device in use: it stops (sound.inc)
  jmp .ok
.alive:
  inc dword [t2aliv]
  jmp .ok
.boot:
  mov byte [t2owe],1
  jmp .ok
.odd:
  inc dword [t2odd]
  jmp .ok

t2_owed:                        ; what we owe the T2, as far as there is room
  mov eax,[t2ph]
  cmp eax,[t2pt]
  je .alive
  lea rcx,[t2pend]
  mov ecx,[rcx+rax*4]
  mov dl,2
  mov eax,34
  call .make
  mov ecx,21
  call t2_put
  jc .r
  mov eax,[t2ph]
  inc eax
  and eax,127
  mov [t2ph],eax
  jmp t2_owed
.alive:
  cmp byte [t2owe],0
  je .r
  call t2_out                   ; no tag is used up in vain
  cmp eax,20
  jae .r
  call t2_live
  call t2_put
  jc .r
  mov byte [t2owe],0
.r: ret
.make:                          ; ecx = tag, dl = kind, eax = number -> rsi
  lea rsi,[t2ab]
  mov qword [rsi],0
  mov qword [rsi+8],0
  mov qword [rsi+16],0
  mov [rsi],ecx
  mov [rsi+4],dl
  mov [rsi+13],eax
  ret

t2_live:                        ; -> rsi, ecx: an ALIVE to send
  call t2_ntag
  mov ecx,eax
  mov dl,3
  mov eax,100
  call t2_owed.make
  mov dword [t2ab+21],1
  mov dword [t2ab+25],3
  mov ecx,29
  ret

t2_ntag:                        ; -> eax = 'S' and three digits: 001 to 999, then 000
  push rcx
  push rdx
  push rbx
  mov eax,[t2tag]
  inc eax
  cmp eax,1000
  jb .ok
  xor eax,eax
.ok:
  mov [t2tag],eax
  mov ecx,10
  xor ebx,ebx
  xor edx,edx
  div ecx
  or ebx,edx
  shl ebx,8
  xor edx,edx
  div ecx
  or ebx,edx
  shl ebx,8
  or ebx,eax
  shl ebx,8
  lea eax,[rbx+0x30303000+'S']
  pop rbx
  pop rdx
  pop rcx
  ret

t2_new:                         ; rsi = device or 0, ecx = number: a command in t2tx, the payload zero.
  push rax                      ; Preserves all
  push rcx
  push rdi
  lea rdi,[t2tx]
  xor eax,eax
  mov ecx,8
  rep stosq
  pop rdi
  pop rcx
  call t2_ntag
  mov [t2tx],eax
  mov byte [t2tx+4],1
  mov [t2tx+5],rsi
  mov [t2tx+13],ecx
  pop rax
  ret

t2_call:                        ; ecx = length of the command in t2tx -> t2rp, [t2rpn], [t2rst]. CF: eax = why.
  push rbx                      ; Ends nothing by itself. Preserves all but rax
  push rcx
  push rdx
  push rsi
  push rdi
  mov edi,ecx
  mov byte [t2got],0
  mov dword [t2rst],0
  mov dword [t2rpn],0
  call t2_now
  mov rbx,rax
.room:
  call t2_poll
  jc .dead
  mov eax,[t2tx]
  mov [t2want],eax
  mov eax,[t2tx+13]
  inc eax                       ; every response has the number after its command's
  mov [t2wnum],eax
  lea rsi,[t2tx]
  mov ecx,edi
  call t2_put
  jnc .sent
  cmp byte [t2ses],1
  jne .dead
  call .wait
  jc .late
  jmp .room
.sent:
  call t2_now
  mov rbx,rax
.l:
  call t2_poll
  jc .dead
  cmp byte [t2got],0
  jne .ok
  call .wait
  jnc .l
.late:
  mov dword [t2want],0
  mov eax,SE_MSG
  stc
  jmp .r
.dead:
  mov dword [t2want],0
  mov eax,[snderr]
  stc
  jmp .r
.ok:
  clc
.r:
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rbx
  ret
.wait:                          ; a little; CF after 500 ms
  mov eax,500*MS
  call t2_over
  jc .wr
  mov ecx,200
  call t2_stall
  clc
.wr: ret

t2_must:                        ; the same, and silence ends the session. A status is said
  call t2_call
  jc .no
  cmp dword [t2rst],0
  je .ok
  push rsi
  push rcx
  print `[the T2 answered message `
  mov eax,[t2tx+13]
  call putdec
  print ` with status `
  mov eax,[t2rst]
  call puthex32
  print `]\n`
  pop rcx
  pop rsi
.ok:
  clc
  ret
.no:
  call t2_die
  stc
  ret

t2_okst:                        ; the last response's status must be 0: CF and SE_STATUS if not
  mov eax,[t2rst]
  test eax,eax
  jz .r
  mov [sndsts],eax
  mov eax,SE_STATUS
  call snd_err
  stc
.r: ret

t2_prop:                        ; rsi = device, rdi = object, ecx = selector, edx = scope -> rax = length of the
  push rcx                      ; data at t2rp+49. CF if there is none, or no session any more
  push rcx
  mov ecx,7
  call t2_new
  pop rcx
  mov [t2tx+21],rdi
  mov [t2tx+33],edx
  mov [t2tx+37],ecx
  mov ecx,49
  call t2_must
  pop rcx
  jc .r
  mov eax,[t2rpn]
  sub eax,49
  jb .r
  push rdx
  mov rdx,[t2rp+41]
  cmp rax,rdx                   ; more than came
  jb .p
  mov rax,rdx
.p:
  pop rdx
.r: ret

; ---- the session (7.1 steps 5 to 10, 7.5 steps 3 to 6) ----
t2_open:                        ; CF: the session is over
  push rbx
  mov byte [t2ses],1
  t2rd T2_MB,T2_THI
  jc .no
  t2wr T2_MB,T2_TLO,0xFFFFFFFC
  t2wr T2_MB,T2_THI,0xFFFFFFFF
  jc .no
  call t2_tick
  mov rax,0x3000000000020001
  call t2_mbox
  jc .no
  mov rbx,rax
  shr rax,58
  mov ecx,SE_MBOX
  cmp eax,0x0C
  jne .die
  shl rbx,6
  shr rbx,6
  cmp rbx,0x20001
  je .ver
  print `[the T2 speaks version `
  mov rax,rbx
  call puthex64
  print `, not 20001]\n`
  mov ecx,SE_VER
  jmp .die
.ver:
  xor ecx,ecx
  mov edx,32
  xor r8d,r8d
  mov r9d,TM_CQ0
  mov r10d,768
  mov r11,0x2000000000000000
  call t2_mreg
  jc .no
  mov ecx,1
  mov edx,32
  xor r8d,r8d
  mov r9d,TM_SQ1
  mov r10d,2048
  mov r11,0x1C00000000000000
  call t2_mreg
  jc .no
  mov byte [t2q0],1
  mov ecx,2
  mov edx,128
  xor r8d,r8d
  mov r9d,TM_CQ2
  mov r10d,3072
  xor r11d,r11d
  xor esi,esi
  call t2_reg
  jc .no
  mov ecx,3
  mov edx,21
  mov r8d,2
  mov r9d,TM_SQ3
  mov r10d,672
  mov r11d,3
  lea rsi,[t2_nout]
  call t2_reg
  jc .no
  mov ecx,4
  mov edx,21
  mov r8d,2
  mov r9d,TM_SQ4
  mov r10d,672
  mov r11d,2
  lea rsi,[t2_nin]
  call t2_reg
  jc .no
  mov byte [t2q2],1
  xor ebx,ebx
.o:
  mov eax,ebx
  call t2_offer
  inc ebx
  cmp ebx,20
  jb .o
  call t2_poll                  ; rings the doorbell
  jmp .r
.die:
  mov eax,ecx
  call t2_die
.no:
  stc
.r:
  pop rbx
  ret

t2_hello:                       ; ALIVE there and back. CF: the session is over
  push rbx
  mov byte [t2owe],1
  call t2_now
  mov rbx,rax
.l:
  call t2_poll
  jc .r
  cmp dword [t2aliv],0
  jne .ok
  call t2_now
  sub rax,rbx
  cmp rax,500*MS
  ja .no
  mov ecx,500
  call t2_stall
  jmp .l
.no:
  mov eax,SE_ALIVE
  call t2_die
  stc
  jmp .r
.ok:
  clc
.r:
  pop rbx
  ret

t2_flush:                       ; ecx = queue 3 or 4: everything back. CF: the session is over
  push rbx
  push r12
  lea r12d,[rcx-2]
  mov eax,0x40
  call t2_cb0
  call t2_cmd
  jc .r
  call t2_now
  mov rbx,rax
.l:
  call t2_poll
  jc .r
  lea rax,[t2h]
  mov eax,[rax+r12*4]
  lea rcx,[t2t]
  cmp eax,[rcx+r12*4]
  je .r                         ; CF clear
  mov rax,5000*MS
  call t2_over
  jc .bad
  mov ecx,200
  call t2_stall
  jmp .l
.bad:
  mov eax,SE_CMD
  call t2_die
  stc
.r:
  pop r12
  pop rbx
  ret

t2_close:                       ; an orderly end. CF if the T2 did not go along; the session is over in any case
  call t2_poll
  jc .no
  mov byte [t2clos],1
  mov ecx,3
  call t2_flush
  jc .no
  mov ecx,4
  call t2_flush
  jc .no
  mov ecx,3
  call .un
  jc .no
  mov ecx,4
  call .un
  jc .no
  mov ecx,2
  call .un
  jc .no
  mov byte [t2q2],0
  mov eax,[t2h]                 ; no command open, no reply waiting
  cmp eax,[t2t]
  jne .left
  call t2_mcnt
  jc .no
  test eax,eax
  jnz .left
  call t2_stopv
  clc
  ret
.left:
  mov eax,SE_SYNC
  call t2_die
.no:
  stc
  ret
.un:
  mov eax,0x30
  call t2_cb0
  jmp t2_cmd

; ---- the machine itself ----
; Everything above and all of sound.inc reaches it only through these. test/sound.asm has its own.
; All preserve every register but those named.
%ifndef T2SIM
%define InstallProtocolInterface 128
%define PciMap 72
%define PciUnmap 80
%define PciAllocBuf 88
%define PciFreeBuf 96
%define OpenProtocolInformation 296
t2_cfgr:                        ; rsi = PciIo, rdi = offset -> eax. CF if the firmware could not
  mov dword [t2cfg],-1
  proto PciRead,rsi,2,rdi,1,@t2cfg
  test rax,rax
  mov eax,[t2cfg]
  jz .r
  stc
.r: ret

t2_find:                        ; the functions, by their ids, on one bus and device -> [t2pio], [t2hnd], [t2bar]
  push rbx
  push r12
  push r13
  lea rdi,[t2pio]
  xor eax,eax
  mov ecx,10                    ; and t2hnd and t2bar
  rep stosq
  bs LocateHandleBuffer,2,@g_pciio,0,@t2hn,@t2hb
  test rax,rax
  jnz .r
  xor r12d,r12d                 ; first the bridge, function 1; then the others beside it
.pass:
  xor ebx,ebx
.l:
  cmp rbx,[t2hn]
  jae .pd
  mov rax,[t2hb]
  mov r13,[rax+rbx*8]
  inc rbx
  bs HandleProtocol,r13,@g_pciio,@t2if
  test rax,rax
  jnz .l
  mov rax,[t2if]                ; where first: of the T2's function 2 not even the id is read
  proto PciLoc,rax,@t2lc2,@t2lc2+8,@t2lc2+16,@t2lc2+24
  test rax,rax
  jnz .l
  test r12d,r12d
  jnz .oth
  cmp qword [t2lc2+24],1
  jne .l
  mov ecx,1
  mov edx,0x1801106B
  jmp .id
.oth:
  mov rax,[t2lc2]
  cmp rax,[t2loc]
  jne .l
  mov rax,[t2lc2+8]
  cmp rax,[t2loc+8]
  jne .l
  mov rax,[t2lc2+16]
  cmp rax,[t2loc+16]
  jne .l
  xor ecx,ecx
  mov edx,0x2005106B
  mov rax,[t2lc2+24]
  test rax,rax
  jz .id
  mov ecx,2
  mov edx,0x1803106B
  cmp rax,3
  jne .l
.id:
  push rcx
  push rdx
  mov rsi,[t2if]
  xor edi,edi
  call t2_cfgr
  pop rdx
  pop rcx
  jc .l
  cmp eax,edx
  jne .l
  test r12d,r12d
  jnz .take
  mov rax,[t2lc2]
  mov [t2loc],rax
  mov rax,[t2lc2+8]
  mov [t2loc+8],rax
  mov rax,[t2lc2+16]
  mov [t2loc+16],rax
.take:
  lea rdx,[t2pio]
  mov rax,[t2if]
  mov [rdx+rcx*8],rax
  lea rdx,[t2hnd]
  mov [rdx+rcx*8],r13
  jmp .l
.pd:
  cmp qword [t2pio+8],0
  je .free
  inc r12d
  cmp r12d,2
  jb .pass
  xor ebx,ebx                   ; the windows. Each is as large as its address is aligned, at least
.b:
  lea r13,[t2_bart]
  lea r13,[r13+rbx*8]
  movzx eax,byte [r13]
  lea rsi,[t2pio]
  mov rsi,[rsi+rax*8]
  test rsi,rsi
  jz .bn
  movzx edi,byte [r13+1]
  push rsi
  push rdi
  call t2_cfgr
  pop rdi
  pop rsi
  jc .bn
  mov r12d,eax
  and eax,7
  cmp eax,4                     ; memory, 64 bits
  jne .bn
  and r12d,-16
  add edi,4
  call t2_cfgr
  jc .bn
  shl rax,32
  or r12,rax
  mov eax,[r13+4]
  dec eax
  test r12,rax
  jnz .bn
  lea rax,[t2bar]
  mov [rax+rbx*8],r12
.bn:
  inc ebx
  cmp ebx,4
  jb .b
.free:
  bs FreePool,[t2hb]
.r:
  pop r13
  pop r12
  pop rbx
  ret
align 4, db 0
t2_bart:                        ; places 12h, 14h, 32h, 34h: which function (as in t2pio), register, size
  db 1,0x18,0,0
  dd 0x80000
  db 1,0x20,0,0
  dd 0x10000
  db 2,0x10,0,0
  dd 0x400000
  db 2,0x20,0,0
  dd 0x10000

t2_plc:                         ; rsi = place, rdi = offset -> rax = address of the register, or, with ZF, the
  cmp esi,T2_C0                 ; function's PciIo. CF if there is no such place
  je .c0
  cmp esi,T2_C1
  je .c1
  cmp esi,T2_C3
  je .c3
  push rcx
  xor ecx,ecx
  cmp esi,T2_DB
  je .m
  inc ecx
  cmp esi,T2_MB
  je .m
  inc ecx
  cmp esi,T2_SM
  je .m
  inc ecx
  cmp esi,T2_SW
  jne .no
.m:
  push rdx
  lea rdx,[t2_bart]
  mov edx,[rdx+rcx*8+4]
  cmp rdi,rdx
  pop rdx
  jae .no
  lea rax,[t2bar]
  mov rax,[rax+rcx*8]
  test rax,rax
  jz .no
  pop rcx
  add rax,rdi
  or rax,rax                    ; ZF and CF clear
  ret
.no:
  pop rcx
  stc
  ret
.c0:
  mov rax,[t2pio]
  jmp .c
.c1:
  mov rax,[t2pio+8]
  jmp .c
.c3:
  mov rax,[t2pio+16]
.c:
  test rax,rax
  jz .nc
  cmp eax,eax
  ret
.nc:
  stc
  ret

t2_rd32:                        ; rsi = place, rdi = offset -> eax. CF if there is no such place
  t2save
  mov eax,esi
  or eax,edi
  jnz .go
  call t2_find                  ; the first question of every look
  xor esi,esi
  xor edi,edi
.go:
  call t2_plc
  jc .no
  jz .cfg
  mov eax,[rax]
  clc
  jmp .r
.cfg:
  mov rsi,rax
  call t2_cfgr
  jnc .r
.no:
  or eax,-1
  stc
.r:
  t2back
  ret

t2_wr32:                        ; rsi = place, rdi = offset, ecx = value. CF if there is no such place
  push rax
  t2save
  call t2_plc
  jc .r
  jz .cfg
  mov [rax],ecx
  clc
  jmp .r
.cfg:                           ; 16 bits: the upper half is the status register, whose bits a write clears
  mov [t2cfg],ecx
  proto PciWrite,rax,1,rdi,1,@t2cfg
  neg rax                       ; CF if not 0
.r:
  t2back
  pop rax
  ret

t2_stall:                       ; rcx = microseconds
  push rax
  t2save
  bs Stall,rcx
  t2back
  pop rax
  ret

t2_now:                         ; -> rax = nanoseconds
  push rdx
  push rcx
  rdtsc
  shl rdx,32
  or rax,rdx
  mov ecx,1000000000
  mul rcx
  div qword [tschz]
  pop rcx
  pop rdx
  ret

t2_alloc:                       ; rsi = bytes, rdi = function 1 or 3 -> rax = address for us, rdx = for the T2,
  push rbx                      ; zeroed. CF: none
  push r12
  push r13
  push r14
  t2save
  lea rbx,[rsi+4095]
  shr rbx,12                    ; pages
  mov r12,[t2pio+8]
  xor r13d,r13d                 ; two blocks are all there ever is
  cmp edi,1
  je .f
  mov r12,[t2pio+16]
  mov r13d,32
.f:
  test r12,r12
  jz .no
  lea r14,[t2ap]
  add r14,r13
  cmp qword [r14],0
  jne .no
  proto PciAllocBuf,r12,0,6,rbx,r14,0 ; runtime data: a system started after fumeos leaves it alone too
  test rax,rax
  jnz .none
  mov rdi,[r14]
  mov rcx,rbx
  shl rcx,12
  mov [t2tmp],rcx
  xor eax,eax
  rep stosb
  proto PciMap,r12,2,[r14],@t2tmp,@t2mp,@t2aq
  test rax,rax
  jnz .free
  mov rax,rbx
  shl rax,12
  cmp [t2tmp],rax
  jne .unmap
  add rax,[t2mp]
  jc .unmap
  mov rcx,0x100000000
  cmp rax,rcx
  ja .unmap
  test dword [t2mp],4095
  jnz .unmap
  mov [r14+8],rbx
  mov rax,[t2aq]
  mov [r14+16],rax
  mov [r14+24],r12
  t2back
  mov rax,[r14]
  mov rdx,[t2mp]
  clc
  jmp .r
.unmap:
  proto PciUnmap,r12,[t2aq]
.free:
  proto PciFreeBuf,r12,rbx,[r14]
.none:
  mov qword [r14],0
.no:
  t2back
  stc
.r:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

t2_free:                        ; rsi = address from t2_alloc
  push rax
  push r14
  t2save
  lea r14,[t2ap]
  cmp [r14],rsi
  je .f
  add r14,32
  cmp [r14],rsi
  jne .r
.f:
  test rsi,rsi
  jz .r
  proto PciUnmap,[r14+24],[r14+16]
  proto PciFreeBuf,[r14+24],[r14+8],[r14]
  mov qword [r14],0
.r:
  t2back
  pop r14
  pop rax
  ret

t2_mark:                        ; rsi = 0: -> rax = the mark of an earlier copy of fumeos since the Mac started, 0:
  t2save                        ; none. Else: leave this one. CF: no memory. 1 a session was begun, 2 ended in good
  mov rdi,[t2mkp]               ; order, 3 ended by an error; and 4: the microphone may still be on. It is a
  test rdi,rdi                  ; protocol of our own in the firmware's list, so it goes when the Mac restarts
  jnz .have
  push rsi
  push rsi
  bs LocateProtocol,@g_t2mk,0,@t2if
  pop rsi
  pop rsi
  test rax,rax
  jnz .none
  mov rdi,[t2if]
  jmp .keep
.none:
  xor eax,eax
  test rsi,rsi
  jz .r
  push rsi
  push rsi
  bs AllocatePool,6,16,@t2if
  test rax,rax
  jnz .no
  mov rdi,[t2if]
  mov [rdi],rax
  mov [t2mkh],rax
  bs InstallProtocolInterface,@t2mkh,@g_t2mk,0,[t2if]
  test rax,rax
  jnz .no
  pop rsi
  pop rsi
  mov rdi,[t2if]
.keep:
  mov [t2mkp],rdi
.have:
  mov eax,[rdi]
  test rsi,rsi
  jz .r
  mov [rdi],esi
.r:
  clc
  t2back
  ret
.no:
  pop rsi
  pop rsi
  stc
  t2back
  ret
align 8, db 0
g_t2mk: guid 0x93D8B78B,0xD9EC,0x4DD6,0x91A8222555EE10B6

; Who holds functions 1 and 3? Asked of the firmware: bit 0 a driver holds 1, or offers its channel; 1 USB or a keyboard is on a path
; through it; 2 a keyboard was found on a path elsewhere; 3 the firmware gave no answer, or one that leaves
; it open: a keyboard or USB controller without a path we can read; 4 a driver holds 3; 5 the channel is there and its driver the one we
; know (17.3); 6 nobody could say who holds 3; 7 the channel is there, but its driver is another one.
t2_who:                         ; -> rax
  push rbx
  push r12
  push r13
  t2save
  xor r12d,r12d
  bs LocateProtocol,@g_chan,0,@t2if ; the firmware's own driver of the channel is there (chime.inc): it owns it
  test rax,rax
  jnz .nc
  or r12d,1
  call tc_known
  jnc .kn1
  or r12d,128
  jmp .nc
.kn1:
  or r12d,32
.nc:
  mov r13d,1
.fn:
  lea rdx,[t2hnd]
  mov rdx,[rdx+r13*8]
  test rdx,rdx
  jz .fail3
  bs OpenProtocolInformation,rdx,@g_pciio,@t2ei,@t2en
  test rax,rax
  jnz .fail3
  mov rsi,[t2ei]
  mov rcx,[t2en]
.o:
  test rcx,rcx
  jz .od
  test dword [rsi+16],0x38      ; BY_CHILD_CONTROLLER, BY_DRIVER, EXCLUSIVE
  jz .on
  mov eax,1
  cmp r13d,1
  je .bit
  mov eax,16
.bit:
  or r12d,eax
.on:
  add rsi,24
  dec rcx
  jmp .o
.od:
  cmp qword [t2ei],0
  je .fd
  bs FreePool,[t2ei]
.fd:
  inc r13d
  cmp r13d,3
  jb .fn
  bs HandleProtocol,[t2hnd+8],@g_t2dp,@t2path
  test rax,rax
  jnz .fail
  mov rsi,[t2path]
  call dp_len
  jc .fail
  test eax,eax
  jz .fail
  mov [t2pln],rax
  xor r13d,r13d
.k:
  lea rsi,[t2_kinds]
  mov eax,r13d
  shl eax,4
  add rsi,rax
  bs LocateHandleBuffer,2,rsi,0,@t2hn,@t2hb
  test rax,rax
  jz .have
  mov rcx,0x800000000000000E    ; none of these
  cmp rax,rcx
  je .kn
  or r12d,8
  jmp .kn
.have:
  xor ebx,ebx
.h:
  cmp rbx,[t2hn]
  jae .hd
  mov rax,[t2hb]
  mov rdx,[rax+rbx*8]
  inc rbx
  mov rax,[ST]
  cmp rdx,[rax+40]              ; ConIn itself: all keyboards together
  je .h
  bs HandleProtocol,rdx,@g_t2dp,@t2if
  test rax,rax
  jnz .odd
  mov rsi,[t2if]
  call dp_under
  jnc .in
  cmp r13d,3                    ; elsewhere: does it matter?
  jne .h
  call dp_kbd
  jc .odd
  or r12d,eax
  jmp .h
.in:
  or r12d,2
  jmp .h
.odd:
  or r12d,8
  jmp .h
.hd:
  bs FreePool,[t2hb]
.kn:
  inc r13d
  cmp r13d,4
  jb .k
  jmp .r
.fail3:
  or r12d,64
.fail:
  or r12d,8
.r:
  mov eax,r12d
  t2back
  pop r13
  pop r12
  pop rbx
  ret

align 8, db 0
t2_kinds:                       ; the last one is the keyboards
  guid 0x2B2F68D6,0x0CD2,0x44CF,0x8E8BBBA20B1B5B75    ; UsbIo
  guid 0x3E745226,0x9818,0x45B6,0xA2ACD7CD0E8BA2BC    ; Usb2Hc
  guid 0xF5089266,0x1AA0,0x4953,0x97D8562F8A73B519    ; UsbHc, before it
  guid 0x387477C1,0x69C7,0x11D2,0x8E3900A0C969723B    ; SimpleTextInput
g_t2dp: guid 0x09576E91,0x6D3F,0x11D2,0x8E3900A0C969723B
g_smb:  guid 0xEB9D2D31,0x2D88,0x11D3,0x9A160090273FC14D
g_smb3: guid 0xF2FD1544,0x9794,0x4A2C,0x992EE5BBCF20E394

dp_len:                         ; rsi = device path -> rax = its bytes before the end. CF if it makes no sense
  push rcx
  push rsi
  xor eax,eax
  test rsi,rsi
  jz .no
.l:
  cmp byte [rsi],0x7F
  je .e
  movzx ecx,word [rsi+2]
  cmp ecx,4
  jb .no
  add rsi,rcx
  add eax,ecx
  cmp eax,2048
  ja .no
  jmp .l
.e:
  clc
  jmp .r
.no:
  stc
.r:
  pop rsi
  pop rcx
  ret

dp_under:                       ; rsi = device path: CF clear if it begins with function 1's
  push rsi
  push rdi
  push rcx
  call dp_len
  jc .r
  mov rcx,[t2pln]
  cmp rax,rcx
  jb .r
  mov rdi,[t2path]
  repe cmpsb
  je .r                         ; CF clear
  stc
.r:
  pop rcx
  pop rdi
  pop rsi
  ret

dp_kbd:                         ; rsi = device path of a keyboard elsewhere -> eax = 4, or 0 for a serial line.
  push rsi                      ; CF if it does not lead over PCI: then nobody can say where it is
  push rcx
  push rdx
  call dp_len
  jc .r
  xor edx,edx
  cmp byte [rsi],2              ; ACPI, the root
  jne .no
.l:
  cmp byte [rsi],0x7F
  je .e
  cmp word [rsi],0x0101         ; PCI
  jne .u
  or edx,1
.u:
  cmp word [rsi],0x0E03         ; a UART
  jne .n
  or edx,2
.n:
  movzx ecx,word [rsi+2]
  add rsi,rcx
  jmp .l
.e:
  xor eax,eax
  test edx,2
  jnz .r
  test edx,1
  jz .no
  mov eax,4
  jmp .r                        ; CF clear
.no:
  stc
.r:
  pop rdx
  pop rcx
  pop rsi
  ret

dp_say:                         ; rsi = device path: in words
  push rbx
  mov rbx,rsi
  call dp_len
  jnc .l
  print `(no path)`
  pop rbx
  ret
.l:
  cmp byte [rbx],0x7F
  je .r
  print `/`
  cmp word [rbx],0x0102
  je .acpi
  cmp word [rbx],0x0101
  je .pci
  cmp word [rbx],0x0503
  je .usb
  cmp word [rbx],0x0604
  je .fv
  movzx eax,byte [rbx]          ; anything else: its kind, and its first bytes
  call putdec
  print `.`
  movzx eax,byte [rbx+1]
  call putdec
  print `:`
  mov ecx,4
.x:
  cmp cx,[rbx+2]
  jae .n
  cmp ecx,24
  jae .n
  mov al,[rbx+rcx]
  call puthexb
  inc ecx
  jmp .x
.acpi:
  print `ACPI `
  mov eax,[rbx+4]
  call puthex32
  jmp .n
.pci:
  print `PCI `
  movzx eax,byte [rbx+5]
  call putdec
  print `.`
  movzx eax,byte [rbx+4]
  call putdec
  jmp .n
.usb:
  print `USB `
  movzx eax,byte [rbx+4]
  call putdec
  jmp .n
.fv:
  lea rsi,[rbx+4]
  call putguid
.n:
  movzx eax,word [rbx+2]
  add rbx,rax
  jmp .l
.r:
  pop rbx
  ret

t2_tell:                        ; for the look: the Mac, and what the firmware does with functions 1 and 3
  pushall
  call sb_say
  call bcm_vtd
  mov ebx,1
.f:
  lea rax,[t2hnd]
  mov r12,[rax+rbx*8]
  test r12,r12
  jz .fn
  print `  function `
  lea eax,[rbx+rbx-1]
  call putdec
  print ` of the T2 is held by:`
  bs OpenProtocolInformation,r12,@g_pciio,@t2ei,@t2en
  test rax,rax
  jnz .err
  xor r13d,r13d
.o:
  cmp r13,[t2en]
  jae .od
  print `\n    how `
  lea r14,[r13+r13*2]
  shl r14,3
  add r14,[t2ei]
  mov eax,[r14+16]
  call puthex32
  print `, by `
  mov r14,[r14]
  bs HandleProtocol,r14,@g_loaded,@t2if
  test rax,rax
  jnz .noimg
  mov rax,[t2if]
  mov rsi,[rax+32]
  call dp_say
  jmp .on
.noimg:
  print `handle `
  mov rax,r14
  call puthex64
.on:
  inc r13
  jmp .o
.od:
  test r13,r13
  jnz .od1
  print ` nobody`
.od1:
  print `\n`
  cmp qword [t2ei],0
  je .fn
  bs FreePool,[t2ei]
  jmp .fn
.err:
  print ` (the firmware does not say)\n`
.fn:
  inc ebx
  cmp ebx,3
  jb .f
  xor r13d,r13d
.k:
  lea rsi,[t2_kinds]
  mov eax,r13d
  shl eax,4
  add rsi,rax
  bs LocateHandleBuffer,2,rsi,0,@t2hn,@t2hb
  test rax,rax
  jnz .kn
  xor ebx,ebx
.h:
  cmp rbx,[t2hn]
  jae .hd
  cmp rbx,40
  jae .hd
  lea rsi,[.names]
  mov eax,r13d
  shl eax,4
  add rsi,rax
  call puts
  mov rax,[t2hb]
  mov rdx,[rax+rbx*8]
  inc rbx
  mov qword [t2if],0
  bs HandleProtocol,rdx,@g_t2dp,@t2if
  mov rsi,[t2if]
  call dp_say
  print `\n`
  jmp .h
.hd:
  bs FreePool,[t2hb]
.kn:
  inc r13d
  cmp r13d,4
  jb .k
  popall
  ret
.names:
  db '  USB device   ',0
  db '  USB 2 or 3   ',0
  db '  USB 1        ',0
  db '  text input   ',0

sb_say:                         ; the model and the firmware's version, from SMBIOS
  push rbx
  push r12
  push r13
  mov rax,[ST]
  mov rcx,[rax+104]
  mov rsi,[rax+112]
  xor r12d,r12d                 ; the table, its length
.t:
  test rcx,rcx
  jz .td
  mov rax,[rsi]
  cmp rax,[g_smb]
  jne .t3
  mov rax,[rsi+8]
  cmp rax,[g_smb+8]
  jne .t3
  mov rdx,[rsi+16]
  mov r12d,[rdx+0x18]
  movzx r13d,word [rdx+0x16]
  jmp .td
.t3:
  mov rax,[rsi]
  cmp rax,[g_smb3]
  jne .tn
  mov rax,[rsi+8]
  cmp rax,[g_smb3+8]
  jne .tn
  mov rdx,[rsi+16]
  mov r12,[rdx+16]
  mov r13d,[rdx+12]
.tn:
  add rsi,24
  dec rcx
  jmp .t
.td:
  test r12,r12
  jz .r
  cmp r13d,0x40000
  ja .r
  add r13,r12                   ; its end
  mov ebx,1024
.s:
  lea rax,[r12+8]
  cmp rax,r13
  ja .r
  dec ebx
  jz .r
  cmp byte [r12],127
  je .r
  movzx eax,byte [r12+1]
  cmp eax,4
  jb .r
  lea rsi,[r12+rax]             ; its strings
  mov ecx,[r12+5]               ; type 0: version, type 1: model. Both are the second string's number
  cmp byte [r12],1
  ja .skip
  push rsi
  mov dl,cl
  jb .bios
  print `  model `
  jmp .str
.bios:
  print `  firmware `
.str:
  mov rsi,[rsp]
  test dl,dl
  jz .sd
.sk:
  dec dl
  jz .sp
.sk1:
  cmp rsi,r13
  jae .sd
  inc rsi
  cmp byte [rsi-1],0
  jne .sk1
  jmp .sk
.sp:
  cmp rsi,r13
  jae .sd
  movzx eax,byte [rsi]
  inc rsi
  cmp eax,' '
  jb .sd
  cmp eax,126
  ja .sd
  call outc
  jmp .sp
.sd:
  print `\n`
  pop rsi
.skip:                          ; two zeros end it
  lea rax,[rsi+2]
  cmp rax,r13
  ja .r
  cmp word [rsi],0
  je .next
  inc rsi
  jmp .skip
.next:
  lea r12,[rsi+2]
  jmp .s
.r:
  pop r13
  pop r12
  pop rbx
  ret

snd_key:                        ; CF clear if Esc was pressed. Preserves all
  push rax
  t2save
  call dk_esc
  cmc
  t2back
  pop rax
  ret

snd_ask:                        ; a key from the keyboard itself, never a line from elsewhere: CF clear if it is y.
  push rax                      ; Meanwhile the T2 is looked after
  t2save
  push rbx
  mov ebx,64                    ; what was typed before the question is no answer to it
.old:
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jnz .l
  dec ebx
  jnz .old
.l:
  call snd_poll
  mov ecx,5000
  call t2_stall
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jnz .l
  movzx eax,word [keystroke+2]
  or eax,32
  cmp eax,'y'
  jne .no
  print `y\n`
  clc
  jmp .r
.no:
  print `no\n`
  stc
.r:
  pop rbx
  t2back
  pop rax
  ret

snd_sign:                       ; rsi = 1: the sign goes up, 0: down. CF if it cannot be shown. Preserves all
  push rax
  mov [snd_on],rsi
  test rsi,rsi
  jz .draw
  cmp qword [gt_on],0           ; only on our own console
  je .no
  cmp byte [uion],0
  jne .no
  cmp qword [gt_cols],MIC_LEN
  jb .no
.draw:
  call flush
  call snd_draw
  pop rax
  clc
  ret
.no:
  mov qword [snd_on],0
  pop rax
  stc
  ret

snd_draw:                       ; the top line of the screen: the sign, or the text again that is there. The
  cmp qword [gt_on],0           ; console's own memory of its text stays as it is. Preserves all
  je .r
  push rax
  push rcx
  push rdx
  push rsi
  push rdi
  xor ecx,ecx
  xor edx,edx
.c:
  cmp rcx,[gt_cols]
  jae .d
  mov rdi,[gt_grid]
  mov eax,[rdi+rcx*4]
  push rax
  cmp qword [snd_on],0
  je .cell
  mov eax,' '
  cmp rcx,MIC_LEN
  jae .put
  lea rsi,[snd_mtx]
  movzx eax,byte [rsi+rcx]
.put:
  or eax,0x4F0000               ; white on red
  mov [rdi+rcx*4],eax
.cell:
  call gt_cell
  pop rax
  mov [rdi+rcx*4],eax
  inc rcx
  jmp .c
.d:
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rax
.r: ret
snd_mtx: db '  MICROPHONE ON   Esc stops it'
MIC_LEN equ $-snd_mtx
%endif
%endif
