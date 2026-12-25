; ---- sound through the T2: look, devices, speaker, microphone, /sound ----
; Written from docs/t2-audio.md; the sections named here are its. Nothing of this has run on a Mac.
; snd_look, snd_up, snd_play, snd_rec, snd_poll, snd_off (and snd_hello in t2chan.inc): arguments rsi rdi rcx, result rax, CF and
; [snderr] on failure. They do not ask: cmd_sound does. In the foreground only, never one inside another.
; No service, tool or firmware function leads here: a program and the model cannot make a sound or listen.
%ifdef ARM
snd_look:
snd_up:
snd_play:
snd_rec:
snd_off:
  mov dword [snderr],SE_ARM
  stc
  ret
snd_poll:
  xor eax,eax
  ret
cmd_sound:
  print `[/sound is for Intel Macs with a T2 chip]\n`
  ret
%else

SD_ID   equ 0                   ; a device
SD_NLEN equ 8
SD_NIN  equ 12                  ; streams, as the T2 counts them
SD_NOUT equ 16
SD_LIN  equ 20                  ; latencies and safety offsets, frames
SD_LOUT equ 24
SD_SIN  equ 28
SD_SOUT equ 32
SD_TAB  equ 36                  ; its place in the buffer table, -1: none
SD_NAME equ 40                  ; zeros after it
SD_IN   equ 168                 ; the first five streams each way
SD_OUT  equ SD_IN+5*ST_SIZE
SD_SIZE equ SD_OUT+5*ST_SIZE
ST_ID   equ 0                   ; a stream
ST_LAT  equ 8
ST_FOK  equ 12                  ; the format is known
ST_FMT  equ 16
ST_SIZE equ 56
FM_RATE equ 0                   ; a format
FM_ID   equ 8
FM_FLAG equ 12
FM_BPP  equ 16
FM_FPP  equ 20
FM_BPF  equ 24
FM_CH   equ 28
FM_BITS equ 32
SC_GLOB equ 0x676C6F62
SC_IN   equ 0x696E7074
SC_OUT  equ 0x6F757470
PR_UID  equ 0x75696420
PR_LTNC equ 0x6C746E63
PR_SAFT equ 0x73616674
PR_PFT  equ 0x70667420
F48000  equ 0x40E7700000000000
PLAY_MAX equ 480000             ; 10 s
AHEAD    equ 4800               ; 100 ms are written ahead: enough for a slow moment, and if fumeos hangs, this and
                                ; little more is what the T2 repeats (7.3)
REC_MAX  equ 240000             ; 5 s
FADE     equ 960
P_LO     equ 480                ; the device is certainly past the clock's position less this,
P_HI     equ 2880               ; and perhaps this far ahead of it (7.2)
P_SAFE   equ 480                ; and this much more is kept between us and the device when it writes
MIC_RING equ 16640

align 16, db 0
sn_hp1:  dq 0.964626231869,-1.929252463739,-1.928508485083,0.929996442395   ; b0 = b2, b1, a1, a2
sn_hp2:  dq 0.984818524786,-1.969637049571,-1.968877497386,0.970396601757
sn_hpm:  dq 0.992622542756,-1.985245085512,-1.985190657896,0.985299513128
sn_scal: dq 25.6015625          ; 6554 / 256: full scale in 16 bits becomes -20 dBFS in 24
sn_fade: dq 960.0
sn_8th:  dq 0.125               ; times 32, and from 24 bits to 16
sn_half: dq 0.5
sn_2p23: dq 8388608.0
sn_abs:  dq 0x7FFFFFFFFFFFFFFF
sn_mxc:  dd 0x1F80

; ---- the look (9.1) ----
snd_look:                       ; -> rax = 0 free, 1 busy, 2 unknown, 3 none, 4 shared (17.3). CF if it could not look
  push rbx
  push r12
  mov dword [snderr],0
  mov dword [sndsts],0
  cmp dword [sndst],SS_NEW
  jne .state
  lea rdi,[tcms]                ; no command given yet
  mov ecx,6
  or eax,-1
  rep stosd
  mov dword [lk_why],0
  mov byte [t2way],0
  call lk_conf
  jc .none
  call t2_tell
  call t2_who
  mov r12d,eax                  ; which way: the firmware's own channel, if there is one, or nothing (17.3)
  mov cl,1
  test al,1|32
  jz .way
  xor ecx,ecx
  test al,32
  jz .way
  mov cl,2
.way:
  mov [t2way],cl
  mov ecx,eax
  and ecx,3                     ; held; a path through it
  shl ecx,1
  test al,8
  jz .w1
  or ecx,1<<8
.w1:
  test al,4
  jnz .w2
  or ecx,1<<9
.w2:
  test al,16
  jz .w3
  or ecx,1<<11
.w3:
  test al,al
  jns .known
  or ecx,1<<16
.known:
  cmp byte [t2way],2
  jne .w5
  test al,64
  jz .w4
  or ecx,1<<13
.w4:
  mov eax,[lk_cfg+4]            ; the firmware's driver has switched both on
  and eax,6
  cmp eax,6
  je .w6
  or ecx,1<<14
.w6:
  test dword [lk_why],1<<31
  jz .w5
  or ecx,1<<15
.w5:
  or [lk_why],ecx
  xor esi,esi                   ; an earlier copy of fumeos, which started this one?
  call t2_mark
  mov ecx,eax
  and ecx,TC_KEEP
  mov [t2mkhi],ecx
  test al,1                     ; its session did not end in good order
  jz .m
  or dword [lk_why],1<<12
.m:
  test al,4
  jz .regs
  mov esi,1
  call snd_sign
  print `  THE MICROPHONE MAY STILL BE ON, from before this version of fumeos: restart the Mac\n`
.regs:
  test r12b,1|32                ; the mailbox and the time are the firmware's: not even read
  jnz .say
  call lk_regs
.say:
  mov ecx,[lk_why]
  mov ebx,4                     ; shared
  and ecx,LK_SHAR
  cmp byte [t2way],2
  je .rule
  mov ecx,[lk_why]
  xor ebx,ebx                   ; free
  and ecx,0x1FFF                ; the reasons of the rule
.rule:
  test ecx,ecx
  jz .v
  mov ebx,3
  test cl,1
  jnz .v
  mov ebx,1
  test ecx,LK_BUSY
  jnz .v
  mov ebx,2
.v:
  lea rsi,[lk_verd]
  mov eax,ebx
  shl eax,5
  add rsi,rax
  call puts
  xor r12d,r12d
.r:
  bt dword [lk_why],r12d
  jnc .rn
  print `    `
  lea rsi,[lk_reas]
  mov eax,r12d
  shl eax,6
  add rsi,rax
  call puts
  print `\n`
.rn:
  inc r12d
  cmp r12d,17
  jb .r
  cmp byte [t2way],2
  jne .rd
  cmp ebx,4
  jne .rs
  print `    That is how it should be: fumeos can open two queues of its own beside the firmware's\n`
.rs:
  print `    sessions like that since the Mac started: `
  mov eax,[t2mkhi]
  shr eax,8
  call putdec
  print ` of 4\n`
.rd:
  mov eax,ebx
  test ebx,ebx
  jz .ok
  lea rcx,[.errs]
  movzx eax,byte [rcx+rbx]
  mov [snderr],eax
  mov eax,ebx
.ok:
  clc
  jmp .x
.none:
  mov dword [lk_why],1
  call t2_tell                  ; it may still be good to know what there is
  jmp .say
.state:
  mov dword [snderr],SE_STATE
  mov eax,2
  stc
.x:
  pop r12
  pop rbx
  ret
.errs: db 0,SE_BUSY,SE_UNKNOWN,SE_NONE,0

lk_verd:
  db '  verdict: FREE',10,0
  times 32-($-lk_verd) db 0
.b:
  db '  verdict: BUSY',10,0
  times 32-($-.b) db 0
.u:
  db '  verdict: UNKNOWN',10,0
  times 32-($-.u) db 0
.n:
  db '  verdict: NONE',10,0
  times 32-($-.n) db 0
.s:
  db '  verdict: SHARED',10,0
  times 32-($-.s) db 0
%macro lkr 1
%%s: db %1
  times 64-($-%%s) db 0
%endmacro
LK_BUSY equ 0x83E               ; these mean BUSY; the first: NONE; the others: UNKNOWN
LK_SHAR equ 0xF8C1              ; and in the shared way only these count: 0, 6, 7, 11, 12 and what follows
lk_reas:
  lkr 'no T2 with sound, or the firmware gave it no addresses'
  lkr 'a driver of the firmware holds the bridge'
  lkr 'USB or a keyboard goes through the bridge'
  lkr 'a reply is waiting for somebody in the mailbox'
  lkr 'somebody is telling the T2 the time'
  lkr 'somebody has begun a session with the T2'
  lkr 'the bridge is not, or not surely, in its working state (D0)'
  lkr 'function 0 may not master the bus'
  lkr 'the firmware left a question open'
  lkr 'no keyboard was found that surely goes another way'
  lkr 'the time registers show something unexpected'
  lkr 'a driver of the firmware holds the audio function'
  lkr 'fumeos used the T2, and it did not end well: restart the Mac'
  lkr 'nobody can say whether a driver holds the audio function'
  lkr 'the bridge does not decode memory, or is no bus master'
  lkr 'the audio function is not, or not surely, in D0'
  lkr 'and its driver is not the version that fumeos knows'

lk_conf:                        ; the configurations -> [lk_cfg], printed. CF: something is missing
  push rbx
  push r12
  push r13
  mov esi,T2_C0
  xor edi,edi
  call sg_rd
  jc .r
  cmp eax,0x2005106B
  jne .no
  xor ebx,ebx                   ; function 1, then 3
.f:
  lea r12,[lk_cfg]
  mov eax,ebx
  shl eax,8
  add r12,rax
  mov esi,T2_C1
  test ebx,ebx
  jz .rd
  mov esi,T2_C3
.rd:
  xor edi,edi
.l:
  call sg_rd
  jc .r
  mov [r12+rdi],eax
  add edi,4
  cmp edi,0x28
  jb .l
  mov edi,0x34                  ; the list of capabilities
  call sg_rd
  jc .r
  mov [r12+0x34],eax
  mov eax,0x1801106B
  test ebx,ebx
  jz .id
  mov eax,0x1803106B
.id:
  cmp [r12],eax
  jne .no
  print `  T2 function `
  lea eax,[rbx+rbx+1]
  call putdec
  print `: command `
  mov ax,[r12+4]
  call puthex16
  print `, status `
  mov ax,[r12+6]
  call puthex16
  print `, revision `
  mov al,[r12+8]
  call puthexb
  print `, windows`
  mov r13d,0x10
.b:
  print ` `
  mov eax,[r12+r13+4]
  shl rax,32
  mov ecx,[r12+r13]
  or rax,rcx
  call puthex64
  mov ecx,[r12+r13]
  and ecx,-16
  mov eax,[r12+r13+4]
  or eax,ecx
  jz .zero
  mov ecx,[r12+r13]
  and ecx,7
  cmp ecx,4                     ; memory, 64 bits
  je .bn
.zero:
  or dword [lk_why],1
.bn:
  add r13d,8
  cmp r13d,0x28
  jb .b
  call lk_caps
  inc ebx
  cmp ebx,2
  jb .f
  mov esi,T2_C0                 ; function 0 as bus master: without it the T2 takes no DMA for function 1
  mov edi,4
  call sg_rd
  jc .r
  push rax
  print `  T2 function 0: command `
  call puthex16
  print `\n`
  pop rax
  test al,4
  jnz .ok
  or dword [lk_why],1<<7
.ok:
  test byte [lk_why],1
  jz .r                         ; CF clear
.no:
  stc
.r:
  pop r13
  pop r12
  pop rbx
  ret

lk_caps:                        ; ebx, r12 as above: power state and MSI, and the end of the line. Sets bit 6 of
  push r13                      ; [lk_why] unless function 1 says that it is in D0. All functions of a T2 can say
  push r14                      ; so (2): one that does not, or a list without an end, is nothing we know
  push r15
  mov r15d,1                    ; not known to be in D0
  test dword [r12+4],1<<20
  jz .d
  mov r13d,[r12+0x34]
  mov r14d,48
.l:
  and r13d,0xFC
  cmp r13d,0x40
  jb .d
  dec r14d
  jz .d
  call .rd
  jc .d
  mov ecx,eax
  shr ecx,8
  push rcx
  cmp al,1
  je .pm
  cmp al,5
  jne .n
  bt eax,16
  jc .msi
  print `, MSI off`
  jmp .n
.msi:
  print `, MSI on`
  jmp .n
.pm:
  add r13d,4
  call .rd
  jc .n
  and eax,3
  push rax
  print `, power state D`
  call putdec
  pop rax
  mov r15d,eax
.n:
  pop r13
  jmp .l
