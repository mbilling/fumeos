; ---- sound for programs (docs/t2-audio.md, section 21) ----
; A program hands over samples with the service `sound`; they wait in [stmbuf]. The speaker's ring is filled from there
; ahead of the speaker, whenever fumeos has a turn: in every service that waits, and from the clock interrupt. That turn
; only writes samples into the ring: no call to the firmware (17.2), but for the exception in stm_turn.
; One stream at a time, of the program that runs. It ends with the program.
%ifdef ARM
service sv_sound
  jmp svc_bad
%else
STM_N    equ 32768              ; frames that can wait: 0.68 s. A power of 2
STM_PART equ 1920               ; frames in one turn at most: 40 ms
STM_LONG equ 1000               ; ms without a look at the T2's messages: it sends one in 347 ms, and waits for answers
STM_AHD  equ 2400               ; written ahead: 50 ms. Less than snd_play does, for games

%ifndef T2SIM
service sv_sound                ; rcx = samples, 48 kHz, 16 bits, left and right; rdx = frames -> rax = frames taken, or
  mov eax,STM_N                 ; with rdx = 0 those not yet heard. -1: no sound
  cmp rdx,rax
  cmova rdx,rax
  lea rax,[rdx*4]
  ckr rcx,rax
  jc svc_bad
  mov rsi,rcx
  mov rcx,rdx
  mov byte [muted],1            ; what there is to say goes to the log
  call stm_put
  mov rbx,rax
  call flush
  mov byte [muted],0
  mov rax,rbx
  jmp svc_ret
%endif

stm_put:                        ; rsi = samples, rcx = frames, at most STM_N -> rax as above
  push rbx
  push r12
  push r13
  push rsi
  push rdi
  mov r12,rsi
  mov r13,rcx
  cmp byte [stmno],0            ; it failed for this program: not again and again
  jne .no
  cmp byte [sndstm],0
  jne .on
  call tc_cut
  cmp dword [sndst],SS_UP
  jne .no
  cmp dword [sndspe],0
  jne .no
  cmp byte [t2try],2            ; the T2 does not say where the speaker is
  je .no
  xor eax,eax
  test r13,r13                  ; only a question
  jz .r
  call stm_open
  jc .fail
.on:
  call snd_poll
  cmp byte [sndstm],1
  jne .no
  test r13,r13
  jz .left
  mov rbx,STM_N
  sub rbx,[stmwr]
  add rbx,[stmrd]
  cmp rbx,r13
  cmova rbx,r13                 ; so many fit
  mov rcx,rbx
  mov rdx,[stmwr]
  lea rdi,[stmbuf]
.c:
  jrcxz .in
  mov eax,[r12]
  add r12,4
  mov esi,edx
  and esi,STM_N-1
  mov [rdi+rsi*4],eax
  inc rdx
  dec rcx
  jmp .c
.in:
  mov [stmwr],rdx
  call stm_pump
  mov rax,rbx
  jmp .r
.left:
  call t2_now
  call snd_pos
  mov ecx,[sndlat]
  add rcx,[stmend]
  add rcx,P_LO
  sub rcx,rax
  jge .l1
  xor ecx,ecx
.l1:
  mov rax,[stmwr]
  sub rax,[stmrd]
  add rax,rcx
  jmp .r
.fail:
  mov byte [stmno],1
.no:
  or rax,-1
.r:
  pop rdi
  pop rsi
  pop r13
  pop r12
  pop rbx
  ret

stm_open:                       ; the speaker starts, with a silent ring. Takes until the T2 has said where it is: 0.4 s.
  push rbx                      ; CF: no
  push r12
  mov dword [snderr],0
  mov dword [sndsts],0
  call snd_rest
  jc .no
  mov eax,[sndspk]
  call sd_at                    ; rbx
  lea r12,[rbx+SD_OUT]          ; still what it was? A wrong format would be noise at full level
  call sd_fresh
  jc .no
  call sd_spk
  jc .no
  cmp dword [sndspe],0
  jne .no
  mov eax,[rbx+SD_LOUT]
  add eax,[rbx+SD_OUT+ST_LAT]
  jnc .lat
  or eax,-1
.lat:
  mov [sndlat],eax
  call snd_fwipe
  xor eax,eax
  mov [stmwr],rax
  mov [stmrd],rax
  mov [stmend],rax
  mov [sndz],rax
  mov [sndw],rax
  mov [stmgap],eax
  mov [sndgap],eax
  mov qword [sndi],FADE         ; for snd_one: no fades
  mov rax,1<<40
  mov [sndn],rax
  mov dword [sndst],SS_PLAY
  mov rax,[rbx+SD_ID]
  call snd_go
  jc .fail
  cmp dword [t2deny],0
  je .good
  mov byte [t2try],1            ; it runs, though it refused access
.good:
  call t2_now
  call snd_pos
  add rax,P_HI+1440
  mov [sndw],rax
  mov [sndz],rax
  mov byte [sndstm],1
  mov byte [sndrun],1
  clc
  jmp .r
