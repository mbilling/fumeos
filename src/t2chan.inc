; ---- the shared way to the T2: our two queues through the firmware's own driver of the channel, beside the keyboard's ----
; Written from docs/t2-audio.md, section 17. Nothing of this has run on a Mac.
; The firmware keeps the mailbox, the command queue, the doorbells and the time. What it leaves out in silence, or
; gets wrong, 17.1 says; the counting here is there to keep out of all of it, for the sake of the keyboard's queues.
; Once a command was not answered, or the queues are out of step, [tcstop] is set: not one more call. What is
; registered then stays so, and our buffers are never freed.
; Queues are named by a number here: 1 out, 2 in. The routines clobber what calls do, unless they say otherwise.

TC_N     equ 22                 ; elements that may be out at once; the firmware's rings have one more. We use 21 at most
TC_RING  equ TC_N+1
TC_SLOW  equ 400*MS             ; a command that took so long was not answered
TC_LATE  equ 20*MS              ; message 4 is worth nothing if it may have lain there for longer (17.7)
TC_TIMES equ 4                  ; sessions until the Mac restarts: the firmware's queue numbers do not come back
TC_TOKEN equ 0x46554D45         ; the upper half of our tokens
TC_KEEP  equ 0xF18              ; bits of the mark that every writer keeps: 3 shared, 4 a good hello, 8-11 sessions
TC_HELLO equ 1<<4

tc_names: db 'com.apple.BridgeAudio.IntelToARM',0       ; the firmware reads up to the zero
  db 'com.apple.BridgeAudio.ARMToIntel',0

; ---- calls to the firmware: every one at TPL_NOTIFY, so that no timer of the keyboard's driver comes in between ----
; A program's time limit can cut off a firmware call for good (protect.inc). A command's answer then has no reader, so
; [tcstop] is set on the way in, and cleared only by the way out. Nobody calls tc_in while it is set.
tc_in:
  mov byte [tcstop],1
  bs RaiseTPL,16
  mov [tctpl],rax
  ret
tc_out:
  bs RestoreTPL,[tctpl]         ; the firmware's events that were held back run in here
  mov byte [tcstop],0
  ret

tc_go:                          ; the two for a command, which is timed: without the events, which are not its fault
  call tc_in
  call t2_now
  mov [tct0],rax
  ret
tc_came:
  call t2_now
  mov [tct1],rax
  jmp tc_out

tc_lap:                         ; ecx = which of [tcms]: how long the command took. CF if so long that nobody answered
  mov rax,[tct1]
  sub rax,[tct0]
  mov r9,rax
  xor edx,edx
  mov r8d,MS
  div r8
  lea rdx,[tcms]
  mov [rdx+rcx*4],eax
  cmp r9,TC_SLOW
  cmc
  ret

tc_create:                      ; esi = queue: open it. CF: it is not there; and [tcstop] if nobody answered
  push rbx
  push r12
  mov ebx,esi
  lea r12,[tc_names]
  cmp ebx,1
  je .n
  add r12,33
.n:
  mov qword [tcq],0
  call tc_go
  mov edi,3
  sub edi,ebx                   ; its direction: 2 to the T2, 1 from it
  proto 0x10,[t2chp],r12,rdi,TC_N,@tcq
  mov r12,rax
  call tc_came
  lea ecx,[rbx-1]
  call tc_lap
  setc al
  test r12,r12
  jnz .no
  mov rdx,[tcq]
  test rdx,rdx                  ; it says yes, and there is none
  jz .stop
  lea rcx,[tcq]
  mov [rcx+rbx*8],rdx
  clc
  jmp .r
.no:
  test al,al
  jz .nor
.stop:
  mov byte [tcstop],1
.nor:
  stc
.r:
  pop r12
  pop rbx
  ret

tc_tok:                         ; ebx = queue, eax = number -> rax = the token. Clobbers rcx
  lea ecx,[rbx+2]
  shl ecx,28
  or ecx,eax
  mov rax,TC_TOKEN<<32
  or rax,rcx
  ret