.d:
  print `\n`
  test r15d,r15d
  jz .d0
  mov ecx,1<<6
  test ebx,ebx
  jz .bit
  mov ecx,1<<31                 ; function 3: no reason in the rule, but snd_up wants it too
.bit:
  or [lk_why],ecx
.d0:
  pop r15
  pop r14
  pop r13
  ret
.rd:
  mov edi,r13d
  mov esi,T2_C1
  test ebx,ebx
  jz sg_rd
  mov esi,T2_C3
  jmp sg_rd

lk_regs:                        ; is somebody using the mailbox? Reasons into [lk_why]. Reads three registers, and
  push rbx                      ; only if function 1 decodes memory and works
  push r12
  test byte [lk_cfg+4],2
  jz .r
  test dword [lk_why],1<<6
  jnz .r
  mov esi,T2_MB
  mov edi,0x108
  call sg_rd
  jc .fail
  mov r12d,eax
  xor ebx,ebx
.t:
  test ebx,ebx
  jz .t0
  mov ecx,300000
  call t2_stall
.t0:
  mov edi,T2_THI
  call sg_rd
  jc .fail
  lea rdx,[lk_t]
  mov [rdx+rbx*8],eax
  mov edi,T2_TLO
  call sg_rd
  jc .fail
  mov [rdx+rbx*8+4],eax
  inc ebx
  cmp ebx,4
  jb .t
  print `  mailbox `
  mov eax,r12d
  call puthex32
  print `, time`
  xor ebx,ebx
.p:
  print ` `
  lea rdx,[lk_t]
  mov eax,[rdx+rbx*8]
  call puthex32
  mov eax,[rdx+rbx*8+4]
  call puthex32
  mov rax,[rdx+rbx*8]
  cmp rax,[rdx]
  je .same
  or dword [lk_why],1<<4
.same:
  inc ebx
  cmp ebx,4
  jb .p
  print `\n`
  test r12d,0xF00000
  jz .now
  or dword [lk_why],1<<3
.now:
  mov eax,[lk_t]
  mov ecx,[lk_t+4]
  test eax,eax
  jnz .ff
  test ecx,ecx
  jz .r                         ; never begun
.ff:
  cmp eax,-1
  jne .odd
  cmp ecx,0xFFFFFFFE            ; stopped
  je .r
  cmp ecx,0xFFFFFFFC
  je .beg
  cmp ecx,0xFFFFFFFD
  jne .odd
.beg:
  or dword [lk_why],1<<5
  jmp .r
.odd:
  or dword [lk_why],1<<10
  jmp .r
.fail:
  or dword [lk_why],1<<8
.r:
  pop r12
  pop rbx
  ret

; ---- up (7.1) ----
snd_up:                         ; CF if not up
  push rbx
  push r12
  call snd_look
  jc .no
  cmp eax,4
  je .shared
  test eax,eax
  jnz .no
  test dword [lk_why],1<<31
  jz .d0
  print `  function 3 of the T2 is not, or not surely, in its working state (D0)\n`
  mov eax,SE_UNKNOWN
  jmp .err
.d0:
  mov esi,TM_SIZE
  mov edi,1
  call t2_alloc
  mov ebx,SE_MEM
  jc .errb
  mov [t2mem],rax
  mov [t2dma],rdx
  test edx,4095
  jnz .free
  mov rcx,rdx
  add rcx,TM_SIZE
  jc .free
  mov rax,0x100000000
  cmp rcx,rax
  ja .free
  mov byte [t2wrt],1
  movzx eax,word [lk_cfg+4]     ; as it was, for the end
  or eax,1<<16
  mov [t2c1],eax
  mov eax,[lk_cfg+4]
  test al,2
  jnz .bm
  movzx eax,ax                  ; it did not decode: now it does, and we look before anything else
  or eax,2
  mov r12d,eax
  t2wr T2_C1,4,r12d
  jc .stop
  mov [lk_cfg+4],r12d
  call lk_regs
  mov ebx,SE_UNKNOWN
  mov eax,[lk_why]
  test eax,eax
  jz .bm
  test eax,LK_BUSY
  jz .say
  mov ebx,SE_BUSY
.say:
  print `  now that the bridge can be read: it is in use, or nobody can tell\n`
  jmp .free
.bm:
  t2rd T2_C1,4
  jc .stop
  movzx r12d,ax
  or r12d,6
  t2wr T2_C1,4,r12d
  jc .stop
  mov ebx,SE_MEM
  mov esi,1                     ; should another copy of fumeos be started from this one: it has to know
  call t2_mset
  jc .free
  mov dword [sndst],SS_UP       ; from here on the T2 may know our addresses: nothing is freed any more
  call t2_open
  jc .no
  jmp .f3
.shared:                        ; beside the firmware's queues (17.5)
  test dword [t2mkhi],TC_HELLO
  jnz .tried
  print `  /sound hello has to end well first\n`
  mov eax,SE_STATE
  jmp .err
.tried:
  call tc_begin
  jc .no
.f3:
  t2rd T2_C3,4
  jc .no
  movzx r12d,ax
  mov ecx,r12d
  or ecx,1<<16
  mov [t2c3],ecx
  or r12d,2
  cmp byte [t2way],2            ; there it masters the bus only for a recording (tc_master)
  je .f3w
  or r12d,4
.f3w:
  t2wr T2_C3,4,r12d
  jc .no
  call t2_hello
  jc .no
  call sd_list
  jc .no
  call sd_table
  jc .no
  call sd_print
  jc .no
  call sd_stale
  jc .die
  call sd_speaker
  cmp dword [sndspe],0
  jne .nospk
  mov ecx,[sndrng]              ; the whole ring silent, once
  mov [sndw],rcx
  mov qword [sndz],0
  call snd_hush
  jc .no
  jmp .acc
.nospk:
  mov eax,[sndspe]
  call snd_err
.acc:
  cmp byte [t2tabk],0           ; a table that makes no sense: nothing will run, and what the T2 would do with it
  je .on                        ; nobody knows. Access stays off
  call snd_accon
  jc .die
.on:
  clc
  jmp .r
.die:
  mov eax,[snderr]
  call t2_die
  jmp .no
.stop:                          ; the gate said no (SE_RANGE), before anything was begun
  mov ebx,SE_RANGE
.free:
  call t2_cmdb                  ; the command registers as they were
  mov byte [t2wrt],0
  mov rsi,[t2mem]
  call t2_free
  mov qword [t2mem],0
  mov qword [t2dma],0
.errb:
  mov eax,ebx
.err:
  call snd_err
.no:
  stc
.r:
  pop r12
  pop rbx
  ret

snd_accon:                      ; access on, for snd_up only (20). If the T2 refuses: off, a second, and on again. If it
  call .two                     ; refuses that too: go on, as Linux does without knowing, but [t2deny] keeps the status:
  jc .r                         ; then nothing is recorded, and a silent run comes before the first sound.
  cmp dword [t2rst],0           ; CF and [snderr]: the session has to end
  je .r
  xor ecx,ecx
  call snd_acc                  ; this has to work, as ever
  jc .r
  print `  access off: status 0. Once more in a second\n`
  push rbx
  mov ebx,200
.w:
  call t2_poll
  jc .dead
  mov ecx,5000
  call t2_stall
  dec ebx
  jnz .w
  pop rbx
  call .two
  jc .r
  mov eax,[t2rst]
  test eax,eax                  ; clears CF
  jz .good
  mov [t2deny],eax
  cmp byte [t2way],2            ; the own way has function 3 as bus master from the start
  jne .on
  call sd_empty                 ; Linux has it on, too. Only if no input stream has an address for the T2 to write to
  jc .r
  jnz .left
  xor ecx,ecx
  call snd_acc
  jc .r
  mov esi,1
  call tc_master
  jc .r
  print `  no input stream in the table. Again, with function 3 as bus master\n`
  call .two
  jc .r
  mov eax,[t2rst]
  test eax,eax
  jnz .no
  mov [t2deny],eax
  mov byte [t2bmup],1
  jmp .good
.no:
  xor esi,esi
  call tc_master
  jc .r
.on:
  print `  refused again. fumeos goes on: a run without sound will show whether the T2 plays\n`
  clc
.r: ret
.left:
  print `  the table has input streams: function 3 stays no bus master\n`
  jmp .on
.good:
  print `  this time the T2 agreed\n`
  clc
  ret
.dead:
  pop rbx
  stc
  ret
.two:                           ; ask for it. A status is no failure here, but all of it is shown
  xor esi,esi
  mov ecx,32
  call t2_new
  mov qword [t2tx+21],2
  mov byte [t2acc],1            ; from here on every end takes it back
  push rbx
  call t2_now
  mov rbx,rax
  mov ecx,29
  call t2_must
  jc .tr
  cmp dword [t2rst],0
  je .tr
  call t2_now
  sub rax,rbx
  xor edx,edx
  mov ecx,1000
  div rcx
  print `  after `
  call putdec
  print ` us. Sent:`
  lea rbx,[t2tx]
  mov ecx,29
  call .hex
  print `  answer:`
  lea rbx,[t2rp]
  mov ecx,[t2rpn]
  call .hex
  mov edi,[t2tab]               ; the table's flags word (6)
  add edi,8
  call sm_rd
  jc .tr
  print `  the table's flags: `
  call puthex32
  print `\n`
  clc
.tr:
  pop rbx
  ret
.hex:                           ; rbx = bytes, ecx = how many, 64 at most
  mov eax,64
  cmp ecx,eax
  cmova ecx,eax
.h:
  test ecx,ecx
  jz .he
  push rcx
  mov eax,' '
  call outc
  movzx eax,byte [rbx]
  call puthexb
  pop rcx
  inc rbx
  dec ecx
  jmp .h
.he:
  print `\n`
  ret

sd_empty:                       ; ZF if all input streams of all devices in the table are without buffers. CF: session over
  push rbx
  push r12
  push r13
  mov edi,[t2tab]
  add edi,12
  call sm_rd
  jc .r
  movzx r12d,al
  mov ebx,[t2tab]
  add ebx,16+132
.d:
  test r12d,r12d
  jz .r                         ; ZF, CF clear
  xor r13d,r13d
.s:
  imul edi,r13d,4836            ; count, address, size (6.2)
  add edi,ebx
  xor edx,edx
  mov ecx,5
.w:
  call sm_rd
  jc .r
  or edx,eax
  add edi,4
  dec ecx
  jnz .w
  test edx,edx
  jnz .r
  inc r13d
  cmp r13d,5
  jb .s
  add ebx,T2_DEVN
  dec r12d
  jmp .d
.r:
  pop r13
  pop r12
  pop rbx
  ret

snd_acc:                        ; ecx = 0 or 2: SET_REMOTE_ACCESS. CF and [snderr] if it did not work
  push rcx
  xor esi,esi
  mov ecx,32
  call t2_new
  pop rcx
  mov [t2tx+21],rcx
  test ecx,ecx
  jz .off
  mov byte [t2acc],1
.off:
  push rcx
  mov ecx,29
  call t2_must
  pop rcx
  jc .r
  test ecx,ecx
  jz .must
  cmp dword [t2deny],0          ; it refuses every time, and plays all the same: only the same refusal passes (22)
  je .must
  push rax
  mov eax,[t2rst]
  cmp eax,[t2deny]
  je .same
  test eax,eax
  jnz .other
  print `  with the microphone in the table, or just out of it, the T2 agreed\n`
.same:
  pop rax
  clc
  ret
.other:
  pop rax
.must:
  call t2_okst
  jc .r
  test ecx,ecx                  ; clears CF
  jnz .r
  mov byte [t2acc],0            ; only now: it can refuse
.r: ret

; ---- the devices ----
sd_at:                          ; eax = which -> rbx
  imul eax,eax,SD_SIZE
  lea rbx,[snddv]
  add rbx,rax
  ret

sd_list:                        ; ask for all of them. CF: the session is over
  push rbx
  push rbp
  push r12
  push r13
  push r14
  push r15
  mov dword [sndnd],0
  mov dword [sndspk],-1
  mov dword [sndmic],-1
  xor esi,esi
  mov ecx,101
  call t2_new
  mov ecx,21
  call t2_must
  jc .r
  call sd_count
  jc .bad
  mov r12d,20                   ; more than the table can hold: the first 20
  cmp eax,r12d
  jae .n
  mov r12d,eax
.n:
  lea rsi,[t2rp+29]             ; the numbers, before the next response comes
  lea rdi,[snddv]
  xor ecx,ecx
.ids:
  cmp ecx,r12d
  jae .idd
  mov rax,[rsi+rcx*8]
  mov [rdi+SD_ID],rax
  add rdi,SD_SIZE
  inc ecx
  jmp .ids
.idd:
  xor r13d,r13d                 ; asked, and kept: a device without a name or streams is left out