.fail:
  call snd_err
  call snd_halt
  jc .no                        ; the session is over
  mov dword [sndst],SS_UP
.no:
  stc
.r:
  pop r12
  pop rbx
  ret

stm_pump:                       ; samples into the ring. Memory and arithmetic only. Preserves all
  cmp byte [sndstm],1
  jne .r0
  pushall
  fxsave [stmfx]
  ldmxcsr [sn_mxc]
  cmp byte [t2ses],1            ; nothing of ours may be refused by snd_wr here: that would end the session
  jne .bad
  cmp dword [sndst],SS_PLAY
  jne .bad
  cmp dword [sndter],0
  jne .bad
  cmp byte [sndfch],0
  jne .bad
  call t2_now
  call snd_pos
  mov r12,rax                   ; where it is
  lea rax,[r12+P_HI]
  cmp [sndw],rax
  ja .time
  inc dword [stmgap]            ; nobody had a turn for too long: silence there was, and on from here
  mov rbx,[sndz]
.old:
  cmp rbx,[sndw]
  jae .jump
  mov rax,rbx
  call snd_quiet
  inc rbx
  jmp .old
.jump:
  lea rax,[r12+P_HI+1440]
  mov [sndw],rax
  mov [sndz],rax
.time:
  lea r14,[r12+P_HI+STM_AHD]    ; as snd_play: not too far ahead, and not where it still reads
  mov ecx,[sndrng]
  lea rcx,[r12+rcx-P_LO-2080]
  cmp r14,rcx
  cmova r14,rcx
  sub r14,[sndw]
  jle .z
  mov ecx,STM_PART
  cmp r14,rcx
  cmova r14,rcx
.f:
  xor ebx,ebx                   ; nothing there: silence, through the filters too
  mov rax,[stmrd]
  cmp rax,[stmwr]
  jae .none
  mov ecx,eax
  and ecx,STM_N-1
  lea rbx,[stmbuf]
  mov ebx,[rbx+rcx*4]
  inc rax
  mov [stmrd],rax
  mov rax,[sndw]
  inc rax
  mov [stmend],rax
.none:
  movsx ecx,bx
  lea rdi,[sndflt]
  call snd_one
  mov r15d,eax
  mov ecx,ebx
  sar ecx,16
  lea rdi,[sndflt+64]
  call snd_one
  mov edx,eax
  mov ecx,r15d
  mov rax,[sndw]
  inc qword [sndw]
  call snd_frame
  dec r14
  jnz .f
.z:
  mov rbx,[sndz]                ; what was played: silence again
  mov r14d,STM_PART
.zl:
  lea rax,[rbx+P_LO]
  cmp rax,r12
  jge .r
  cmp rbx,[sndw]
  jae .r
  mov rax,rbx
  call snd_quiet
  inc rbx
  mov [sndz],rbx
  dec r14d
  jnz .zl
  jmp .r
.bad:
  mov byte [sndstm],2           ; snd_poll ends it
.r:
  fxrstor [stmfx]
  popall
.r0: ret

stm_turn:                       ; from the clock interrupt, with a stream: a program that computes calls nothing
  call stm_pump
  cmp byte [sndstm],2
  je .look
  push rcx
  call t2_now
  sub rax,[t2last]
  mov rcx,STM_LONG*MS
  cmp rax,rcx
  pop rcx
  jb .r
.look:                          ; the T2's messages would run out of room. The interrupt itself is done, the program was in
  mov byte [muted],1            ; ring 3, so no call to the firmware is under way: this is a service nobody asked for,
  call snd_poll                 ; and [ostk] has room for the firmware's events (21)
  call flush
  mov byte [muted],0
.r: ret

stm_stop:                       ; the end of the stream, if there is one: silence, STOP_IO. Not from an interrupt
  cmp byte [sndstm],0
  je .r
  mov byte [sndstm],0
  cmp byte [t2ses],1
  jne .gone
  cmp dword [sndst],SS_PLAY
  jne .gone
  call snd_hush
  jc .gone
  call snd_halt
  jc .gone
  mov dword [sndst],SS_UP
.gone:
  call snd_fwipe
.r: ret

stm_done:                       ; a program is over. If it asked for sound, the log says how that went
  call tc_cut
  mov al,[sndstm]
  or al,[stmno]
  jz .r
  call stm_stop
  mov byte [muted],1
  print `[a program's sound: frames given `
  mov eax,[stmwr]
  call putdec
  print `, times too late `
  mov eax,[stmgap]
  call putdec
  print `, longest time between two looks at the T2 `
  mov eax,[sndgap]
  call putdec
  print ` us, failed `
  movzx eax,byte [stmno]
  call putdec
  print `, why `
  mov eax,[snderr]
  call putdec
  print `, clock `
  mov eax,[sndter]
  call putdec
  print `]\n`
  call flush
  mov byte [muted],0
.r:
  mov byte [stmno],0
  ret
%endif