tc_submit:                      ; edx = queue, rcx = bytes, rax = buffer: give it to the T2. The caller knows that there
  push rbx                      ; is room: the firmware would drop it and not say so. Preserves all but rax
  push r12
  push r13
  t2save
  cmp byte [tcstop],0
  jne .r
  mov ebx,edx
  mov r12,rax
  mov r13,rcx
  lea rdx,[tcns]
  mov eax,[rdx+rbx*4]
  inc eax
  mov [rdx+rbx*4],eax
  call tc_tok
  mov rsi,rax
  lea rdi,[tcq]
  mov rdi,[rdi+rbx*8]
  call tc_in
  proto 0x18,[t2chp],rdi,rsi,r12,0,r13
  call tc_out
.r:
  t2back
  pop r13
  pop r12
  pop rbx
  ret

tc_take:                        ; esi = queue: one that came back -> [t2cq], [t2cx], [t2cs], [t2cn] as t2_done wants
  push rbx                      ; them. CF: nothing. If it is not the one that is due: element FFFFh, and [tcstop]
  push r12
  mov ebx,esi
  cmp byte [tcstop],0
  jne .no
  lea rax,[tcq]
  mov r12,[rax+rbx*8]
  test r12,r12
  jz .no
  xor eax,eax
  mov [tctok],rax
  mov [tcst],rax
  mov [tcby],rax
  mov [tcres],rax
  call tc_in
  proto 0x20,[t2chp],r12,@tctok,@tcst,@tcby,@tcres,0
  movzx r12d,al
  call tc_out
  test r12d,r12d
  jz .no
  lea eax,[rbx+2]
  mov [t2cq],eax
  mov rax,[tcby]
  mov [t2cn],rax
  mov rax,[tcst]                ; 0 is good; else its low byte tells them apart
  movzx ecx,al
  test rax,rax
  jz .st
  test ecx,ecx
  jnz .st
  mov ecx,0xFF
.st:
  mov [t2cs],ecx
  lea rdx,[tcns]
  mov ecx,[rdx+rbx*4]
  lea rdx,[tcnr]
  mov eax,[rdx+rbx*4]
  cmp eax,ecx                   ; nothing was out
  je .bad
  inc eax
  mov [rdx+rbx*4],eax
  call tc_tok
  cmp rax,[tctok]               ; the oldest one, always
  jne .bad
  lea rdx,[t2h]
  mov eax,[rdx+rbx*4]
  mov [t2cx],eax
  clc
  jmp .r
.bad:
  mov byte [tcstop],1
  mov dword [t2cx],0xFFFF
  clc
  jmp .r
.no:
  stc
.r:
  pop r12
  pop rbx
  ret

tc_flush:                       ; esi = queue: the T2 is to give back what it has. CF, and [tcstop]: no answer
  push rbx
  mov ebx,esi
  call tc_go
  lea rax,[tcq]
  mov rsi,[rax+rbx*8]
  proto 0x30,[t2chp],rsi
  call tc_came
  lea ecx,[rbx+1]
  jmp tc_kill.lap

tc_kill:                        ; esi = queue: away with it. All of it is back, and tc_odd was asked. CF as above
  push rbx
  mov ebx,esi
  call tc_go
  lea rax,[tcq]
  mov rsi,[rax+rbx*8]
  mov qword [rax+rbx*8],0       ; first: whatever comes of it, nobody uses it again
  proto 0x28,[t2chp],rsi
  call tc_came
  lea ecx,[rbx+3]
.lap:
  call tc_lap
  jnc .r
  mov byte [tcstop],1
.r:
  pop rbx
  ret

tc_odd:                         ; esi = queue: ZF if so many came back that the firmware would free its completion
  lea rax,[tcns]                ; queue without telling the T2 (17.1): then one more has to go and come
  mov eax,[rax+rsi*4]
  xor edx,edx
  mov ecx,TC_RING
  div ecx
  cmp edx,1
  ret

; ---- the session (17.5) ----
tc_begin:                       ; the look said SHARED: memory, the mark, both queues, the empty buffers. CF: no session
  push rbx
  mov eax,[t2mkhi]
  shr eax,8
  and eax,15
  cmp eax,TC_TIMES
  mov eax,SE_LIMIT
  jae .no
  lea rdi,[t2new]               ; whatever a session before this one left in the variables
  mov ecx,t2newe-t2new
  xor eax,eax
  rep stosb
  lea rdi,[tcms]
  mov ecx,6
  or eax,-1
  rep stosd
  cmp qword [t2mem],0
  jne .mem
  call tc_mem
  mov ecx,SE_MEM
  xchg rax,rcx
  jc .no
  mov [t2mem],rcx