.d:
  cmp r13d,r12d
  jae .ok
  mov eax,r13d
  call sd_at
  mov r14,[rbx+SD_ID]
  mov eax,[sndnd]
  call sd_at
  mov rdi,rbx
  xor eax,eax
  mov ecx,SD_SIZE/8
  rep stosq
  mov [rbx+SD_ID],r14
  mov dword [rbx+SD_TAB],-1
  inc r13d
  call sd_ask
  jnc .kept
  cmp byte [t2ses],1
  jne .no
  print `  the T2's device `
  mov rax,r14
  call puthex64
  print ` does not say what it is: left out\n`
  jmp .d
.kept:
  mov eax,[sndnd]
  lea rsi,[sn_spk]
  cmp dword [sndspk],-1
  jne .m
  call sd_is
  jne .m
  mov [sndspk],eax
.m:
  lea rsi,[sn_mic]
  cmp dword [sndmic],-1
  jne .k
  call sd_is
  jne .k
  mov [sndmic],eax
.k:
  inc dword [sndnd]
  jmp .d
.ok:
  clc
  jmp .r
.bad:
  mov eax,SE_BAD
  call t2_die
.no:
  stc
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret
sn_spk: db 'Speaker',0
sn_mic: db 'Digital Mic',0

sd_is:                          ; rbx = device, rsi = asciz: ZF if that is its whole name. Preserves rax rbx
  push rax
  lea rdi,[rbx+SD_NAME]
  mov ecx,[rbx+SD_NLEN]
.l:
  lodsb
  test al,al
  jz .e
  test ecx,ecx
  jz .no
  dec ecx
  cmp al,[rdi]
  jne .r
  inc rdi
  jmp .l
.e:
  test ecx,ecx
  jmp .r
.no:
  cmp ecx,1                     ; ZF clear
.r:
  pop rax
  ret

sd_count:                       ; the response in t2rp is a list: rax = how many. CF if there are not so many
  mov ecx,[t2rpn]
  sub ecx,29
  jb .r
  shr ecx,3
  mov rax,[t2rp+21]
  cmp rcx,rax                   ; CF if more are said to be there
.r: ret

sd_ask:                         ; rbx = device with its number: the rest. CF if it is to be left out
  push r12
  mov rsi,[rbx+SD_ID]
  mov ecx,PR_UID
  mov edx,SC_GLOB
  mov rdi,rsi
  call t2_prop
  jc .r
  test rax,rax
  jz .no
  cmp rax,128
  ja .no
  mov [rbx+SD_NLEN],eax
  mov ecx,eax
  lea rsi,[t2rp+49]
  lea rdi,[rbx+SD_NAME]
  rep movsb
  xor ecx,ecx                   ; up to a zero, should the T2 count one: the rest is no name
.z:
  cmp ecx,[rbx+SD_NLEN]
  jae .zd
  cmp byte [rbx+SD_NAME+rcx],0
  je .cut
  inc ecx
  jmp .z
.cut:
  test ecx,ecx
  jz .no
  mov [rbx+SD_NLEN],ecx
  lea rdi,[rbx+SD_NAME+rcx]
  neg ecx
  add ecx,128
  xor eax,eax
  rep stosb
.zd:
  mov ecx,PR_LTNC
  mov edx,SC_IN
  call .num
  jc .r
  mov [rbx+SD_LIN],eax
  mov ecx,PR_LTNC
  mov edx,SC_OUT
  call .num
  jc .r
  mov [rbx+SD_LOUT],eax
  mov ecx,PR_SAFT
  mov edx,SC_IN
  call .num
  jc .r
  mov [rbx+SD_SIN],eax
  mov ecx,PR_SAFT
  mov edx,SC_OUT
  call .num
  jc .r
  mov [rbx+SD_SOUT],eax
  mov ecx,24
  lea r12,[rbx+SD_IN]
  call .streams
  jc .r
  mov [rbx+SD_NIN],eax
  mov ecx,26
  lea r12,[rbx+SD_OUT]
  call .streams
  jc .r
  mov [rbx+SD_NOUT],eax
  clc
  jmp .r
.no:
  stc
.r:
  pop r12
  ret
.num:                           ; ecx, edx: a number of the device -> eax, 0 if there is none. CF: session over
  mov rdi,[rbx+SD_ID]
.num2:
  mov rsi,[rbx+SD_ID]
  call t2_prop
  jc .n0
  cmp rax,4
  jb .n0
  mov eax,[t2rp+49]
  clc
  ret
.n0:
  xor eax,eax
  cmp byte [t2ses],1            ; CF if 0, which it is not in here
  je .nr
  stc
.nr: ret
.streams:                       ; ecx = message, r12 = place for five -> eax = how many. CF: leave it out
  push r13
  push r14
  mov rsi,[rbx+SD_ID]
  call t2_new
  mov ecx,21
  call t2_must
  jc .sr
  call sd_count
  jc .sr
  mov r14d,eax
  mov r13d,5
  cmp eax,r13d
  jae .s5
  mov r13d,eax
.s5:
  xor ecx,ecx
  lea rsi,[t2rp+29]
  mov rdi,r12
.sc:
  cmp ecx,r13d
  jae .sl
  mov rax,[rsi+rcx*8]
  mov [rdi+ST_ID],rax
  add rdi,ST_SIZE
  inc ecx
  jmp .sc
.sl:
  test r13d,r13d
  jz .sd
  call sd_fmt
  jc .sr
  mov rdi,[r12+ST_ID]
  mov ecx,PR_LTNC
  mov edx,SC_GLOB
  call .num2
  jc .sr
  mov [r12+ST_LAT],eax
  add r12,ST_SIZE
  dec r13d
  jmp .sl
.sd:
  mov eax,r14d
  clc
.sr:
  pop r14
  pop r13
  ret

sd_fmt:                         ; rbx = device, r12 = its stream: read the format. CF: the session is over
  mov dword [r12+ST_FOK],0
  mov rsi,[rbx+SD_ID]
  mov rdi,[r12+ST_ID]
  mov ecx,PR_PFT
  mov edx,SC_GLOB
  call t2_prop
  jc .no
  cmp rax,40
  jne .no
  lea rsi,[t2rp+49]
  lea rdi,[r12+ST_FMT]
  mov ecx,5
  rep movsq
  mov dword [r12+ST_FOK],1
.no:
  cmp byte [t2ses],1
  je .r
  stc
.r: ret

sd_fresh:                       ; the same just before use. From here on [sndfch] tells if it changes (5.3)
  mov rax,[rbx+SD_ID]
  mov [sndfdv],rax
  mov byte [sndfch],0
  jmp sd_fmt

; ---- the shared memory (6) ----
sm_rd:                          ; edi = offset in the window -> eax. CF: refused, session over
  mov esi,T2_SM
  jmp snd_rd
sm_wr:                          ; edi = offset, ecx = value
  mov esi,T2_SM
  jmp snd_wr

sd_table:                       ; the table, and who is in it. CF: the session is over. A senseless table: no
  push rbx                      ; speaker, [sndspe] says why
  push rbp
  push r12
  push r13
  push r14
  push r15
  mov dword [sndspe],SE_BAD
  t2rd T2_SW,0xC000
  jc .r
  mov r12d,eax
  t2rd T2_SW,0xC004
  jc .r
  mov r13d,eax
  t2rd T2_SW,0xC008
  jc .r
  mov r14d,eax
  print `  shared memory: version `
  mov eax,r12d
  call puthex32
  print `, mark `
  mov eax,r13d
  call puthex32
  print `, table at `
  mov eax,r14d
  call puthex32
  cmp r12d,3
  jb .bad
  cmp r13d,0x19870423
  jne .bad
  test r14d,3
  jnz .bad
  cmp r14d,T2_WIN-T2_TABN
  ja .bad
  mov [t2tab],r14d
  mov byte [t2tabk],1
  lea edi,[r14+4]
  call sm_rd
  jc .r
  cmp eax,0x19870423
  jne .bad
  lea edi,[r14+12]
  call sm_rd
  jc .r
  movzx r12d,al                 ; devices
  print `, devices `
  mov eax,r12d
  call putdec
  cmp r12d,20
  ja .bad
  print `\n`
  mov dword [sndspe],0
  xor r13d,r13d                 ; one of our list
.d:
  cmp r13d,[sndnd]
  jae .ok
  mov eax,r13d
  call sd_at
  xor r15d,r15d                 ; against each there
.t:
  cmp r15d,r12d
  jae .dn
  mov ebp,T2_DEVN
  imul ebp,r15d
  lea ebp,[rbp+r14+16]
  call .same
  jc .r
  je .hit
  inc r15d
  jmp .t
.hit:
  mov [rbx+SD_TAB],r15d
.dn:
  inc r13d
  jmp .d
.bad:                           ; nothing of it is used
  mov byte [t2tabk],0
  print `: not as it should be\n`
.ok:
  clc
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret
.same:                          ; ebp = an entry: ZF if it begins with the name of rbx and that is all of it. CF: over
  xor edx,edx
.c:
  mov edi,edx                   ; one byte: the dword it is in
  and edi,-4
  add edi,ebp
  call sm_rd
  jc .cr
  mov ecx,edx
  and ecx,3
  shl ecx,3
  shr eax,cl
  cmp edx,[rbx+SD_NLEN]
  je .end
  lea rcx,[rbx+SD_NAME]
  cmp al,[rcx+rdx]
  jne .cno
  inc edx
  cmp edx,128
  jb .c
.yes:
  cmp eax,eax
  ret
.end:                           ; behind it: rubbish, but no longer name
  cmp al,' '
  je .cno
  cmp al,'0'
  jb .yes
  cmp al,'9'
  jbe .cno
  or al,32
  cmp al,'a'
  jb .yes
  cmp al,'z'
  ja .yes
.cno:
  or eax,1                      ; ZF and CF clear
.cr: ret

sd_stale:                       ; before the T2 may use the table: input streams an earlier owner left there, with
  push rbx                      ; addresses in this Mac's memory which may be anybody's now, are taken out, as Linux
  push r12                      ; does. CF and [snderr] if that did not work
  push r13
  push r14
  cmp byte [t2tabk],0
  je .ok
  mov edi,[t2tab]
  add edi,12
  call sm_rd
  jc .r
  movzx r12d,al
  xor r13d,r13d
  xor r14d,r14d                 ; 1: remote access is off, for certain
.d:
  cmp r13d,r12d
  jae .ok
  cmp r13d,20
  jae .ok
  imul ebx,r13d,T2_DEVN
  add ebx,[t2tab]
  add ebx,16+128                ; the counts; 4 after them stream 0: buffers, address, size
  mov edi,ebx
  call sm_rd
  jc .r
  movzx edx,al
  lea edi,[rbx+4]
.l:
  call sm_rd
  jc .r
  or edx,eax
  add edi,4
  lea eax,[rbx+24]
  cmp edi,eax
  jb .l
  test edx,edx
  jz .n
  test r14d,r14d
  jnz .off
  inc r14d
  print `  an earlier owner's address for recording is still in the table: taken out\n`
  xor ecx,ecx
  call snd_acc
  jc .r
.off:
  mov byte [t2clr],1
  mov edi,ebx
  call sm_rd
  mov ecx,eax
  xor cl,cl
  call sm_wr
  xor ecx,ecx
.w:
  add edi,4
  call sm_wr
  lea eax,[rbx+20]
  cmp edi,eax
  jb .w
  mov byte [t2clr],0
  cmp byte [t2ses],1
  jne .no
.n:
  inc r13d
  jmp .d
.ok:
  mfence
  clc
  jmp .r
.no:
  stc
.r:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

sd_ring:                        ; rbx = device in the table, edx = 0 its input stream 0, 24180 its output stream 0
  push r12                      ; -> r8d = streams that way, r9d = buffers, r10 = address, r11 = size. CF: over
  mov r12d,[rbx+SD_TAB]
  imul r12d,r12d,T2_DEVN
  add r12d,[t2tab]
  add r12d,16
  lea edi,[r12+128]
  call sm_rd
  jc .r
  test edx,edx
  jz .in
  shr eax,8
.in:
  movzx r8d,al
  lea r12d,[r12+rdx+132]
  mov edi,r12d
  call sm_rd
  jc .r
  movzx r9d,al
  lea edi,[r12+8]
  call sm_rd
  jc .r
  mov r10,rax
  shl r10,32
  lea edi,[r12+4]
  call sm_rd
  jc .r
  or r10,rax
  lea edi,[r12+16]
  call sm_rd
  jc .r
  mov r11,rax
  shl r11,32
  lea edi,[r12+12]
  call sm_rd
  jc .r
  or r11,rax
  clc
.r:
  pop r12
  ret

sd_name:                        ; rbx = device: its name, whatever is in it
  push rcx
  push rdx
  lea rdx,[rbx+SD_NAME]
  xor ecx,ecx
.l:
  cmp ecx,[rbx+SD_NLEN]
  jae .r
  movzx eax,byte [rdx+rcx]
  cmp eax,' '
  jb .q
  cmp eax,126
  jbe .o
.q:
  mov eax,'?'
.o:
  call outc
  inc ecx
  jmp .l
.r:
  pop rdx
  pop rcx
  ret

sd_print:                       ; every device. CF: the session is over
  push rbx
  push r12
  push r13
  push r14
  push r15
  xor r12d,r12d
.d:
  cmp r12d,[sndnd]
  jae .ok
  mov eax,r12d
  call sd_at
  print `  device `
  mov rax,[rbx+SD_ID]
  call puthex64
  print `: `
  call sd_name
  print `, latency in `
  mov eax,[rbx+SD_LIN]
  call putdec
  print ` + `
  mov eax,[rbx+SD_SIN]
  call putdec
  print `, out `
  mov eax,[rbx+SD_LOUT]
  call putdec
  print ` + `
  mov eax,[rbx+SD_SOUT]
  call putdec
  print `\n`
  xor r13d,r13d                 ; in, then out
.w:
  mov r14d,[rbx+SD_NIN+r13*4]
  lea r15,[rbx+SD_IN]
  test r13d,r13d
  jz .c
  lea r15,[rbx+SD_OUT]
.c:
  test r14d,r14d
  jz .wn
  print `    `
  mov eax,r14d
  call putdec
  test r13d,r13d
  jnz .co
  print ` in`
  jmp .cn
.co:
  print ` out`
.cn:
  cmp r14d,5
  jbe .s
  mov r14d,5
.s:
  call .stream
  add r15,ST_SIZE
  dec r14d
  jnz .s
  cmp byte [t2tabk],0
  je .nl
  cmp dword [rbx+SD_TAB],-1
  je .nl
  xor edx,edx
  test r13d,r13d
  jz .ring
  mov edx,24180
.ring:
  call sd_ring
  jc .r
  print `; `
  mov eax,r9d
  call putdec
  print ` buffer at `
  mov rax,r10
  call puthex64
  print ` size `
  mov rax,r11
  call puthex64
.nl:
  print `\n`
  call t2_poll                  ; a slow screen must not stop the clock
  jc .r
.wn:
  inc r13d
  cmp r13d,2
  jb .w
  inc r12d
  jmp .d
.ok:
  clc
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret
.stream:                        ; r15 = stream
  print `; stream `
  mov eax,[r15+ST_ID]
  call puthex32
  print ` latency `
  mov eax,[r15+ST_LAT]
  call putdec
  cmp dword [r15+ST_FOK],0
  jne .fmt
  print `, no format`
  ret
.fmt:
  print `, rate `
  mov rax,[r15+ST_FMT+FM_RATE]
  mov rcx,F48000
  cmp rax,rcx
  jne .hex
  print `48000`
  jmp .id
.hex:
  call puthex64
.id:
  print `, `
  mov ecx,4
  mov edx,[r15+ST_FMT+FM_ID]
.idc:
  rol edx,8
  movzx eax,dl
  cmp al,' '
  jb .q
  cmp al,126
  jbe .o
.q:
  mov al,'?'
.o:
  call outc
  dec ecx
  jnz .idc
  print `, flags `
  mov eax,[r15+ST_FMT+FM_FLAG]
  call puthex32
  print `, `
  mov eax,[r15+ST_FMT+FM_BPP]
  call putdec
  print ` bytes and `
  mov eax,[r15+ST_FMT+FM_FPP]
  call putdec
  print ` frames a packet, `
  mov eax,[r15+ST_FMT+FM_BPF]
  call putdec
  print ` bytes a frame, `
  mov eax,[r15+ST_FMT+FM_CH]
  call putdec
  print ` channels of `
  mov eax,[r15+ST_FMT+FM_BITS]
  call putdec
  print ` bits`
  ret

sd_speaker:                     ; may the speaker be used? [sndspe] = 0 if so. Says it
  cmp dword [sndspe],0
  jne .no
  call sd_spk
  jc .r
  cmp dword [sndspe],0
  jne .no
  print `  the speaker is as expected\n`
.r: ret
.no:
  print `  no sound can be played: `
  mov eax,[sndspe]
  jmp sn_say

sd_spk:                         ; is it exactly what 10.2 says, and its ring where it was? [sndspe]. CF: over
  push rbx
  mov dword [sndspe],SE_DEV
  mov eax,[sndspk]
  cmp eax,-1
  je .say
  call sd_at
  cmp dword [rbx+SD_TAB],-1
  je .say
  mov dword [sndspe],SE_FORMAT
  cmp dword [rbx+SD_NOUT],1
  jne .say
  lea rdx,[rbx+SD_OUT]
  cmp dword [rdx+ST_FOK],1
  jne .say
  mov rcx,F48000
  cmp [rdx+ST_FMT+FM_RATE],rcx
  jne .say
  cmp dword [rdx+ST_FMT+FM_ID],'mcpl'
  jne .say
  mov eax,[rdx+ST_FMT+FM_FLAG]
  and eax,~64
  cmp eax,4
  jne .say
  cmp dword [rdx+ST_FMT+FM_BPP],24
  jne .say
  cmp dword [rdx+ST_FMT+FM_FPP],1
  jne .say
  cmp dword [rdx+ST_FMT+FM_BPF],24
  jne .say
  cmp dword [rdx+ST_FMT+FM_CH],6
  jne .say
  cmp dword [rdx+ST_FMT+FM_BITS],24
  jne .say
  mov edx,24180
  call sd_ring
  jc .r
  cmp r8d,1
  jne .say
  cmp r9d,1
  jne .say
  cmp r11,14400*24
  jb .say
  cmp r11,65536*24
  ja .say
  test r10,3
  jnz .say
  mov eax,T2_WIN
  cmp r10,rax
  jae .say
  lea rcx,[r10+r11]             ; its end
  cmp rcx,rax
  ja .say
  mov eax,[t2tab]               ; not over the table
  cmp rcx,rax
  jbe .free
  add eax,T2_TABN
  cmp r10,rax
  jb .say
.free:
  mov rax,r11
  xor edx,edx
  mov ecx,24
  div ecx
  test edx,edx
  jnz .say
  cmp dword [t2spkn],0
  je .new
  cmp [t2spk],r10d
  jne .say
  cmp [t2spkn],r11d
  jne .say
.new:
  mov [sndrng],eax
  mov [t2spk],r10d
  mov [t2spkn],r11d
  mov dword [sndspe],0
.say:
  clc
.r:
  pop rbx
  ret

; ---- the clock (7.2) ----
snd_pos:                        ; rax = time -> rax = frames since our base, as the last message has it. Preserves
  push rcx                      ; the rest
  push rdx
  sub rax,[sndthn]
  jnc .p
  xor eax,eax
.p:
  lea rax,[rax+rax*2]           ; 48000 / 10^9 = 3 / 62500
  xor edx,edx
  mov ecx,62500
  div rcx
  add rax,[sndthf]
  sub rax,[sndtbs]
  pop rdx
  pop rcx
  ret

snd_late:                       ; rax = position: CF if the device has overtaken us. Preserves all
  push rax
  cmp byte [sndrun],0
  je .no
  cmp byte [sndstm],0           ; a program's stream: stm_pump sees to that
  jne .no
  cmp dword [sndst],SS_REC
  je .rec
  push rcx
  mov rcx,[sndi]
  cmp rcx,[sndn]
  pop rcx
  jae .no                       ; all is written: nothing to be late with
  add rax,P_HI
  cmp [sndw],rax
  ja .no
.yes:
  pop rax
  stc
  ret
.rec:
  sub rax,[sndz]
  jl .no
  push rcx
  mov ecx,[sndrng]
  sub ecx,P_HI+P_SAFE           ; it may be writing there again
  cmp rcx,rax
  pop rcx
  jb .yes
.no:
  pop rax
  clc
  ret

snd_stamp:                      ; UPDATE_TIMESTAMP in t2rx, 45 bytes or more. Clobbers rax rcx rdx rsi rdi
  push rbx
  push r12
  push r13
  push r14
  mov rax,[sndio]
  test rax,rax
  jz .r
  cmp rax,[t2rx+5]
  jne .r
  cmp dword [sndter],0
  jne .r
  mov rbx,[t2rx+29]             ; restarted
  cmp rbx,1
  ja .r
  mov rax,[t2rx+37]             ; a whole number, not negative: from a 64-bit float
  xor r12d,r12d
  test rax,rax
  jz .s
  mov rcx,rax
  shr rcx,52                    ; sign and exponent
  sub ecx,1023
  jb .r
  cmp ecx,48                    ; far more than any run has. A negative one is above too
  ja .r
  mov rdx,0xFFFFFFFFFFFFF
  and rax,rdx
  inc rdx
  or rax,rdx
  neg ecx
  add ecx,52
  mov r12,rax
  shr r12,cl
  mov rdx,r12
  shl rdx,cl
  cmp rdx,rax
  jne .r
.s:
  call t2_now
  mov r14,rax                   ; received
  mov ecx,[t2four]              ; the first few are kept, to be printed
  dec ecx
  cmp ecx,4
  jae .kept
  lea rdx,[t2ftm]
  sub rax,[sndt0]
  mov [rdx+rcx*8],rax
  mov [rdx+rcx*8+t2ffr-t2ftm],r12
.kept:
  mov r13,[t2rx+21]             ; the T2's time for it, on our clock
  cmp byte [t2way],2
  jne .host
  cmp byte [sndrd],0            ; the shared way: nobody told the T2 the time. That of receipt takes its place, if
  jne .own                      ; the message cannot have lain there for long
  test ebx,ebx
  jz .hold
.first:
  mov [tchost],r13
  mov [tcrcv],r14
  mov rax,r14
  sub rax,[tcemp]
  cmp rax,TC_LATE
  jbe .own
  mov dword [sndter],SE_LATE
  jmp .r
.hold:                          ; not "restarted": perhaps from the run before. The MacBook Pro 16,1, which refuses access,
  mov rax,r14                   ; never says it (20). Two of them, one turn of the ring apart in frames and in time, are
  sub rax,[tcemp]               ; the clock of this run
  cmp rax,TC_LATE
  ja .r
  mov eax,[sndrng]
  mov ecx,62500
  mul rcx
  mov ecx,3
  div rcx                       ; one turn, ns
  mov rdx,r14
  sub rdx,[sndhtm]
  sub rdx,rax
  jns .h1
  neg rdx
.h1:
  mov eax,[sndrng]
  add rax,[sndhfr]
  mov [sndhfr],r12
  mov [sndhtm],r14
  cmp byte [sndhld],0
  mov byte [sndhld],1
  je .r
  cmp rax,r12
  jne .r
  cmp rdx,2*TC_LATE
  ja .r
  jmp .first
.host:
  cmp r13,[sndt0]
  jb .r                         ; from the run before
  cmp r13,r14
  ja .own
  mov rax,r14
  sub rax,r13
  mov rdx,rax
  shr rdx,40
  jnz .own
  lea rax,[rax+rax*2]
  xor edx,edx
  mov ecx,62500
  div rcx
  mov ecx,[sndrng]
  cmp rax,rcx
  jbe .t
.own:
  mov r13,r14
.t:
  cmp byte [sndrd],0
  jne .more
  mov rax,r12
  xor edx,edx
  mov ecx,[sndrng]
  div rcx
  mov rax,r12
  sub rax,rdx
  mov [sndtbs],rax
  mov [sndthf],r12
  mov [sndthn],r13
  mov byte [sndrd],1
  jmp .r
.more:
  mov rax,r14                   ; where we thought it was
  call snd_pos
  mov ecx,SE_LATE
  call snd_late
  jc .bad
  mov ecx,SE_CLOCK
  test ebx,ebx
  jz .cont
  cmp qword [sndthf],0
  jne .bad
.cont:
  cmp r12,[sndthf]
  jb .bad
  cmp byte [t2way],2
  jne .fresh
  mov rdx,r14
  sub rdx,[tcemp]
  cmp rdx,TC_LATE
  ja .r                         ; too old to correct the clock with
.fresh:
  mov rdx,rax
  push qword [sndthn]
  push qword [sndthf]
  mov [sndthn],r13
  mov [sndthf],r12
  mov rax,r14
  call snd_pos
  sub rax,rdx
  jns .abs
  neg rax
.abs:
  cmp rax,1920
  jbe .good
  pop qword [sndthf]
  pop qword [sndthn]
.bad:
  mov [sndter],ecx
  jmp .r
.good:
  add rsp,16
.r:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

snd_go:                         ; rax = device number: START_IO, and the first message about time. CF: eax = why.
  push rbx                      ; Whatever happens, snd_halt comes next
  mov byte [sndrd],0
  mov byte [sndhld],0
  mov byte [sndrun],0
  mov dword [sndter],0
  mov [sndio],rax
  mov dword [t2four],0
  mov rsi,rax
  xor ecx,ecx
  call t2_new
  call t2_now
  mov [sndt0],rax
  mov ecx,21
  call t2_must
  jc .dead
  call t2_okst
  jc .st
  call t2_now
  mov rbx,rax