.mem:
  mov ebx,[t2mkhi]
  lea eax,[rbx+0x100]
  or eax,8
  mov [t2mkhi],eax
  mov esi,1
  call t2_mset
  jc .nomark
  mov byte [t2wrt],1
  mov byte [t2ses],1
  mov dword [sndst],SS_UP
  mov esi,1
  call tc_create
  jc .die
  mov esi,2
  call tc_create
  jc .die
  mov byte [t2q2],1
  xor ebx,ebx
.o:
  mov eax,ebx
  call t2_offer
  inc ebx
  cmp ebx,20
  jb .o
  clc
  jmp .r
.die:                           ; what there is of it is settled there
  mov eax,SE_CHAN
  call t2_die
  stc
  jmp .r
.nomark:
  mov [t2mkhi],ebx
  mov eax,SE_MEM
.no:
  call snd_err
  stc
.r:
  pop rbx
  ret

tc_poll:                        ; receive, both ways. CF: the session is over
  push rbx
  push r12
  push r13
  mov r12d,1
.q:
  mov r13d,20
.l:
  call t2_now
  mov rbx,rax
  mov esi,r12d
  call tc_take
  jc .none
  mov ebx,1
  call t2_done
  jc .r
  dec r13d
  jnz .l
  jmp .n
.none:
  cmp r12d,2
  jne .n
  mov [tcemp],rbx
.n:
  inc r12d
  cmp r12d,3
  jb .q
  clc
.r:
  pop r13
  pop r12
  pop rbx
  ret

tc_limit:                       ; three seconds for the end, from now, unless they run already
  cmp qword [t2end],0
  jne .r
  call t2_now
  mov rcx,3000*MS
  add rax,rcx
  mov [t2end],rax
.r: ret

tc_over:                        ; CF if they are over
  call t2_now
  cmp [t2end],rax
  ret

tc_close:                       ; everything back, then both queues away. CF: something was left as it is
  push rbx
  push r12
  mov byte [t2clos],1
  call tc_limit
  cmp byte [tcstop],0
  jne .left
  mov ebx,1
.spare:                         ; a count the firmware cannot close with: one more, from a page of its own
  lea rax,[tcq]
  cmp qword [rax+rbx*8],0
  je .sn
  mov esi,ebx
  call tc_odd
  jne .sn
  mov rax,[t2mem]
  mov ecx,4096
  cmp ebx,2
  je .empty
  call t2_live
  mov rdi,[t2mem]
  mov edx,ecx
  rep movsb
  mov ecx,edx
  mov rax,[t2mem]
  jmp .give
.empty:
  add rax,4096
.give:
  mov edx,ebx
  call tc_submit
.sn:
  inc ebx
  cmp ebx,3
  jb .spare
  mov ebx,1
.flush:
  lea rax,[tcq]
  cmp qword [rax+rbx*8],0
  je .fn
  lea rax,[tcns]
  cmp dword [rax+rbx*4],0
  je .fn
  call tc_over
  jc .left
  mov esi,ebx
  call tc_flush
  jc .left
  call t2_now
  mov r12,rax
.back:
  lea rax,[tcnr]
  mov eax,[rax+rbx*4]
  lea rcx,[tcns]
  cmp eax,[rcx+rbx*4]
  je .fn
  mov esi,ebx
  call tc_take                  ; what is in it does not matter any more, only that it is ours and in order
  jc .wait
  cmp byte [tcstop],0
  je .back
  jmp .left
.wait:
  call t2_now
  sub rax,r12
  cmp rax,500*MS
  ja .left
  mov ecx,1000
  call t2_stall
  jmp .back
.fn:
  inc ebx
  cmp ebx,3
  jb .flush
  mov ebx,1
.kill:
  lea rax,[tcq]
  cmp qword [rax+rbx*8],0
  je .kn
  call tc_over
  jc .left
  mov esi,ebx
  call tc_odd
  je .left
  mov esi,ebx
  call tc_kill
  jc .left
.kn:
  inc ebx
  cmp ebx,3
  jb .kill
  mov byte [t2q2],0
  clc
  jmp .r