.l:
  call t2_poll
  jc .dead
  mov eax,[sndter]
  test eax,eax
  jnz .no
  cmp byte [sndrd],0
  jne .ok
  call t2_now
  sub rax,rbx
  mov ecx,500*MS
  cmp byte [sndhld],0           ; one came, and the next must confirm it
  je .lim
  add ecx,ecx
.lim:
  cmp rax,rcx
  mov eax,SE_NOTS
  ja .no
  mov ecx,500
  call t2_stall
  jmp .l
.st:
  mov eax,SE_STATUS
  jmp .no
.dead:
  mov eax,[snderr]
.no:
  stc
  jmp .r
.ok:
  clc
.r:
  pop rbx
  ret

snd_times:                      ; the first messages 4 of the last run. Clobbers rax rcx rdx rsi rdi
  push rbx
  push r12
  xor ebx,ebx
  mov r12d,[t2four]
  cmp r12d,4
  jbe .l
  mov r12d,4
.l:
  cmp ebx,r12d
  jae .r
  print `  message about time after `
  lea rax,[t2ftm]
  mov rax,[rax+rbx*8]
  xor edx,edx
  mov ecx,MS
  div rcx
  call putdec
  print ` ms: frame `
  lea rax,[t2ffr]
  mov rax,[rax+rbx*8]
  call putdec
  print `\n`
  inc ebx
  jmp .l
.r:
  pop r12
  pop rbx
  ret

snd_halt:                       ; STOP_IO. CF: it was not answered as it should be, and the session is over
  mov rsi,[sndio]
  mov qword [sndio],0
  cmp byte [t2ses],1
  jne .no
  mov ecx,2
  call t2_new
  mov ecx,21
  mov byte [sndhlt],1
  call t2_must
  jc .no
  call t2_okst
  mov byte [sndhlt],0
  jnc .ok
  mov byte [sndhlt],1
  mov eax,SE_STATUS
  call t2_die
.no:
  stc
  ret
.ok:
  push rax
  call t2_now
  mov [sndoff],rax
  pop rax
  clc
  ret

snd_rest:                       ; half a second from the last STOP_IO to the next START_IO (20). CF: the session is over
  push rax
  push rbx
  push rcx
.l:
  mov rbx,[sndoff]
  test rbx,rbx                  ; clears CF
  jz .r
  call t2_now
  sub rax,rbx
  mov ecx,500*MS
  cmp rcx,rax
  jb .ok
  call t2_poll
  jc .r
  mov ecx,5000
  call t2_stall
  jmp .l
.ok:
  clc
.r:
  pop rcx
  pop rbx
  pop rax
  ret

; ---- the speaker (7.3, 10) ----
snd_hush:                       ; zero the ring from [sndz] to [sndw]. While a session goes on it is looked after.
  push rax                      ; CF: the session is over. Preserves the rest
  push rcx
  push rbx
  push r12
.l:
  mov rbx,[sndz]
  cmp rbx,[sndw]
  jae .ok
  mov r12d,240
.f:
  mov rax,rbx
  xor ecx,ecx
  call snd_quiet
  jc .r
  inc rbx
  mov [sndz],rbx
  cmp rbx,[sndw]
  jae .l
  dec r12d
  jnz .f
  cmp byte [t2dyg],0
  jne .l
  call t2_poll
  jnc .l
  jmp .r
.ok:
  clc
.r:
  pop r12
  pop rbx
  pop rcx
  pop rax
  ret

snd_quiet:                      ; rax = frame: silence there. CF: refused. Clobbers rax rcx
  push rdx
  xor ecx,ecx
  xor edx,edx
  call snd_frame
  pop rdx
  ret

snd_frame:                      ; rax = frame, ecx = left, edx = right: into the ring. CF: refused. Preserves all
  push rax
  push rbx
  push rcx
  push rdx
  push rsi
  push rdi
  push rdx
  push rcx
  xor edx,edx
  mov ecx,[sndrng]
  div rcx
  lea edi,[rdx+rdx*2]
  shl edi,3
  add edi,[t2spk]
  mov esi,T2_SM
  pop rcx
  call snd_wr                   ; the two woofers of a side get the same, always
  jc .bad
  add edi,4
  call snd_wr
  jc .bad
  add edi,4
  xor ecx,ecx                   ; the tweeter
  call snd_wr
  jc .bad
  pop rcx
  add edi,4
  call snd_wr
  jc .r
  add edi,4
  call snd_wr
  jc .r
  add edi,4
  xor ecx,ecx
  call snd_wr
  jmp .r
.bad:
  pop rcx
  stc
.r:
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rbx
  pop rax
  ret

snd_filt:                       ; xmm0 = sample, rsi = coefficients, rdi = memory (4 numbers) -> xmm0. Clobbers
  movsd xmm1,[rsi]              ; xmm1 xmm2
  mulsd xmm1,xmm0               ; b0 x
  movsd xmm2,[rdi]
  mulsd xmm2,[rsi+8]            ; b1 x1
  addsd xmm1,xmm2
  movsd xmm2,[rdi+8]
  mulsd xmm2,[rsi]              ; b2 x2
  addsd xmm1,xmm2
  movsd xmm2,[rdi+16]
  mulsd xmm2,[rsi+16]           ; a1 y1
  subsd xmm1,xmm2
  movsd xmm2,[rdi+24]
  mulsd xmm2,[rsi+24]           ; a2 y2
  subsd xmm1,xmm2
  movsd xmm2,[rdi]
  movsd [rdi+8],xmm2
  movsd [rdi],xmm0
  movsd xmm2,[rdi+16]
  movsd [rdi+24],xmm2
  movsd [rdi+16],xmm1
  movapd xmm0,xmm1
  ret

snd_mx0:                        ; our own rounding, and filters that know nothing
  stmxcsr [sndmxo]
  ldmxcsr [sn_mxc]
snd_fwipe:
  push rdi
  push rcx
  push rax
  lea rdi,[sndflt]
  mov ecx,16
  xor eax,eax
  rep stosq
  mov [sndsq],rax
  mov [sndmx],rax
  xorps xmm0,xmm0
  xorps xmm1,xmm1
  xorps xmm2,xmm2
  xorps xmm3,xmm3
  xorps xmm4,xmm4
  xorps xmm5,xmm5
  pop rax
  pop rcx
  pop rdi
  ret

snd_one:                        ; ecx = sample, 16 bits signed; rdi = memory of two filters; [sndi], [sndn] ->
  cvtsi2sd xmm0,ecx             ; eax = as the ring wants it
  lea rsi,[sn_hp1]
  call snd_filt
  lea rsi,[sn_hp2]
  add rdi,32
  call snd_filt
  mulsd xmm0,[sn_scal]
  mov rax,[sndi]                ; the fades: from the first frame, and to the last one
  mov rcx,[sndn]
  sub rcx,rax
  dec rcx
  cmp rax,rcx
  cmova rax,rcx
  cmp rax,FADE
  jae .full
  cvtsi2sd xmm1,rax
  mulsd xmm0,xmm1
  divsd xmm0,[sn_fade]
.full:
  cvtsd2si eax,xmm0
  ret

BLIND equ 2880                  ; frames: 60 ms
snd_play:                       ; rsi = samples, 48 kHz, signed 16 bits, stereo; rcx = frames. Back when played and
  push rbx                      ; stopped: rax = frames played, fewer after Esc
  push rbp
  push r12
  push r13
  push r14
  push r15
  mov dword [snderr],0
  mov dword [sndsts],0
  mov eax,SE_STATE
  cmp dword [sndst],SS_UP
  jne .no
  mov eax,SE_LONG
  test rcx,rcx
  jz .no
  cmp rcx,PLAY_MAX
  ja .no
  mov eax,[sndspe]
  test eax,eax
  jnz .no
  mov [sndsrc],rsi
  mov [sndn],rcx
  mov qword [sndi],0
  mov qword [sndz],0
  mov qword [sndw],0
  mov eax,[sndspk]
  call sd_at                    ; rbx
  lea r12,[rbx+SD_OUT]          ; still what it was? A wrong format would be noise at full level
  call sd_fresh
  jc .over
  call sd_spk
  jnc .same
.over:
  mov eax,[snderr]
  jmp .no
.same:
  mov eax,[sndspe]
  test eax,eax
  jnz .no
  call snd_mx0
  mov ebp,AHEAD                 ; how far ahead of P_hi we write
  mov eax,[rbx+SD_LOUT]
  add eax,[rbx+SD_OUT+ST_LAT]
  jnc .lat
  or eax,-1
.lat:
  mov [sndlat],eax
  mov dword [sndst],SS_PLAY
  cmp dword [t2deny],0
  je .agreed
  cmp byte [t2try],1
  je .agreed
  ja .blind
  print `  first without a sound, because the T2 refused access\n`
  mov rax,[rbx+SD_ID]           ; the ring is silent: START_IO, the first message about time, STOP_IO
  call snd_go
  jnc .runs
  cmp eax,SE_NOTS
  jne .fail
  call snd_halt
  jc .dead
  print `  START_IO was accepted; messages about time: `
  mov eax,[t2four]
  call putdec
  print `, unknown ones so far: `
  mov eax,[t2odd]
  call putdec
  print `\n`
  cmp dword [t2four],0
  je .none
  print `  the last:`
  push rbx
  lea rbx,[t2fmsg]
  mov ecx,45
  call snd_accon.hex
  pop rbx
  call snd_times
.none:
  mov byte [t2try],2
  mov r12d,100
.rest2:
  call t2_poll
  jc .dead
  mov ecx,5000
  call t2_stall
  dec r12d
  jnz .rest2
  jmp .blind
.runs:
  call snd_halt
  jc .dead
  mov byte [t2try],1
  print `  the T2 runs the speaker all the same\n`
  call snd_times
  mov r12d,100                  ; half a second between STOP_IO and the next START_IO
.rest1:
  call t2_poll
  jc .dead
  mov ecx,5000
  call t2_stall
  dec r12d
  jnz .rest1
.agreed:
  mov rax,[rbx+SD_ID]
  call snd_go
  jc .fail
  xor r15d,r15d                 ; when the last frame was written
  call t2_now
  call snd_pos
  add rax,P_HI+1440
  mov [sndw],rax
  mov [sndz],rax
  mov byte [sndrun],1
.loop:
  call t2_now
  mov r13,rax
  call snd_pos
  mov r12,rax                   ; where it is
  mov eax,SE_LATE
  xchg rax,r12
  call snd_late
  xchg rax,r12
  jc .fail
  mov rax,[sndi]
  cmp rax,[sndn]
  jb .going
  test r15,r15                  ; all written: until the last frame is out, a second at most
  jnz .w
  mov r15,r13
.w:
  mov ecx,[sndlat]
  add rcx,[sndw]
  add rcx,P_LO
  cmp r12,rcx
  ja .done
  mov rax,r13
  sub rax,r15
  cmp rax,1000*MS
  ja .done
.going:
  mov eax,[sndter]
  test eax,eax
  jnz .fail
  mov eax,SE_FORMAT
  cmp byte [sndfch],0
  jne .fail
  lea r14,[r12+rbp+P_HI]        ; how far we may write: not too far ahead, and not where it still reads
  mov ecx,[sndrng]
  lea rcx,[r12+rcx-P_LO-2080]
  cmp r14,rcx
  cmova r14,rcx
  sub r14,[sndw]
  jle .z
  mov rcx,[sndn]
  sub rcx,[sndi]
  cmp r14,rcx
  cmova r14,rcx
  mov ecx,240                   ; in small pieces, so that the T2 is heard in between
  cmp r14,rcx
  cmova r14,rcx
  test r14,r14
  jz .z
.f:
  mov rbx,[sndsrc]
  mov rax,[sndi]
  lea rbx,[rbx+rax*4]
  movsx ecx,word [rbx]
  lea rdi,[sndflt]
  call snd_one
  push rax
  push rax
  movsx ecx,word [rbx+2]
  lea rdi,[sndflt+64]
  call snd_one
  mov edx,eax
  pop rcx
  pop rcx
  mov rax,[sndw]
  inc qword [sndw]              ; first: whatever fails, it is zeroed again
  call snd_frame
  jc .dead
  inc qword [sndi]
  dec r14
  jnz .f
  or r14,1                      ; something was done
.z:
  mov rbx,[sndz]                ; what was played: silence again
  mov ecx,480
.zl:
  lea rax,[rbx+P_LO]
  cmp rax,r12
  jge .zd
  cmp rbx,[sndw]
  jae .zd
  push rcx
  mov rax,rbx
  call snd_quiet
  pop rcx
  jc .dead
  inc rbx
  mov [sndz],rbx
  dec ecx
  jnz .zl
.zd:
  call t2_poll
  jc .dead
  call snd_key
  jc .nokey
  mov rax,[sndi]                ; Esc: fade out over the next frames
  add rax,FADE
  cmp rax,[sndn]
  jae .nokey
  mov [sndn],rax
.nokey:
  test r14,r14                  ; nothing written: wait a little
  jg .loop
  mov ecx,1000
  call t2_stall
  jmp .loop

.blind:                         ; it runs, and nobody says where it is: at most a quarter second, written at once a
  print `  playing without knowing the time. Listen\n`   ; little ahead of the start, and STOP_IO before the ring comes round
  cmp qword [sndn],12000
  jbe .bn
  mov qword [sndn],12000
.bn:
  mov eax,[sndrng]
  sub eax,2*BLIND
  cmp [sndn],rax
  jbe .bfit
  mov [sndn],rax
.bfit:
  mov rax,[rbx+SD_ID]
  mov [sndio],rax
  mov dword [t2four],0
  mov rsi,rax
  xor ecx,ecx
  call t2_new
  mov ecx,21
  call t2_must
  jc .dead
  call t2_okst
  mov eax,SE_STATUS
  jc .fail
  call t2_now
  mov r13,rax
  mov qword [sndz],BLIND
  mov qword [sndw],BLIND
.bl:
  mov rbx,[sndsrc]
  mov rax,[sndi]
  cmp rax,[sndn]
  jae .bw
  lea rbx,[rbx+rax*4]
  movsx ecx,word [rbx]
  lea rdi,[sndflt]
  call snd_one
  push rax
  push rax
  movsx ecx,word [rbx+2]
  lea rdi,[sndflt+64]
  call snd_one
  mov edx,eax
  pop rcx
  pop rcx
  mov rax,[sndw]
  inc qword [sndw]
  call snd_frame
  jc .dead
  inc qword [sndi]
  jmp .bl
.bw:                            ; until it has been heard
  call t2_poll
  jc .dead
  call t2_now
  sub rax,r13
  mov rcx,340*MS
  cmp rax,rcx
  jae .done
  mov ecx,1000
  call t2_stall
  jmp .bw

.done:                          ; the end
  call snd_halt
  jc .dead
  call snd_hush
  jc .dead
  call .rest
  mov dword [sndst],SS_UP
  mov rax,[sndi]
  clc
  jmp .r
.fail:                          ; eax = why: silence at once, stop
  call snd_err
  call snd_hush
  call snd_halt
  jc .dead
  call .rest
  mov dword [sndst],SS_UP
  mov rax,[sndi]
  stc
  jmp .r
.dead:                          ; t2_die has made silence
  call .rest
  mov rax,[sndi]
  stc
  jmp .r
.no:
  call snd_err
  xor eax,eax
  stc
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret
.rest:
  call snd_fwipe
  ldmxcsr [sndmxo]
  ret

; ---- the microphone (7.4, 10.4) ----
mic_fmt:                        ; rbx = device: is its format one we take? -> [sndfk], [sndfb], [sndfc], [sndbn].
  lea rdx,[rbx+SD_IN]           ; CF if not
  cmp dword [rbx+SD_NIN],0
  je .no
  cmp dword [rdx+ST_FOK],1
  jne .no
  mov rcx,F48000
  cmp [rdx+ST_FMT+FM_RATE],rcx
  jne .no
  cmp dword [rdx+ST_FMT+FM_ID],'mcpl'
  jne .no
  cmp dword [rdx+ST_FMT+FM_FPP],1
  jne .no
  mov ecx,[rdx+ST_FMT+FM_CH]
  lea eax,[rcx-1]
  cmp eax,8
  jae .no
  mov [sndfc],ecx
  mov eax,[rdx+ST_FMT+FM_BPF]
  cmp eax,[rdx+ST_FMT+FM_BPP]
  jne .no
  cmp eax,64
  ja .no
  mov [sndbn],eax
  push rdx
  xor edx,edx
  div ecx
  mov ecx,edx
  pop rdx
  test ecx,ecx
  jnz .no
  mov [sndfb],eax               ; bytes a sample
  mov ecx,[rdx+ST_FMT+FM_FLAG]
  test ecx,~(1|4|8|16|64)       ; big-endian, in planes, or unknown
  jnz .no
  shl eax,8
  mov edx,[rdx+ST_FMT+FM_BITS]
  cmp edx,255
  ja .no
  or eax,edx
  test cl,1
  jz .int
  xor edx,edx                   ; 0: float
  cmp eax,0x420
  je .ok
  jmp .no
.int:
  test cl,4
  jz .no
  mov edx,1                     ; 1: 16 bits
  cmp eax,0x210
  je .ok
  inc edx                       ; 2: 32, or 24 in the upper three bytes
  cmp eax,0x420
  je .ok
  cmp eax,0x418
  jne .p
  test cl,16
  jnz .ok
  mov edx,4                     ; 4: 24 in the lower three
  jmp .ok
.p:
  inc edx                       ; 3: 24 in three bytes
  cmp eax,0x318
  jne .no
.ok:
  mov [sndfk],edx
  clc
  ret
.no:
  stc
  ret

mic_one:                        ; rsi = a sample -> eax, signed, 24 bits. A float: from -1 to 1. Clobbers xmm1
  mov eax,[sndfk]
  test eax,eax
  jz .f
  cmp eax,2
  jb .16
  je .32
  cmp eax,3
  je .24
  mov eax,[rsi]
  shl eax,8
  sar eax,8
  ret
.16:
  movsx eax,word [rsi]
  shl eax,8
  ret
.32:
  mov eax,[rsi]
  sar eax,8
  ret
.24:
  movsx eax,byte [rsi+2]
  shl eax,16
  mov ax,[rsi]
  ret
.f:
  mov eax,[rsi]
  push rcx
  mov ecx,eax
  and ecx,0x7FFFFFFF
  cmp ecx,0x7F800000
  ja .nan
  cmp ecx,0x3F800000
  jb .in
  mov ecx,8388607               ; full scale, or more
  test eax,eax
  mov eax,ecx
  jns .fr
  neg eax
  jmp .fr
.nan:
  xor eax,eax
  jmp .fr
.in:
  movd xmm1,eax
  cvtss2sd xmm1,xmm1
  mulsd xmm1,[sn_2p23]
  cvtsd2si eax,xmm1
.fr:
  pop rcx
  ret

mic_ent:                        ; its place in the table's eyes -> [t2mic]. eax = number of the entry
  imul eax,eax,T2_DEVN
  add eax,[t2tab]
  add eax,16
  mov [t2mic],eax
  ret

mic_byte:                       ; edi = place, cl = value: that byte, the rest of the dword as it is. CF: over
  push rdx
  movzx edx,cl
  call sm_rd
  jc .r
  mov al,dl
  mov ecx,eax
  call sm_wr
.r:
  pop rdx
  ret

mic_on:                         ; rbx = the microphone: tell the T2 where to write. CF and [snderr]
  push r12
  push r13
  xor ecx,ecx
  call snd_acc
  jc .r
  mov eax,[rbx+SD_TAB]
  cmp eax,-1
  jne .there
  mov edi,[t2tab]               ; a new entry, after the last
  add edi,12
  call sm_rd
  jc .r
  movzx r12d,al
  cmp r12d,20
  jae .bad
  mov eax,r12d
  call mic_ent
  mov byte [t2micw],1
  xor r13d,r13d
.name:
  mov edi,[t2mic]
  add edi,r13d
  mov ecx,[rbx+SD_NAME+r13]
  call sm_wr
  jc .r
  add r13d,4
  cmp r13d,128
  jb .name
  mov edi,[t2mic]
  add edi,128
  xor ecx,ecx
  call sm_wr
  jc .r
  mfence
  mov edi,[t2tab]
  add edi,12
  lea ecx,[r12+1]
  call mic_byte
  jc .r
  mov [rbx+SD_TAB],r12d
  jmp .ring
.there:
  call mic_ent
  mov byte [t2micw],1
.ring:
  mov r12d,[t2mic]
  add r12d,132
  lea edi,[r12+4]
  mov ecx,[sndbd]
  call sm_wr
  lea edi,[r12+8]
  mov ecx,[sndbd+4]
  call sm_wr
  lea edi,[r12+12]
  mov ecx,[sndbs]
  call sm_wr
  lea edi,[r12+16]
  xor ecx,ecx
  call sm_wr
  jc .r
  mov edi,r12d
  mov cl,1
  call mic_byte
  jc .r
  lea edi,[r12-4]
  mov cl,1
  call mic_byte
  jc .r
  mfence
  lea edi,[r12+4]
  call sm_rd
  jc .r
  cmp eax,[sndbd]
  jne .bad
  call mic_18
  jc .r
  mov ecx,2
  call snd_acc
  jmp .r
.bad:
  mov eax,SE_BAD
  call snd_err
  stc
.r:
  pop r13
  pop r12
  ret

mic_18:                         ; the T2 is to read the entry again. CF and [snderr]
  mov rsi,[rbx+SD_ID]
  mov ecx,18
  call t2_new
  mov ecx,21
  call t2_must
  jc .r
  call t2_okst
.r: ret

mic_off:                        ; take it back. If that does not work the session is over: the T2 may still write
  push r12                      ; to the ring, which is never freed. CF then
  cmp byte [t2ses],1
  jne .no
  xor ecx,ecx
  call snd_acc
  jc .die
  cmp byte [t2micw],0
  je .on
  mov r12d,[t2mic]
  add r12d,132
  lea edi,[r12+4]
  xor ecx,ecx
  call sm_wr
  add edi,4
  call sm_wr
  add edi,4
  call sm_wr
  add edi,4
  call sm_wr
  jc .no
  mov edi,r12d
  xor ecx,ecx
  call mic_byte
  jc .no
  lea edi,[r12-4]
  xor ecx,ecx
  call mic_byte
  jc .no
  mfence
  mov byte [t2micw],0
  mov rsi,[rbx+SD_ID]           ; as mic_18, but a refusal ends nothing: this Mac's T2 answers 1 to an entry without
  mov ecx,18                    ; an address (24). The table no longer has it, function 3 is no bus master in a
  call t2_new                   ; moment, and the ring is never freed
  mov ecx,21
  call t2_must
  jc .die
  cmp dword [t2rst],0
  je .on
  print `  it does not want to forget where the microphone wrote. That memory stays set aside,\n  and the T2 loses its access to it now\n`
.on:
  mov ecx,2
  call snd_acc
  jnc .r
.die:
  mov eax,[snderr]
  call t2_die
.no:
  mov byte [t2micw],0
  stc
.r:
  pop r12
  ret

snd_rec:                        ; rdi = room, rcx = frames: 48 kHz, 16 bits signed, stereo, both sides alike.
  push rbx                      ; rax = frames, fewer after Esc; [sndpk], [sndrms]. CF: the room is wiped
  push rbp
  push r12
  push r13
  push r14
  push r15
  mov dword [snderr],0
  mov dword [sndsts],0
  mov dword [sndpk],0
  mov dword [sndrms],0
  mov eax,SE_LONG
  test rcx,rcx
  jz .no
  cmp rcx,REC_MAX
  ja .no
  mov [sndsrc],rdi
  mov byte [sndpst],0
  mov r15,rcx                   ; the room
  mov [sndn],rcx
  mov qword [sndi],0
  mov qword [sndz],0
  mov qword [sndw],0
  mov eax,SE_STATE
  cmp dword [sndst],SS_UP
  jne .wipe0
  mov eax,[t2deny]              ; no access: the T2 gets an address in this Mac's memory only after it has shown that
  test eax,eax                  ; the speaker runs and its clock with it (22)
  jz .may
  cmp byte [t2try],1
  je .may
  mov [sndsts],eax
  mov eax,SE_STATUS
  jmp .wipe0
.may:
  mov eax,SE_BAD
  cmp byte [t2tabk],0
  je .wipe0
  mov eax,SE_DEV
  cmp dword [sndmic],-1
  je .wipe0
  mov eax,[sndmic]
  call sd_at
  cmp dword [rbx+SD_NIN],0
  je .form
  lea r12,[rbx+SD_IN]
  call sd_fresh
  jnc .same
  mov eax,[snderr]
  jmp .wipe0
.same:
  call mic_fmt
  jnc .fmtok
.form:
  mov eax,SE_FORMAT
  jmp .wipe0
.fmtok:
  mov eax,[rbx+SD_LIN]
  add eax,[rbx+SD_IN+ST_LAT]
  jc .lat
  cmp eax,8000                  ; more would not fit into the ring
  jbe .latok
.lat:
  mov eax,SE_BAD
  jmp .wipe0
.latok:
  mov [sndlat],eax
  mov esi,[sndbn]
  imul esi,esi,MIC_RING
  cmp qword [sndbk],0
  je .new
  cmp rsi,[sndbs]               ; the ring we have was made for another format
  je .have
  jmp .form
.new:
  mov [sndbs],rsi
  mov edi,3
  call t2_alloc
  jc .mem
  test edx,4095
  jnz .memf
  mov rcx,rdx
  add rcx,[sndbs]
  jc .memf
  mov r8,0x100000000
  cmp rcx,r8
  ja .memf
  mov [sndbk],rax
  mov [sndbd],rdx