.left:
  mov byte [tcstop],1           ; nobody touches what is left
  stc
.r:
  pop r12
  pop rbx
  ret

tc_down:                        ; the end after an error; t2_plead was there. Settles the state and the mark
  push rbx
  xor ebx,ebx
  cmp byte [sndhlt],0
  je .u
  inc ebx
.u:
  or bl,[t2unan]
  call tc_bye
  pop rbx
  ret

tc_bye:                         ; the end of every session: ebx = 0 if the T2 answered all that was asked of it. In
  push rbx                      ; good order: state 0, and there may be another one. Otherwise CF and DEAD
  call tc_close
  jnc .c
  mov ebx,1
.c:
  call t2_cmdb                  ; function 3 only: function 1 was never changed
  mov byte [t2wrt],0
  xor eax,eax
  mov rdi,[sndbk]
  test rdi,rdi
  jz .w
  mov rcx,[sndbs]
  rep stosb
.w:
  lea rdi,[t2rx]
  mov ecx,8192
  rep stosb
  test ebx,ebx
  jnz .dead
  mov rdi,[t2mem]
  mov ecx,TM_SIZE
  rep stosb
  mov byte [t2ses],0
  mov dword [sndst],SS_NEW
  mov esi,2
  call t2_mset
  clc
  jmp .r
.dead:                          ; the T2 may have our buffers still
  mov dword [sndst],SS_DEAD
  mov byte [t2ses],2
  movzx esi,byte [sndbeg]
  lea esi,[rsi*4+3]
  call t2_mset
  stc
.r:
  pop rbx
  ret

tc_cut:                         ; was a program's end also that of a call to the firmware's channel, or of t2_die? Then
  cmp byte [t2way],2            ; nobody knows what was done: DEAD, without another call. Preserves all. Whoever begins
  jne .r                        ; something new asks this first; between two such calls neither can be under way
  cmp byte [t2ses],1
  jne .r
  cmp byte [t2dyg],0
  jne .cut
  cmp byte [tcstop],0
  je .r
.cut:
  pushall
  mov byte [tcstop],1
  mov eax,SE_CHAN
  call snd_err
  mov ebx,1
  call tc_bye
  mov byte [t2dyg],0
  popall
.r: ret

tc_master:                      ; esi = 1: function 3 may write into this Mac's memory, for a recording; 0: no more, if
  cmp byte [t2way],2            ; it could not before us. Nothing in the own way. CF: the session is over
  jne .ok
  cmp byte [t2ses],1
  jne .ok                       ; over: t2_cmdb did it
  push rbx
  mov ebx,esi
  mov [t2bmok],bl
  t2rd T2_C3,4
  jc .r
  movzx ecx,ax
  test ebx,ebx
  jz .off
  test cl,4                     ; it is already
  jnz .r
  or ecx,4
  jmp .w
.off:
  test byte [t2c3],4
  jnz .r                        ; CF clear
  cmp byte [t2bmup],0           ; for the whole session
  jne .ok2
  and ecx,~4
  mov byte [t2putb],1
.w:
  mov edi,4
  mov esi,T2_C3
  call snd_wr
  mov byte [t2putb],0
.r:
  pop rbx
  ret
.ok2:
  pop rbx
.ok:
  clc
  ret

snd_hello:                      ; the smallest step: both queues, ALIVE, the list of devices, and away again. Function 3
  push rbx                      ; is not touched, nothing can sound or listen. CF and [snderr]
  call snd_look
  jc .no
  cmp eax,4
  je .go
  test eax,eax
  jnz .no
  print `  the T2 is free: this is only for a T2 that the firmware uses. /sound up begins\n`
  mov eax,SE_STATE
  call snd_err
  jmp .no
.go:
  call tc_begin
  jc .no
  call t2_hello
  jc .no
  call sd_list
  jc .no
  call sd_print
  jc .no
  xor ebx,ebx
  call tc_bye
  jnc .good
  mov eax,SE_CHAN
  call snd_err
  jmp .no
.good:
  or dword [t2mkhi],TC_HELLO
  mov esi,2
  call t2_mset
  clc
  pop rbx
  ret
.no:
  stc
  pop rbx
  ret

tc_tell:                        ; how long the firmware took for its commands; a - is one that was not given
  cmp byte [t2way],2
  jne .r
  push rbx
  xor ebx,ebx
.l:
  lea rsi,[.t]
  mov ecx,ebx
  call sn_nth
  lea rax,[tcms]
  mov eax,[rax+rbx*4]
  cmp eax,-1
  je .none
  call putdec
  jmp .n
.none:
  print `-`
.n:
  inc ebx
  cmp ebx,6
  jb .l
  print `]\n`
  pop rbx
.r: ret
.t: db '[the channel, in ms, out and in: open ',0,' ',0,', flush ',0,' ',0,', close ',0,' ',0

; ---- the machine itself: not in the test build ----
%ifndef T2SIM
%define FreePages 48
tc_mem:                         ; -> rax = the block of 11.3 below 4 GiB, zeroed, and tried: mapping it must neither copy
  push rbx                      ; nor move it, as nobody would tell us (17.1). CF: none
  push r12
  mov eax,-1
  mov [t2ap],rax
  bs AllocatePages,1,6,TM_SIZE/4096,@t2ap       ; runtime data: a system started after fumeos leaves it alone too
  test rax,rax
  jnz .none
  mov rdi,[t2ap]
  mov ecx,TM_SIZE
  rep stosb
  mov r12d,20*4096              ; all of it; then as little as a message has, for who copies only what is no whole page
.len:
  mov ebx,1                     ; as the firmware's driver has it: 1 for what goes to the T2, 0 for what comes
.l:
  mov rsi,[t2ap]
  add rsi,TM_IN
  test ebx,ebx
  jz .m
  add rsi,TM_OUT-TM_IN
.m:
  mov [t2tmp],r12
  mov qword [t2mp],0
  call tc_in
  proto PciMap,[t2pio+8],rbx,rsi,@t2tmp,@t2mp,@t2aq
  test rax,rax
  jnz .out
  proto PciUnmap,[t2pio+8],[t2aq]
  xor eax,eax
.out:
  push rax
  push rax
  call tc_out
  pop rax
  pop rax
  test rax,rax
  jnz .free
  cmp [t2tmp],r12
  jne .free
  cmp [t2mp],rsi
  jne .free
  dec ebx
  jns .l
  cmp r12d,29
  mov r12d,29
  jne .len
  mov rax,[t2ap]
  mov qword [t2ap],0
  clc
  jmp .r
.free:
  bs FreePages,[t2ap],TM_SIZE/4096
.none:
  mov qword [t2ap],0
  stc
.r:
  pop r12
  pop rbx
  ret

tc_known:                       ; [t2if] = the channel's protocol: CF clear if its driver is the one 17.1 describes, to
  push rbx                      ; the byte. All of this rests on how that one build behaves. -> [t2chp]
  push r12
  mov rbx,[t2if]
  test rbx,rbx
  jz .no
  mov r12,[rbx+0x10]
  xor ecx,ecx
  lea rsi,[.at]
.l:
  movzx eax,word [rsi+rcx*2]
  add rax,r12
  cmp [rbx+rcx*8+0x18],rax
  jne .no
  inc ecx
  cmp ecx,4
  jb .l
  mov rax,r12
  call chime_mod
  jc .no
  mov rax,r12
  sub rax,[chbase]
  add rax,TC_CODE
  cmp rax,[chsize]
  ja .no
  mov rsi,r12
  mov ecx,TC_CODE
  lea rdi,[t2lc2]
  call sha256
  lea rsi,[t2lc2]
  lea rdi,[.sum]
  mov ecx,32
  repe cmpsb
  jne .no
  mov [t2chp],rbx
  clc
  jmp .r
.no:
  stc
.r:
  pop r12
  pop rbx
  ret
TC_CODE equ 4449
align 4, db 0
.at: dw 0x8A,0x1D0,0x2F8,0x36C  ; submit, poll, destroy, flush, behind create
.sum: db 0xb3,0xb3,0x3e,0xec,0x97,0x0c,0xd3,0xfd,0xa7,0xc1,0xa1,0x97,0x67,0xc2,0x7b,0xa3
  db 0x78,0xbb,0xfe,0x16,0x8d,0x06,0x53,0x7e,0x87,0x0c,0x96,0x94,0x39,0x7b,0xda,0x4f
%endif