.have:
  call snd_rest
  mov eax,SE_CHAN
  jc .wipe0
  mov esi,1                     ; the sign first. No sign, no recording
  call snd_sign
  mov eax,SE_STATE
  jc .wipe0
  mov dword [sndst],SS_REC
  mov dword [sndrng],MIC_RING
  mov byte [sndbeg],0
  call snd_mx0
  mov esi,1
  call tc_master
  jc .out
  call mic_on
  jc .out
  mov byte [sndbeg],1
  mov rax,[rbx+SD_ID]
  call snd_go
  jc .fail
  call t2_now
  call snd_pos
  sub rax,P_LO
  mov ecx,[sndlat]
  sub rax,rcx
  cmp rax,4800
  jg .first
  xor eax,eax                   ; from the beginning of the run
.first:
  mov [sndz],rax                ; the next frame to read
  mov byte [sndrun],1
.loop:
  call t2_now
  call snd_pos
  mov r12,rax
  call snd_late
  mov eax,SE_LATE
  jc .fail
  mov eax,[sndter]
  test eax,eax
  jnz .fail
  mov eax,SE_FORMAT
  cmp byte [sndfch],0
  jne .fail
  sub r12,P_LO                  ; what is surely there
  mov ecx,[sndlat]
  sub r12,rcx
  sub r12,[sndz]
  mov rcx,[sndn]
  sub rcx,[sndi]
  cmp r12,rcx
  cmovg r12,rcx
  mov ecx,480
  cmp r12,rcx
  cmovg r12,rcx
  mov r13,r12
.f:
  test r12,r12
  jle .poll
  call .frame
  inc qword [sndz]
  inc qword [sndi]
  dec r12
  jmp .f
.poll:
  mov rax,[sndi]
  cmp rax,[sndn]
  jae .done
  call t2_poll
  jc .out
  call snd_key
  jnc .done
  test r13,r13
  jg .loop
  mov ecx,1000
  call t2_stall
  jmp .loop
.fail:
  call snd_err
  call snd_halt
  jc .out
  mov byte [sndbeg],0
  jmp .out
.done:
  call .level
  call snd_halt
  jc .out
  mov byte [sndbeg],0
.out:                           ; the sign stays if it may still be listening
  cmp byte [sndbeg],0
  jne .take
  xor esi,esi
  call snd_sign
.take:
  call mic_off
  xor esi,esi
  call tc_master
  mov rdi,[sndbk]               ; the rest of the last page is nobody's: if it was written to, the T2 went too far
  mov ecx,[sndbs]
  add rdi,rcx
  neg ecx
  and ecx,4095
  xor eax,eax
  repe scasb
  setne [sndpst]
  mov rdi,[sndbk]
  mov rcx,[sndbs]
  add rcx,4095
  and rcx,-4096
  xor eax,eax
  rep stosb
  call snd_fwipe
  ldmxcsr [sndmxo]
  cmp dword [sndst],SS_REC
  jne .wipe
  mov dword [sndst],SS_UP
  cmp dword [snderr],0
  jne .wipe
  mov rax,[sndi]
  clc
  jmp .r
.memf:
  mov rsi,rax
  call t2_free
.mem:
  mov eax,SE_MEM
.wipe0:
  call snd_err
.wipe:                          ; nothing of it is left
  mov rdi,[sndsrc]
  mov rcx,r15
  xor eax,eax
  rep stosd
  mov [sndpk],eax
  mov [sndrms],eax
  jmp .nor
.no:
  call snd_err
.nor:
  xor eax,eax
  stc
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret

.frame:                         ; one frame out of the ring, which forgets it
  mov rax,[sndz]
  xor edx,edx
  mov ecx,MIC_RING
  div rcx
  mov esi,[sndbn]
  imul rsi,rdx
  add rsi,[sndbk]
  push rsi
  call mic_one
  cvtsi2sd xmm0,eax
  cmp dword [sndfc],1
  je .mono
  mov ecx,[sndfb]
  add rsi,rcx
  call mic_one
  cvtsi2sd xmm1,eax
  addsd xmm0,xmm1
  mulsd xmm0,[sn_half]
.mono:
  pop rdi
  mov ecx,[sndbn]
  xor eax,eax
  rep stosb
  lea rsi,[sn_hpm]
  lea rdi,[sndflt]
  call snd_filt
  movapd xmm1,xmm0
  mulsd xmm1,xmm1
  addsd xmm1,[sndsq]
  movsd [sndsq],xmm1
  movsd xmm1,[sn_abs]
  andpd xmm1,xmm0
  maxsd xmm1,[sndmx]
  movsd [sndmx],xmm1
  mulsd xmm0,[sn_8th]
  cvtsd2si eax,xmm0
  mov ecx,32767
  cmp eax,ecx
  cmovg eax,ecx
  neg ecx
  cmp eax,ecx
  cmovl eax,ecx
  mov rdi,[sndsrc]
  mov rcx,[sndi]
  lea rdi,[rdi+rcx*4]
  mov [rdi],ax
  mov [rdi+2],ax
  ret
.level:
  mov rax,[sndi]
  test rax,rax
  jz .lr
  cvtsd2si eax,[sndmx]
  mov [sndpk],eax
  movsd xmm0,[sndsq]
  cvtsi2sd xmm1,qword [sndi]
  divsd xmm0,xmm1
  sqrtsd xmm0,xmm0
  cvtsd2si eax,xmm0
  mov [sndrms],eax
.lr: ret

; ---- meanwhile, and the end ----
snd_poll:                       ; the time, receive, answer -> rax = state. Harmless in any state
  call tc_cut
  mov eax,[sndst]
  dec eax
  cmp eax,2
  ja .r
  call stm_pump
  push rdx
  mov edx,5*MS                  ; a program's stream
  cmp byte [sndstm],1
  je .slow
  mov edx,20*MS                 ; the shared way, and nothing runs: every 20 ms is enough, each look is several calls
  test eax,eax                  ; to the firmware
  jnz .p0
  cmp byte [t2way],2
  je .slow
.p0:
  pop rdx
  jmp .p
.slow:
  push rcx
  call t2_now
  mov rcx,rax
  sub rax,[tcpol]
  cmp rax,rdx
  jb .soon
  mov [tcpol],rcx
.soon:
  pop rcx
  pop rdx
  jb .r
.p:
  call t2_poll
  cmp byte [sndstm],2
  jne .r
  call stm_stop
  mov byte [stmno],1
.r:
  mov eax,[sndst]
  clc
  ret

snd_wait:                       ; as WaitForEvent: rsi = events, rcx = how many -> [evidx]. CF, at once, if there
%ifndef T2SIM                   ; is no session: then the caller waits itself
  cmp dword [sndst],SS_UP
  jne .no
  push rbx
  push r12
  push r13
  mov r12,rsi
  mov r13,rcx
.l:
  xor ebx,ebx
.e:
  bs CheckEvent,[r12+rbx*8]
  test rax,rax
  jz .hit
  inc rbx
  cmp rbx,r13
  jb .e
  call snd_poll
  mov ecx,5000
  call t2_stall
  cmp dword [sndst],SS_UP
  je .l
  pop r13
  pop r12
  pop rbx
.no:
  stc
  ret
.hit:
  mov [evidx],rbx
  pop r13
  pop r12
  pop rbx
  clc
  ret
%else
  stc
  ret
%endif

snd_off:                        ; the end of the session, whatever state it is in (7.5). CF if something did not answer
  push rbx
  call tc_cut
  xor ebx,ebx                   ; 1: a message was not answered
  mov eax,[sndst]
  cmp eax,SS_DEAD
  je .ok
  cmp eax,SS_OFF
  je .ok
  cmp eax,SS_NEW
  je .off
  call t2_now                   ; three seconds for all of it: a restart must not wait for a T2 that is ill
  mov rcx,3000*MS
  add rax,rcx
  mov [t2end],rax
  mov dword [snderr],0
  mov dword [sndsts],0
  cmp qword [sndio],0
  je .acc
  call snd_halt
  jc .no
.acc:
  xor esi,esi                   ; not snd_acc: silence does not end it here
  mov ecx,32
  call t2_new
  mov ecx,29
  call t2_call
  jnc .st
  cmp byte [t2way],2            ; not silence but an error: t2_die has ended a shared session already, and settled
  jne .una                      ; its state and its mark
  cmp byte [t2ses],1
  jne .no
.una:
  call snd_err
  inc ebx
  jmp .close
.st:
  print `[access off: status `
  mov eax,[t2rst]
  call puthex32
  print `]\n`
  call t2_okst
  adc ebx,0
.close:
  cmp byte [t2way],2            ; the shared way: another session is possible after this one
  jne .own
  call tc_bye
  jmp .r
.own:
  call t2_close
  jc .no
  mov esi,2                     ; ended in good order
  sub esi,ebx                   ; or not quite: as if it had only begun
  call t2_mset
  mov rdi,[t2mem]
  mov ecx,TM_SIZE
  xor eax,eax
  rep stosb
  mov rdi,[sndbk]
  test rdi,rdi
  jz .w
  mov rcx,[sndbs]
  rep stosb
.w:
  lea rdi,[t2rx]
  mov ecx,8192
  rep stosb
.off:
  mov dword [sndst],SS_OFF
  mov byte [t2ses],2
  cmp ebx,0
  jne .no
.ok:
  clc
  jmp .r
.no:
  stc
.r:
  pop rbx
  ret

; ---- /sound ----
; What a line from the dev link's computer may do: look and switch off. Everything else is asked for, and
; answered, at the keyboard.
cmd_sound:                      ; rsi = what follows /sound
  push rbx
  push r12
  call tc_cut
  mov al,[rsi]
  test al,al
  jz .look
  cmp al,' '
  jne .usage
.sp:
  inc rsi
  cmp byte [rsi],' '
  je .sp
  lea rdi,[.words]
  xor ebx,ebx
.w:
  mov r12,rsi
.c:
  mov al,[rdi]
  inc rdi
  cmp al,[r12]
  jne .next
  inc r12
  test al,al
  jnz .c
  jmp .have
.next:
  test al,al
  jz .n2
  mov al,[rdi]
  inc rdi
  jmp .next
.n2:
  inc ebx
  cmp ebx,6
  jb .w
.usage:
  print `  /sound        look whether the T2's sound can be used; changes nothing\n`
  print `  /sound hello  if the firmware uses the T2: does its sound answer beside the keyboard? No sound yet\n`
  print `  /sound up     begin; /sound off ends it\n`
  print `  /sound test   a quiet tone, left, then right\n`
  print `  /sound tune   eight seconds of music, as quiet; Esc stops it\n`
  print `  /sound rec    three seconds of microphone\n`
  jmp .r
.words: db 'off',0,'up',0,'test',0,'rec',0,'hello',0,'tune',0
.have:
  test ebx,ebx
  jz .off
  cmp byte [fromdev],0
  jne .far
  cmp ebx,1
  je .up
  cmp ebx,4
  je .hello
  cmp dword [sndst],SS_UP
  jne .notup
  cmp ebx,2
  je .test
  cmp ebx,5
  je .tune
  jmp .rec
.far:
  print `[type this at the Mac]\n`
  jmp .r
.notup:
  print `[sound is not up: `
  call sn_state
  print `]\n`
  jmp .r

.look:
  cmp dword [sndst],SS_NEW
  je .really
  print `[sound: `
  call sn_state
  print `; longest time between two looks at the T2: `
  mov eax,[sndgap]
  call putdec
  print ` us; messages not understood: `
  mov eax,[t2odd]
  call putdec
  print `, sent back: `
  mov eax,[t2lost]
  call putdec
  print `, changes of properties: `
  mov eax,[t2chg]
  call putdec
  print `]\n`
  cmp dword [sndspe],0
  je .r
  cmp dword [sndst],SS_UP
  jne .r
  print `  no sound can be played: `
  mov eax,[sndspe]
  call sn_say
  jmp .r
.really:
  call snd_look
  jnc .r
  mov eax,[snderr]
  call sn_say
  jmp .r

.hello:                         ; the smallest step of the shared way (17.9)
  cmp dword [sndst],SS_NEW
  jne .notnew
  print `This opens two queues to the T2's sound through the firmware's own driver, beside those of\n`
  print `the built-in keyboard, asks which devices there are, and closes them. No sound is played or\n`
  print `recorded. If the T2 does not answer, the built-in keyboard and trackpad may stop until the\n`
  print `Mac restarts; at worst the Mac restarts by itself, or switches off. Nobody has tried this\n`
  print `on a Mac before. Save everything, and have the power button within reach.\n`
  call .ask
  jc .r
  call snd_hello
  jc .fail
  print `[the T2's sound answers. ALIVE came `
  mov eax,[t2aliv]
  call putdec
  print ` times; messages not understood: `
  mov eax,[t2odd]
  call putdec
  print `]\n`
  call tc_tell
.keys:
  print `Before you go on: type something on the built-in keyboard. Does it still work?\n`
  jmp .r

.up:
  cmp dword [sndst],SS_NEW
  jne .notnew
  print `This begins a session with the T2 chip. No sound is played or recorded yet.\n`
  print `If the firmware uses the T2 after all, the built-in keyboard and trackpad stop until\n`
  print `the Mac restarts. The Mac may restart by itself, or switch off and stay off; the\n`
  print `internal disk may disappear until then. Nobody has tried this on a Mac before.\n`
  print `Save everything, and have the power button within reach.\n`
  print `If an external keyboard is plugged in, /sound may say FREE only because of it: look\n`
  print `again without it first.\n`
  call .ask
  jc .r
  call snd_up
  jc .fail
  call tc_tell
  cmp dword [t2deny],0
  je .upok
  print `[sound is up, but the T2 refused access. /sound test tries it without a sound first,\n`
  print ` and plays only if that works. /sound rec only after that]\n`
  jmp .r
.upok:
  print `[sound is up. Look at the list before /sound test]\n`
  jmp .r
.notnew:
  print `[only from the beginning; now: `
  call sn_state
  print `]\n`
  jmp .r

.test:
  cmp dword [sndspe],0
  jne .nospk
  print `A quiet tone of a quarter second, first on the left, then on the right. If a format is\n`
  print `not what it says, it may be loud. If it does not end: hold the power button.\n`
  call .ask
  jc .r
  print `left\n`
  xor ebx,ebx
  call .tone
  jc .fail
  mov ebx,100
.t5:                            ; half a second
  call snd_poll
  mov ecx,5000
  call t2_stall
  dec ebx
  jnz .t5
  print `right\n`
  mov ebx,2
  call .tone
  jc .fail
  print `[played]\n`
.told:
  cmp byte [t2way],2
  jne .r
  call snd_times
  print `[the T2 said it began at `    ; what clock that is, nobody knows (17.11)
  mov rax,[tchost]
  call puthex64
  print `; fumeos heard it at `
  mov rax,[tcrcv]
  call puthex64
  print ` ns]\n`
  jmp .r
.tune:
  cmp dword [sndspe],0
  jne .nospk
  cmp byte [t2try],2            ; only a quarter second would be heard
  je .noclk
  print `Eight seconds of music, as quiet as /sound test. Esc stops it. If a format is not what it\n`
  print `says, it may be loud. If it does not end: hold the power button.\n`
  call .ask
  jc .r
  mov rdi,[RESP]
  call snd_tune
  mov dword [sndgap],0
  mov rsi,[RESP]
  mov ecx,TUNE_N
  call snd_play
  jc .fail
  print `[played `
  xor edx,edx
  mov ecx,48
  div rcx
  call putdec
  print ` ms; longest time between two looks at the T2: `
  mov eax,[sndgap]
  call putdec
  print ` us]\n`
  jmp .told
.noclk:
  print `[the T2 does not say where the speaker is: /sound test only]\n`
  jmp .r
.nospk:
  mov eax,[sndspe]
  call sn_say
  jmp .r
.tone:                          ; ebx = 0 left, 2 right: 2 kHz, 24 samples a turn
  mov rdi,[RESP]
  mov ecx,12000
  xor eax,eax
  rep stosd
  mov rdi,[RESP]
  add rdi,rbx
  lea rsi,[.sine]
  xor ecx,ecx
  mov edx,12000
.tl:
  mov ax,[rsi+rcx*2]
  mov [rdi],ax
  add rdi,4
  inc ecx
  cmp ecx,24
  jb .tn
  xor ecx,ecx
.tn:
  dec edx
  jnz .tl
  mov rsi,[RESP]
  mov ecx,12000
  jmp snd_play
.sine: dw 0,848,1638,2317,2838,3165,3277,3165,2838,2317,1638,848
  dw 0,-848,-1638,-2317,-2838,-3165,-3277,-3165,-2838,-2317,-1638,-848

.rec:
  print `This records three seconds with the built-in microphone, shows how loud it was, and\n`
  print `wipes it. The T2 writes into this Mac's memory for that: on some Linux machines that\n`
  print `crashed the Mac. Nothing is stored or sent, and the model does not get it.\n`
  cmp dword [t2deny],0
  je .rask
  cmp byte [t2try],1
  je .rrisk
  print `[the T2 refused access: /sound test first. Only if it plays by its clock]\n`
  jmp .r
.rrisk:
  print `THIS T2 REFUSED ACCESS, though it plays. Nobody knows what it does with the microphone: the\n`
  print `Mac may stop, restart or switch off. Save everything first.\n`
.rask:
  call .ask
  jc .r
  mov rdi,[RESP]
  mov ecx,144000
  call snd_rec
  jc .rfail
  mov r12,rax
  print `[recorded `
  mov eax,r12d
  xor edx,edx
  mov ecx,48
  div ecx
  call putdec
  print ` ms; peak `
  mov eax,[sndpk]
  call sn_db
  print `, mean `
  mov eax,[sndrms]
  call sn_db
  print `, before amplification]\n`
  call .past
  call snd_times
  test r12,r12
  jz .wipe
  cmp dword [sndspe],0
  jne .wipe
  print `Play it back? (y/n) `
  call snd_ask
  jc .wipe
  mov rsi,[RESP]
  mov rcx,r12
  call snd_play
  setc bl
  call .wiped
  test bl,bl
  jnz .fail
  jmp .r
.wipe:
  call .wiped
  jmp .r
.wiped:
  mov rdi,[RESP]
  mov ecx,144000
  xor eax,eax
  rep stosd
  print `[the recording is wiped]\n`
  ret
.past:
  cmp byte [sndpst],0
  je .pr
  print `[THE T2 WROTE BEHIND THE ROOM IT WAS GIVEN: restart the Mac, and no more /sound rec]\n`
.pr: ret

.rfail:
  call .past
  cmp byte [sndbeg],0
  je .fail
  print `[THE MICROPHONE MAY STILL BE ON: restart the Mac]\n`

.fail:                          ; what was wrong, and what to do
  print `[sound: `
  mov eax,[snderr]
  call sn_say
  cmp dword [sndsts],0
  je .f1
  print ` the T2's status was `
  mov eax,[sndsts]
  call puthex32
  print `\n`
.f1:
  print `  now: `
  call sn_state
  cmp dword [sndst],SS_DEAD
  jne .f2
  print `. Restart the Mac`
.f2:
  print `]\n`
  cmp byte [t2way],2
  jne .r
  cmp dword [sndst],SS_UP
  je .r
  cmp dword [tcms],-1           ; the firmware was not asked for anything
  je .r
  call tc_tell
  jmp .keys

.off:
  cmp dword [sndst],SS_NEW
  jne .off1
  print `[sound was not begun]\n`
  jmp .r
.off1:
  call snd_off
  jc .offno
  cmp byte [t2way],2
  jne .off2
  cmp dword [sndst],SS_DEAD     ; it was over already
  je .fail
.off2:
  print `[sound: `
  call sn_state
  print `]\n`
  cmp byte [t2way],2
  jne .r
  call tc_tell
  jmp .keys
.offno:
  cmp byte [t2way],2
  jne .offown
  cmp dword [sndst],SS_DEAD     ; it ended by an error, but in good order
  jne .fail
  print `[the T2 did not answer to the end; restart the Mac]\n`
  call tc_tell
  jmp .r
.offown:
  print `[the T2 did not answer to the end. The stop signal was sent; restart the Mac]\n`
.r:
  pop r12
  pop rbx
  ret
.ask:
  print `Go on? (y/n) `
  jmp snd_ask

TUNE_N equ 384000               ; 8 s
snd_tune:                       ; rdi = room for TUNE_N frames: the Ode to Joy, 120 beats a minute. Clobbers the usual
  push rbx
  push rbp
  push r12
  lea rsi,[.notes]
.note:
  mov ebx,[rsi]                 ; what the phase grows by in a frame: 2^32 is a whole wave
  mov ebp,[rsi+4]               ; frames
  add rsi,8
  test ebp,ebp
  jz .r
  xor r8d,r8d                   ; phase
  xor r12d,r12d                 ; frame of the note
.f:
  mov eax,r8d                   ; a sine from two parabolas: x = -32768 to 32767, y = x (32768 - |x|) / 2^13
  sar eax,16
  mov ecx,eax
  neg ecx
  cmovs ecx,eax                 ; |x|
  mov edx,32768
  sub edx,ecx
  imul eax,edx
  sar eax,13
  mov ecx,eax                   ; and 0.225 (y |y| - y) more
  neg ecx
  cmovs ecx,eax
  sub ecx,32768
  imul ecx,eax
  sar ecx,15
  imul ecx,7373
  sar ecx,15
  add eax,ecx
  mov ecx,ebp                   ; louder in 10 ms, then softer to nothing at the end of the note
  sub ecx,r12d
  cmp r12d,480
  jae .env
  imul ecx,r12d
  push rax
  mov eax,ecx
  xor edx,edx
  mov ecx,480
  div ecx
  mov ecx,eax
  pop rax
.env:
  imul eax,3277                 ; -20 dBFS, as the tone of /sound test
  sar eax,15
  imul eax,ecx
  cdq
  idiv ebp
  mov [rdi],ax
  mov [rdi+2],ax
  add rdi,4
  add r8d,ebx
  inc r12d
  cmp r12d,ebp
  jb .f
  jmp .note
.r:
  pop r12
  pop rbp
  pop rbx
  ret
.E equ 58989148                 ; Hz * 2^32 / 48000: E5 659.26, F5 698.46, G5 783.99, D5 587.33, C5 523.25
.F equ 62496830
.G equ 70150318
.D equ 52553354
.C equ 46819716
.notes: dd .E,24000,.E,24000,.F,24000,.G,24000,.G,24000,.F,24000,.E,24000,.D,24000
  dd .C,24000,.C,24000,.D,24000,.E,24000,.E,36000,.D,12000,.D,48000,0,0

sn_state:                       ; [sndst] in words
  mov ecx,[sndst]
  lea rsi,[.t]
  jmp sn_nth
.t: db 'not begun',0,'up',0,'playing',0,'recording',0,'off until fumeos is started again',0
  db 'over, after an error',0

sn_say:                         ; eax = SE_ in words, and a new line
  mov ecx,eax
  cmp ecx,SE_LIMIT
  jbe .k
  xor ecx,ecx
.k:
  lea rsi,[.t]
  call sn_nth
  print `\n`
  ret
.t: db 'nothing wrong',0,'not on this machine',0,'no T2 with sound',0,'the firmware uses the T2',0
  db 'nobody can tell whether the firmware uses the T2',0,'not in this state',0,'no memory for it',0
  db 'the mailbox did not answer as it should',0,'the T2 speaks another version',0
  db 'a queue command failed',0,'the queues are out of step',0,'the T2 did not say ALIVE',0
  db 'no answer to a message',0,'the T2 answered with an error',0,'the T2 sent something senseless',0
  db 'there is no such device',0,'a format or ring is not as required',0
  db 'the device did not say when it began',0,'we were too slow',0,'the clock jumped',0
  db 'too long, or nothing',0,'an access that is not allowed was stopped',0
  db 'the firmware refused a queue, or the T2 did not answer it',0
  db 'this has been begun four times: restart the Mac first',0

sn_nth:                         ; the string number ecx of those at rsi
  test ecx,ecx
  jz puts
.l:
  inc rsi
  cmp byte [rsi-1],0
  jne .l
  dec ecx
  jmp sn_nth

sn_db:                          ; eax = a level, 24-bit scale: in dBFS, with tenths
  test eax,eax
  jg .ok
  print `nothing at all`
  ret
.ok:                            ; -200 log10(level / 2^23), in whole numbers: fumeos's own assembler has no x87
  push rbx
  push rsi
  mov ebx,31                    ; log2: first the place of the highest bit
.n:
  test eax,eax
  js .top
  shl eax,1
  dec ebx
  jmp .n
.top:
  mov ecx,24                    ; then 24 bits behind the point, by squaring
.f:
  mov eax,eax
  imul rax,rax                  ; 1 to 4, with 62 bits behind the point
  shl ebx,1
  test rax,rax
  jns .low
  inc ebx
  shr rax,1
.low:
  shr rax,31
  dec ecx
  jnz .f
  mov eax,23<<24
  sub eax,ebx
  jns .m
  xor eax,eax
.m:
  mov esi,1010089052           ; 200 log10(2), with 24 bits
  imul rax,rsi
  mov ecx,1
  shl rcx,47
  add rax,rcx
  shr rax,48
  pop rsi
  pop rbx
  xor edx,edx
  mov ecx,10
  div ecx
  push rdx
  push rax
  print `-`
  pop rax
  call putdec
  print `.`
  pop rax
  call putdec
  print ` dBFS`
  ret
%endif
