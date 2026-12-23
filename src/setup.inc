; ---- the picture kept moving while fumeos connects, and the panel in front of it ----
; From the first picture to the first prompt [uion] is set: what the console prints is kept, not shown,
; and appears when the picture goes. The other cores draw, on their own (ui_work): nothing this core does
; or waits for holds the picture up. Where there are none, whatever waits calls ui_tick, which works on
; the next picture for 3 ms at a time. Anything that asks a question without a panel of its own ends all this
; (ui_leave, from readline): the terminal is always there to fall back on; Esc goes there too.
UI_COLS equ 52                  ; the panel, in characters and lines
UI_ROWS equ 12
UI_SHOW equ 6                   ; lines of an open list
UI_POOL equ 12288
UI_WMAX equ 32                  ; as many other cores as we use
UI_WSTK equ 8192                ; for each: stack, variables, points and pixels of eight rows

fc f_film, 2.4                  ; seconds before anything else happens
fc f_panr, 1.2                  ; the letters make room this fast

splash:                         ; on our own console only
  cmp byte [gt_on],0
  je .none
  pushall
  mov eax,[gt_w]                ; room for the grid, two rows, two pictures, the panel three times, the other cores' own
  shr eax,1                     ; (this core alone draws at half the size at most)
  inc eax
  mov ecx,[gt_h]
  shr ecx,1
  inc ecx
  imul eax,ecx
  lea r12,[rax*4+31]            ; one picture
  and r12,-16
  mov ecx,[gt_w]
  lea r13,[rcx*8+47]            ; a row, as words
  and r13,-16
  mov eax,[gt_cw]
  imul eax,eax,UI_COLS
  mov [uiw],eax
  mov ecx,[gt_chh]
  imul ecx,ecx,UI_ROWS
  mov [uih],ecx
  imul eax,ecx
  mov ecx,[gt_w]
  sub ecx,[uiw]
  js .r
  shr ecx,1
  mov [uix],ecx
  lea rax,[rax*4+15]
  and rax,-16
  mov [uipsz],rax
  lea rbx,[rax*3+SPG_B+8192]
  mov eax,[gt_w]                ; every eighth point, and one more
  add eax,7
  shr eax,3
  inc eax
  mov [spv+SV_CW],eax
  lea eax,[rax*8+8]
  mov [spv+SV_MW],eax
  imul eax,eax,9*8+8*4
  add rax,UI_WSTK+512+64+4095
  and rax,-4096
  mov [uiwsz],rax
  shl rax,5                     ; UI_WMAX
  add rbx,rax
  mov eax,[gt_h]
  add eax,7
  shr eax,3
  mov [uistrips],eax
  inc eax
  imul eax,[spv+SV_CW]
  lea rbx,[rbx+rax*8]
  lea rbx,[rbx+r12*2]
  lea rbx,[rbx+r13*2]
  shr rbx,12
  mov [spv+SV_PG],rbx
  mov eax,[gt_h]                ; its place: near the bottom
  xor edx,edx
  mov ecx,20
  div ecx
  mov ecx,[gt_h]
  sub ecx,eax
  sub ecx,[uih]
  js .r
  mov [uiy],ecx
  bs AllocatePages,0,2,rbx,@spv+SV_GRID
  test rax,rax
  jnz .r
  mov rax,[spv+SV_GRID]
  add rax,SPG_B
  mov [spv+SV_TMP],rax
  add rax,r13
  mov [spv+SV_RBUF],rax
  add rax,r13
  mov [spv+SV_LOW],rax
  add rax,r12
  mov [spv+SV_BACK],rax
  add rax,r12
  mov [uibufs],rax
  mov [uinext],rax
  mov [uicur],rax
  add rax,[uipsz]
  mov [uibufs+8],rax
  add rax,[uipsz]
  mov [uibufs+16],rax
  add rax,[uipsz]
  add rax,4095
  and rax,-4096
  mov [uiwmem],rax
  mov rcx,[uiwsz]
  shl rcx,5
  add rax,rcx
  mov [spv+SV_CORN],rax
  mov dword [spv+SV_FINE],1
  mov dword [uifrm],0
  mov qword [uisum],0
  mov dword [uiworst],0
  mov eax,[gt_fmt]
  mov [spv+SV_FMT],eax
  mov dword [spv+SV_LW],0
  mov dword [spv+SV_RY],-1
  mov dword [spv+SV_BDIV],16    ; one ray for 4 by 4 pixels to begin with
  mov dword [spv+SV_DIM],256
  mov dword [spv+SV_PAN],0
  mov dword [uiramp],0
  mov byte [uipanel],0
  call sp_tsc
  mov rbx,rax
  bs Stall,20000
  call sp_tsc
  sub rax,rbx
  imul rax,rax,50
  mov [spv+SV_HZ],rax
  call sp_field
  call sp_tsc
  mov [spv+SV_T0],rax
  mov byte [uion],1
  call ui_fork
.film:                          ; the letters come in
  call ui_tick
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .key
  call sp_now
  comiss xmm0,[f_film]
  jb .film
  jmp .r
.key:
  cmp word [keystroke],23       ; Esc: no picture at all
  jne .r
  call ui_leave
.r:
  popall
.none:
  ret

sp_now:                         ; -> xmm0 = seconds since it began
  call sp_tsc
  sub rax,[spv+SV_T0]
  cvtsi2sd xmm0,rax
  cvtsi2sd xmm1,qword [spv+SV_HZ]
  divsd xmm0,xmm1
  cvtsd2ss xmm0,xmm0
  ret

ui_ms:                          ; rax = clock ticks -> milliseconds
  imul rax,rax,1000
  xor edx,edx
  div qword [spv+SV_HZ]
  ret

ui_cam:                         ; the next picture's time, camera and size. Clobbers all but rbx rbp r12-r14
  call sp_now
  movss [spv+SV_T],xmm0
  cmp byte [uipanel],0          ; a panel is wanted: the letters go up for it, then it appears
  je .cam
  subss xmm0,[uipt]
  divss xmm0,[f_panr]
  xorps xmm1,xmm1
  maxss xmm0,xmm1
  minss xmm0,[sp_one4]
  movaps xmm1,xmm0              ; gently: t t (3 - 2t)
  addss xmm1,xmm1
  movss xmm2,[f_3]
  subss xmm2,xmm1
  mulss xmm2,xmm0
  mulss xmm2,xmm0
  movss [spv+SV_PAN],xmm2
  mulss xmm0,[sp_255]
  addss xmm0,[sp_one4]
  cvttss2si eax,xmm0
  mov [uiramp],eax
.cam:
  mov eax,[gt_w]
  mov ecx,[gt_h]
  cmp dword [uiapn],0           ; the other cores: all the screen has
  jne sp_cam
  mov ecx,[spv+SV_BDIV]
  mov eax,[gt_h]
  lea eax,[rax*4+rcx-1]
  xor edx,edx
  div ecx
  mov r8d,eax
  mov eax,[gt_w]
  lea eax,[rax*4+rcx-1]
  xor edx,edx
  div ecx
  mov ecx,r8d
  jmp sp_cam

ui_flip:                        ; the picture worked on is ready: it is the one to show. Clobbers as ui_cam
  mov rax,[spv+SV_BACK]
  xchg rax,[spv+SV_LOW]
  mov [spv+SV_BACK],rax
  mov eax,[spv+SV_WI]
  mov [spv+SV_LW],eax
  mov eax,[spv+SV_HI]
  mov [spv+SV_LH],eax
  mov eax,32768*4
  xor edx,edx
  div dword [spv+SV_BDIV]
  mov [spv+SV_BASE],eax
ui_latch:                       ; the panel to show with it
  mov al,1                      ; the panel as it is now; if it is being drawn, as it was
  xchg [uilock],al
  test al,al
  jnz .r
  mov rax,[uinext]
  mov [uicur],rax
  cmp byte [uipanel],2          ; a message with a wait going on: one to three dots, changing
  jne .un
  call sp_now
  addss xmm0,xmm0
  cvttss2si eax,xmm0
  xor edx,edx
  mov ecx,3
  div ecx
  inc edx
  cmp edx,[uidotn]
  je .un
  mov [uidotn],edx
  push rbx
  mov ebx,edx
  mov eax,[gt_chh]              ; what was there goes: the panel's own colour, from beside it
  imul eax,eax,3
  shr eax,2
  imul eax,[uiw]
  add eax,[uidx]
  mov rdi,[uicur]
  lea rdi,[rdi+rax*4]
  mov r8d,[gt_cw]
  lea r8d,[r8*3]
  mov eax,[rdi+r8*4]
  mov edx,[gt_chh]
.y:
  mov rsi,rdi
  mov ecx,r8d
  rep stosd
  mov ecx,[uiw]
  lea rdi,[rsi+rcx*4]
  dec edx
  jnz .y
  push qword [uibuf]
  mov rax,[uicur]
  mov [uibuf],rax
  lea rsi,[uidots+3]
  sub rsi,rbx
  mov ecx,[uidx]
  mov edx,[gt_chh]
  imul edx,edx,3
  shr edx,2
  mov eax,UC_RED
  mov r8d,3
  call ui_text
  pop qword [uibuf]
  pop rbx
.un:
  mov byte [uilock],0
.r: ret

ui_rate:                        ; rax = clock ticks the last picture took: counted, and the next finer or coarser
  call ui_ms
  inc dword [uifrm]
  add [uisum],rax
  cmp eax,[uiworst]
  jbe .w
  mov [uiworst],eax
.w:
  cmp dword [uiapn],0
  je .one
  mov ecx,[spv+SV_FINE]         ; the other cores: every pixel, unless that takes too long
  cmp eax,90
  ja .fcoarse
  cmp eax,30
  jae .r
  shr ecx,1
  jz .r
  mov [spv+SV_FINE],ecx
  ret
.fcoarse:
  cmp ecx,8
  jae .r
  shl dword [spv+SV_FINE],1
  ret
.one:
  mov ecx,66                    ; what we aim for, in ms
  cmp byte [uipanel],0
  je .t
  mov ecx,90                    ; little moves now: rather sharp than smooth
.t:
  mov r8d,[spv+SV_BDIV]
  mov edx,ecx                   ; over 1.3 times that: coarser
  imul edx,edx,83
  shr edx,6
  cmp eax,edx
  ja .slow
  mov edx,ecx                   ; under 0.8 times: finer
  imul edx,edx,51
  shr edx,6
  cmp eax,edx
  jae .r
  dec r8d
  cmp r8d,8
  jae .set
  ret
.slow:
  mov edx,r8d
  shr edx,3
  lea r8d,[r8+rdx+1]
  cmp r8d,32
  jbe .set
  mov r8d,32
.set:
  mov [spv+SV_BDIV],r8d
.r: ret

; ---- the other cores: they share out the rows of corners (sp_corner), then the strips between them, which go
; straight to the screen; whoever finishes the last one prepares what is next.
; [uijob] = which round (even: corners, odd: strips) and how many are still to take
ui_work:                        ; what each of them runs, as the firmware calls it
  pushall
  mov rbp,rsp
  mov eax,1
  lock xadd [uiidx],eax
  cmp eax,UI_WMAX
  jae .none
  imul rax,[uiwsz]
  add rax,[uiwmem]
  mov r14,rax
  mov rbx,cr0
  mov r12,cr4
  mov rax,rbx                   ; SSE allowed here too
  and rax,~0xC
  or rax,2
  mov cr0,rax
  mov rax,r12
  or rax,0x600
  mov cr4,rax
  lea rsp,[r14+UI_WSTK-512]
  fxsave [rsp]
  push rbx
  push r12
  ldmxcsr [uimxc]
  cld
  lea r15,[r14+UI_WSTK]
  mov r13d,-1
  lock inc dword [uiwork]
.job:
  cmp byte [uistop],0
  jne .end
  mov rax,[uijob]
  test eax,eax
  jz .wait
  lea rcx,[rax-1]
  lock cmpxchg [uijob],rcx
  jne .job
  mov r12d,eax                  ; this one is ours
  shr rax,32
  cmp eax,r13d
  je .same
  mov r13d,eax                  ; a new round: the variables as they are now
  lea rsi,[spv]
  mov rdi,r15
  mov ecx,SV_SIZE/8
  rep movsq
  lea rax,[r15+512]
  mov [r15+SV_TMP],rax
  mov ecx,[r15+SV_MW]
  imul ecx,ecx,9*8
  add rax,rcx
  mov [r15+SV_PIX],rax
.same:
  test r13d,1
  jnz .show
  mov eax,[uistrips]
  inc eax
  sub eax,r12d
  mov r12d,eax
  call sp_corner
  jmp .did
.show:
  mov eax,[uistrips]
  sub eax,r12d
  mov r12d,eax
  call sp_strip
  call ui_strip
.did:
  lock dec dword [uileft]
  jnz .job
  push r15                      ; the last of the round
  test r13d,1
  jnz .shown
  call ui_latch
  mov ecx,[uistrips]
  jmp .next
.shown:
  call sp_tsc
  mov rcx,rax
  xchg rcx,[uift]
  sub rax,rcx
  call ui_rate
  call ui_cam
  mov ecx,[uistrips]
  inc ecx
.next:
  pop r15
  mov [uileft],ecx
  lea eax,[r13+1]
  shl rax,32
  or rax,rcx
  mov [uijob],rax
  jmp .job
.wait:
  pause
  jmp .job
.end:
  sfence
  pop r12
  pop rbx
  fxrstor [rsp]
  mov cr4,r12
  mov cr0,rbx
  mov rsp,rbp
  lock dec dword [uiwork]
.none:
  popall
  ret
align 4
uimxc: dd 0x1F80

ui_strip:                       ; strip r12d in [SV_PIX], the panel over it, to the screen
  push r12
  push r13
  push r14
  mov r14,[r15+SV_PIX]
  shl r12d,3
  mov r13d,8
.y:
  cmp r12d,[gt_h]
  jae .r
  mov [r15+SV_RBUF],r14
  pxor xmm7,xmm7
  call ui_over
  mov eax,r12d
  mov rdi,[gt_pitch]
  imul rdi,rax
  add rdi,[gt_fb]
  mov rsi,r14
  mov ecx,[gt_w]
  rep movsd
  mov eax,[r15+SV_MW]
  lea r14,[r14+rax*4]
  inc r12d
  dec r13d
  jnz .y
.r:
  pop r14
  pop r13
  pop r12
  ret

ui_fork:                        ; let the other cores draw, if there are any. Preserves all
  cmp byte [uion],0
  je .r
  cmp dword [uiapn],0
  jne .r
  cmp byte [uistuck],0
  jne .r
  pushall
  bs LocateProtocol,@g_mp,0,@mpp
  test rax,rax
  jnz .no
  proto 0x00,[mpp],@ncpu,@ncpu+8
  test rax,rax
  jnz .no
  cmp dword [ncpu+8],2
  jb .no
  bs CreateEvent,0,0,0,0,@uiev
  test rax,rax
  jnz .no
  mov byte [uistop],0
  mov dword [uiidx],0
  mov dword [uiwork],0
  mov eax,[ncpu+8]
  dec eax
  mov [uiapn],eax
  call sp_tsc
  mov [uift],rax
  call ui_cam
  mov ecx,[uistrips]
  inc ecx
  mov [uileft],ecx
  mov [uijob],rcx
  lea rbx,[ui_work]
  proto 0x10,[mpp],rbx,0,[uiev],0,0,0    ; does not wait for them
  test rax,rax
  jnz .bad
  mov ebx,200                   ; are they there?
.w:
  cmp dword [uiwork],0
  jne .ok
  bs Stall,1000
  dec ebx
  jnz .w
.bad:
  call ui_halt
.no:
  jmp .ok
.ok:
  popall
.r: ret

ui_halt:                        ; the other cores stop; the picture goes on here. Preserves all
  cmp dword [uiapn],0
  je .r
  pushall
  mov byte [uistop],1
  mov ebx,20000
.w:
  cmp dword [uiwork],0
  je .gone
  bs Stall,100
  dec ebx
  jnz .w
  mov byte [uistuck],1          ; their memory stays theirs, and they are not asked again
  jmp .off
.gone:
  mov ebx,1000                  ; the firmware notices, too
.e:
  bs CheckEvent,[uiev]
  test rax,rax
  jz .close
  bs Stall,1000
  dec ebx
  jnz .e
  mov byte [uistuck],1
  jmp .off
.close:
  bs CloseEvent,[uiev]
.off:
  mov eax,[uiapn]
  mov [uihad],eax
  mov dword [uiapn],0
  mov dword [spv+SV_RY],-1
  mov dword [spv+SV_LW],0       ; no picture of our own yet
  mov dword [spv+SV_BDIV],16
.done:
  popall
.r: ret

ui_tick:                        ; a few milliseconds' work on the picture. Preserves everything; calls no firmware
  cmp byte [uion],0
  je .r
  cmp dword [uiapn],0           ; others do it
  jne .r
  cmp byte [uibusy],0
  jne .r
  pushall
  mov byte [uibusy],1
  mov rbp,rsp
  sub rsp,512
  and rsp,-16
  fxsave [rsp]
  ldmxcsr [uimxc]
  cld
  call sp_tsc
  mov r12,rax
  cmp dword [spv+SV_RY],0
  jge .rows
  mov qword [spv+SV_SPENT],0
  call ui_cam
  mov dword [spv+SV_RY],0
.rows:
  lea r15,[spv]
  mov r9d,[spv+SV_RY]
  mov eax,r9d
  imul eax,[spv+SV_WI]
  mov rdi,[spv+SV_BACK]
  lea rdi,[rdi+rax*4]
.row:
  call sp_row
  inc r9d
  cmp r9d,[spv+SV_HI]
  jae .done
  call sp_tsc
  sub rax,r12
  call ui_ms
  cmp eax,3
  jb .row
  mov [spv+SV_RY],r9d
  call sp_tsc
  sub rax,r12
  add [spv+SV_SPENT],rax
  jmp .out
.done:                          ; a picture is ready: show it, and choose how fine the next is
  mov dword [spv+SV_RY],-1
  call ui_flip
  call ui_show
  call sp_tsc
  sub rax,r12
  add rax,[spv+SV_SPENT]
  call ui_rate
.out:
  fxrstor [rsp]
  mov rsp,rbp
  mov byte [uibusy],0
  popall
.r: ret

ui_show:                        ; the last picture, with the panel, to the screen
  cmp dword [uiapn],0
  jne .r
  cmp dword [spv+SV_LW],0
  je .r
  mov rax,[uinext]
  mov [uicur],rax
  mov rdi,[gt_fb]
  mov r10d,[gt_w]
  mov r11d,[gt_h]
  mov rsi,[gt_pitch]
  jmp sp_blit
.r: ret

ui_over:                        ; in sp_blit: r12d = row, [r15+SV_RBUF] = its pixels: the panel's over them. xmm6 = brightness
  cmp dword [uiramp],0
  je .r
  mov eax,r12d
  sub eax,[uiy]
  js .r
  cmp eax,[uih]
  jae .r
  mov ecx,[uiw]
  imul eax,ecx
  mov rsi,[uicur]
  lea rsi,[rsi+rax*4]
  mov rdi,[r15+SV_RBUF]
  mov eax,[uix]
  lea rdi,[rdi+rax*4]
  mov eax,[uiramp]
  imul eax,[r15+SV_DIM]
  shr eax,8
  movd xmm3,eax
  pshuflw xmm3,xmm3,0
  movd xmm2,[uic256]
  pshuflw xmm2,xmm2,0
  xor edx,edx
.x:
  mov eax,[rsi+rdx*4]
  test eax,eax
  jz .n
  movd xmm0,eax
  punpcklbw xmm0,xmm7
  pmullw xmm0,xmm3
  psrlw xmm0,8
  pshuflw xmm1,xmm0,0xFF        ; how much it hides
  movdqa xmm4,xmm2
  psubw xmm4,xmm1
  movd xmm1,[rdi+rdx*4]
  punpcklbw xmm1,xmm7
  pmullw xmm1,xmm4
  psrlw xmm1,8
  paddw xmm0,xmm1
  packuswb xmm0,xmm0
  movd [rdi+rdx*4],xmm0
.n:
  inc edx
  cmp edx,ecx
  jb .x
.r: ret
uic256: dd 256

ui_stall:                       ; rcx = microseconds: as the firmware's Stall, the picture going on
  cmp byte [uion],0
  jne .ui
  bs Stall,rcx
  ret
.ui:
  push rbx
  push rsi
  mov rax,rcx
  mul qword [spv+SV_HZ]
  mov ecx,1000000
  div rcx
  mov rbx,rax
  call sp_tsc
  add rbx,rax                   ; until then
.l:
  call ui_tick
  call sp_tsc
  cmp rax,rbx
  jae .r
  bs Stall,200
  jmp .l
.r:
  pop rsi
  pop rbx
  ret

ui_leave:                       ; the picture goes dark, the terminal appears with all that was said. Preserves all
  cmp byte [uion],0
  je .r
  pushall
  mov ebx,208
  cmp dword [uiapn],0
  je .f
.g:                             ; the other cores draw it darker and darker
  mov [spv+SV_DIM],ebx
  bs Stall,45000
  sub ebx,52
  jns .g
  call ui_halt
  jmp .dark
.f:
  mov [spv+SV_DIM],ebx
  mov byte [uibusy],1
  call ui_show
  mov byte [uibusy],0
  bs Stall,15000
  sub ebx,48
  jns .f
.dark:
  mov byte [uion],0
  lea rdi,[uitext]              ; may have held a password
  mov ecx,256
  xor eax,eax
  rep stosb
  cmp byte [uistuck],0
  jne .kept
  bs 48,[spv+SV_GRID],[spv+SV_PG]
.kept:
  call flush                    ; for the log only: how it went
%ifndef FAKEWIFI                ; (the tests read it on the console)
  mov byte [muted],1
%endif
  print `[picture: `
  mov eax,[uifrm]
  call putdec
  print ` frames, `
  mov rax,[uisum]
  mov ecx,[uifrm]
  test ecx,ecx
  jz .nof
  xor edx,edx
  div rcx
  call putdec
  print ` ms each, the longest `
  mov eax,[uiworst]
  call putdec
  print ` ms, last `
  mov eax,[spv+SV_WI]
  call putdec
  print `x`
  mov eax,[spv+SV_HI]
  call putdec
  print ` in squares of `
  mov eax,[spv+SV_FINE]
  call putdec
  print `, other cores: `
  mov eax,[uihad]
  call putdec
.nof:
  print `]\n`
  call flush
  mov byte [muted],0
  call gt_redraw
  call gt_curon
  popall
.r: ret

; ---- drawing in the panel: pixels as 0xAARRGGBB, colours already weighed by AA ----
ui_mix:                         ; [rdi] towards colour eax, r11d 256ths. Clobbers xmm0-3 r11
  movd xmm0,[rdi]
  punpcklbw xmm0,xmm7
  movd xmm1,eax
  punpcklbw xmm1,xmm7
  movd xmm2,r11d
  pshuflw xmm2,xmm2,0
  movd xmm3,[uic256]
  pshuflw xmm3,xmm3,0
  psubw xmm3,xmm2
  pmullw xmm0,xmm3
  pmullw xmm1,xmm2
  paddw xmm0,xmm1
  psrlw xmm0,8
  packuswb xmm0,xmm0
  movd [rdi],xmm0
  ret

ui_colour:                      ; eax = 0xRRGGBB -> as this screen has it, opaque
  or eax,0xFF000000
  cmp qword [gt_fmt],0
  jne .r
  bswap eax                     ; BB GG RR FF
  ror eax,8                     ; FF BB GG RR
.r: ret

ui_box:                         ; ecx x, edx y, r8d width, r9d height, r10d radius, eax colour, r11d 256ths
  pushall
  mov ebp,r11d
  mov r12d,ecx
  mov r13d,edx
  pxor xmm7,xmm7
  call ui_colour
  mov r14d,eax
  mov eax,r13d                  ; first pixel
  imul eax,[uiw]
  add eax,r12d
  mov rdi,[uibuf]
  lea rbx,[rdi+rax*4]
  xor edx,edx
.y:
  xor ecx,ecx
  mov rdi,rbx
.x:
  mov r11d,ebp
  mov esi,ecx                   ; how far into a corner, both ways
  mov eax,r8d
  sub eax,ecx
  dec eax
  cmp eax,esi
  cmovb esi,eax
  mov r15d,edx
  mov eax,r9d
  sub eax,edx
  dec eax
  cmp eax,r15d
  cmovb r15d,eax
  cmp esi,r10d
  jae .in
  cmp r15d,r10d
  jae .in
  mov eax,r10d
  sub eax,esi
  cvtsi2ss xmm0,eax
  mov eax,r10d
  sub eax,r15d
  cvtsi2ss xmm1,eax
  subss xmm0,[f_half]
  subss xmm1,[f_half]
  mulss xmm0,xmm0
  mulss xmm1,xmm1
  addss xmm0,xmm1
  sqrtss xmm0,xmm0
  cvtsi2ss xmm1,r10d
  addss xmm1,[f_half]
  subss xmm1,xmm0               ; how much of the pixel is inside
  xorps xmm0,xmm0
  maxss xmm1,xmm0
  minss xmm1,[sp_one4]
  cvtsi2ss xmm0,r11d
  mulss xmm0,xmm1
  cvttss2si r11d,xmm0
.in:
  mov eax,r14d
  call ui_mix
  add rdi,4
  inc ecx
  cmp ecx,r8d
  jb .x
  mov eax,[uiw]
  lea rbx,[rbx+rax*4]
  inc edx
  cmp edx,r9d
  jb .y
  popall
  ret

ui_text:                        ; rsi = UTF-8, ecx x, edx y, eax colour, r8d = most characters. -> ecx behind it
  push rbx
  push rbp
  push rsi
  push rdi
  push r12
  push r13
  push r14
  push r15
  mov r12d,ecx
  mov r13d,edx
  mov r15d,r8d
  pxor xmm7,xmm7
  call ui_colour
  mov r14d,eax
.c:
  dec r15d
  js .e
  cmp byte [rsi],0
  je .e
  movzx eax,byte [rsi]
  cmp al,0x80
  jb .asc
  call uchar
  jmp .g0
.asc:
  inc rsi
.g0:
  sub eax,32
  jb .q
  cmp eax,126-32
  jbe .g
  sub eax,160-32-95
  cmp eax,95
  jb .q
  cmp eax,FONT_GLYPHS-1
  jbe .g
.q:
  mov eax,'?'-32
.g:
  push rsi
  imul eax,dword [gt_gsz]
  mov rsi,[gt_font]
  add rsi,rax
  mov eax,r13d
  imul eax,[uiw]
  add eax,r12d
  mov rdi,[uibuf]
  lea rbp,[rdi+rax*4]
  mov ebx,[gt_chh]
.y:
  mov rdi,rbp
  mov ecx,[gt_cw]
  shr ecx,1
.x:
  movzx r11d,byte [rsi]
  and r11d,15
  jz .x1
  imul r11d,r11d,17
  mov eax,r14d
  call ui_mix
.x1:
  add rdi,4
  movzx r11d,byte [rsi]
  shr r11d,4
  jz .x2
  imul r11d,r11d,17
  mov eax,r14d
  call ui_mix
.x2:
  add rdi,4
  inc rsi
  dec ecx
  jnz .x
  mov eax,[uiw]
  lea rbp,[rbp+rax*4]
  dec ebx
  jnz .y
  pop rsi
  add r12d,[gt_cw]
  jmp .c
.e:
  mov ecx,r12d
  pop r15
  pop r14
  pop r13
  pop r12
  pop rdi
  pop rsi
  pop rbp
  pop rbx
  ret

; ---- the panel ----
UC_TEXT equ 0xF2F4F8
UC_DIM  equ 0x98A0B0
UC_BACK equ 0x0B0D14
UC_FLD  equ 0x232838
UC_RED  equ 0xE8412A
UC_LINE equ 0x5A6478

%macro uiq 2                    ; register = quarters of a line
  mov %1,[gt_chh]
  imul %1,%1,%2
  shr %1,2
%endmacro

ui_draw:                        ; the whole panel afresh. Preserves all; clobbers xmm
  pushall
  mov rdi,[uibuf]
  mov ecx,[uiw]
  imul ecx,[uih]
  xor eax,eax
  rep stosd
  xor ecx,ecx
  xor edx,edx
  mov r8d,[uiw]
  mov r9d,[uih]
  uiq r10d,3
  mov eax,UC_BACK
  mov r11d,205
  call ui_box
  mov ecx,[gt_cw]
  add ecx,ecx
  uiq edx,3
  mov eax,UC_TEXT
  mov rsi,[uititle]
  mov r8d,UI_COLS-8
  call ui_text
  cmp byte [uipanel],1
  je .form
  cmp byte [uipanel],3          ; done: no dots
  je .said
  mov [uidx],ecx                ; dots go here (ui_flip)
  mov dword [uidotn],0
.said:
  mov ecx,[gt_cw]
  add ecx,ecx
  uiq edx,10
  mov eax,UC_DIM
  mov rsi,[uimsg]
  mov r8d,UI_COLS-4
  call ui_text
  jmp .r
.form:
  cmp dword [uiln],0
  je .nolist
  uiq edx,11
  mov rsi,[uilab1]
  call .label
  uiq edx,10
  xor eax,eax
  call .field
  mov eax,[uisel]
  lea rsi,[uilist]
  mov rsi,[rsi+rax*8]
  uiq edx,11
  mov eax,UC_TEXT
  mov r8d,UI_COLS-19
  call .infld
  mov ecx,[uiw]                 ; it opens
  mov eax,[gt_cw]
  lea eax,[rax*5]
  sub ecx,eax
  uiq edx,11
  lea rsi,[uidown]
  mov eax,UC_DIM
  mov r8d,1
  call ui_text
.nolist:
  cmp qword [uilab2],0
  je .notext
  uiq edx,19
  mov rsi,[uilab2]
  call .label
  uiq edx,18
  mov eax,1
  call .field
  lea rsi,[uitext]              ; the end of it, if it is longer than the field
  mov eax,[uitn]
  cmp byte [uimask],0
  je .plain
  lea rsi,[uistars+UI_COLS-20]
  cmp eax,UI_COLS-20
  jbe .st
  mov eax,UI_COLS-20
.st:
  sub rsi,rax
  jmp .val
.plain:
  sub eax,UI_COLS-20
  jbe .val
  add rsi,rax
.pl:
  mov al,[rsi]                  ; not from the middle of a character
  and al,0xC0
  cmp al,0x80
  jne .val
  inc rsi
  jmp .pl
.val:
  uiq edx,19
  mov eax,UC_TEXT
  mov r8d,UI_COLS-20
  call .infld
  cmp dword [uifocus],1
  jne .notext
  cmp byte [uiopen],0
  jne .notext
  uiq edx,19                    ; the cursor
  mov r8d,[gt_cw]
  shr r8d,2
  mov r9d,[gt_chh]
  xor r10d,r10d
  mov eax,UC_RED
  mov r11d,256
  call ui_box
.notext:
  cmp qword [uibtn],0
  je .nobtn
  call .fx
  uiq edx,27
  mov r8d,[gt_cw]
  imul r8d,r8d,14
  uiq r9d,7
  uiq r10d,2
  mov eax,UC_FLD
  cmp dword [uifocus],2
  jne .bt
  mov eax,UC_RED
.bt:
  mov r11d,256
  call ui_box
  mov rsi,[uibtn]
  xor eax,eax
.bl:
  cmp byte [rsi+rax],0
  je .be
  inc eax
  jmp .bl
.be:
  neg eax
  add eax,14
  imul eax,[gt_cw]
  shr eax,1
  add ecx,eax
  uiq edx,29
  inc edx
  mov eax,UC_TEXT
  mov r8d,14
  call ui_text
.nobtn:
  cmp qword [uimsg],0
  je .nomsg
  mov ecx,[gt_cw]
  add ecx,ecx
  uiq edx,37
  mov eax,0xFF7A5C
  mov rsi,[uimsg]
  mov r8d,UI_COLS-4
  call ui_text
.nomsg:
  mov ecx,[gt_cw]
  add ecx,ecx
  uiq edx,42
  mov eax,UC_LINE
  lea rsi,[uihint]
  mov r8d,UI_COLS-4
  call ui_text
  cmp byte [uiopen],0
  je .r
  mov ebx,[uiln]                ; the open list, over what is below
  sub ebx,[uitop]
  cmp ebx,UI_SHOW
  jbe .ol
  mov ebx,UI_SHOW
.ol:
  call .fx
  uiq edx,16
  mov r8d,[uiw]
  sub r8d,ecx
  mov eax,[gt_cw]
  add eax,eax
  sub r8d,eax
  uiq r9d,5
  imul r9d,ebx
  uiq eax,1
  add r9d,eax
  uiq r10d,1
  mov eax,0x2E3448
  mov r11d,256
  call ui_box
  xor ebp,ebp
.oi:
  cmp ebp,ebx
  jae .more
  uiq edi,5
  imul edi,ebp
  uiq eax,16
  add edi,eax
  uiq eax,1
  shr eax,1
  add edi,eax                   ; this line's top
  mov eax,[uitop]
  add eax,ebp
  cmp eax,[uisel]
  jne .os
  push r8
  mov edx,edi
  uiq r9d,5
  uiq r10d,1
  mov eax,UC_RED
  mov r11d,256
  call ui_box
  pop r8
.os:
  mov eax,[uitop]
  add eax,ebp
  lea rsi,[uilist]
  mov rsi,[rsi+rax*8]
  uiq edx,1
  shr edx,1
  add edx,edi
  mov eax,UC_TEXT
  push r8
  mov r8d,UI_COLS-17
  call .infld
  pop r8
  call .fx
  inc ebp
  jmp .oi
.more:                          ; there are others below
  mov eax,[uitop]
  add eax,ebx
  cmp eax,[uiln]
  jae .r
  mov ecx,[uiw]
  mov eax,[gt_cw]
  lea eax,[rax*5]
  sub ecx,eax
  uiq edx,16+(UI_SHOW-1)*5
  lea rsi,[uidown]
  mov eax,UC_TEXT
  mov r8d,1
  call ui_text
.r:
  popall
  ret
.fx:                            ; ecx = where fields begin
  mov ecx,[gt_cw]
  imul ecx,ecx,13
  ret
.label:                         ; rsi, edx
  mov ecx,[gt_cw]
  add ecx,ecx
  mov eax,UC_DIM
  mov r8d,11
  jmp ui_text
.infld:                         ; text in a field: rsi, edx, eax, r8d
  mov ecx,[gt_cw]
  imul ecx,ecx,14
  jmp ui_text
.field:                         ; edx = top, eax = which: brighter edge when it has the keyboard
  push rdx
  push rax
  call .fx
  mov r8d,[uiw]
  sub r8d,ecx
  mov eax,[gt_cw]
  add eax,eax
  sub r8d,eax
  uiq r9d,6
  uiq r10d,1
  pop rax
  mov esi,UC_LINE
  cmp eax,[uifocus]
  jne .fe
  mov esi,UC_RED
.fe:
  mov eax,esi
  mov r11d,256
  call ui_box
  mov eax,[gt_cw]
  shr eax,3
  add ecx,eax
  add edx,eax
  add eax,eax
  sub r8d,eax
  sub r9d,eax
  mov eax,UC_FLD
  call ui_box
  pop rdx
  ret
uidots: db '...',0
uidown: db 'v',0
uistars: times UI_COLS-20 db '*'
  db 0
uihint: db 'Tab: next   Enter: choose   Esc: terminal',0

ui_panel:                       ; al = 1 a form, 2 a message with dots, 3 without: draw it, and have it appear
  push rbx
  mov bl,al
.lock:
  mov al,1
  xchg [uilock],al
  test al,al
  jz .mine
  pause
  jmp .lock
.mine:
  cmp byte [uipanel],0
  mov [uipanel],bl
  jne .there
  call sp_now
  movss [uipt],xmm0
.there:
  lea rcx,[uibufs]              ; one of three that is neither shown nor about to be
.pick:
  mov rax,[rcx]
  add rcx,8
  cmp rax,[uinext]
  je .pick
  cmp rax,[uicur]
  je .pick
  mov [uibuf],rax
  call ui_draw
  mov rax,[uibuf]
  mov [uinext],rax
  mov byte [uilock],0
  mov byte [uibusy],1
  call ui_show
  mov byte [uibusy],0
  pop rbx
  ret

ui_say:                         ; [uititle], [uimsg]: a message while something goes on. Preserves all
  cmp byte [uion],0
  je .r
  pushall
  mov al,2
  call ui_panel
  popall
.r: ret

ui_open:                        ; an empty form
  xor eax,eax
  mov [uiln],eax
  mov [uisel],eax
  mov [uitop],eax
  mov [uifocus],eax
  mov [uiopen],al
  mov [uitn],eax
  mov [uilab1],rax
  mov [uilab2],rax
  mov [uibtn],rax
  mov [uitmo],rax
  mov dword [uitmax],250
  mov byte [uimask],1
  mov [uitext],al
  ret

ui_form:                        ; -> eax = 0 button pressed, 1 Esc, 2 nobody there for [uitmo] seconds
  pushall
  bs SetWatchdogTimer,0,0,0,0   ; people take their time
  print `[setup: `              ; for the log and the serial line
  mov rsi,[uititle]
  call puts
  cmp qword [uimsg],0
  je .nm
  print `: `
  mov rsi,[uimsg]
  call puts
.nm:
  print `]\n`
  call log_sync
  call sp_tsc
  mov r12,rax                   ; the last key
.draw:
  mov eax,[uisel]               ; the chosen line stays in view
  cmp eax,[uitop]
  jae .t1
  mov [uitop],eax
.t1:
  sub eax,UI_SHOW-1
  jle .t2
  cmp eax,[uitop]
  jbe .t2
  mov [uitop],eax
.t2:
  mov al,1
  call ui_panel
.wait:
  call ui_tick
%ifndef ARM
  cmp byte [ownbcm],0
  je .nb
  call bcm_idle
.nb:
  call snd_poll
%endif
  xor ebx,ebx                   ; anything typed?
.keys:
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jnz .none
  call sp_tsc
  mov r12,rax
  mov qword [uitmo],0           ; somebody is there
  inc ebx
  call .key
  cmp eax,-1
  je .keys
  mov ebx,eax
  mov byte [uiopen],0
  jmp .ret
.none:
  test ebx,ebx
  jnz .draw
  cmp qword [uitmo],0
  je .wait
  call sp_tsc
  sub rax,r12
  xor edx,edx
  div qword [spv+SV_HZ]
  cmp rax,[uitmo]
  jb .wait
  mov ebx,2
.ret:
  mov [uians],ebx
  popall
  mov eax,[uians]
  ret
.key:                           ; one key -> eax = -1 go on, else the answer
  movzx eax,word [keystroke]
  movzx ecx,word [keystroke+2]
  cmp eax,23
  je .esc
  cmp ecx,27
  je .esc
  cmp ecx,9
  je .next
  cmp eax,1
  je .up
  cmp eax,2
  je .down
  cmp eax,8
  je .back
  cmp ecx,8
  je .back
  cmp ecx,127
  je .back
  cmp ecx,13
  je .enter
  cmp ecx,10
  je .enter
  cmp ecx,' '
  jb .on
  cmp dword [uifocus],1
  jne .nottext
  mov eax,[uitn]
  lea edx,[rax+3]
  cmp edx,[uitmax]
  ja .on
  lea rdi,[uitext]
  add rdi,rax
  mov eax,ecx
  call utf8
  mov byte [rdi],0
  lea rax,[uitext]
  sub rdi,rax
  mov [uitn],edi
  jmp .on
.nottext:
  cmp ecx,' '
  je .enter
.on:
  or eax,-1
  ret
.esc:
  mov eax,1
  ret
.back:
  cmp dword [uifocus],1
  jne .on
  mov eax,[uitn]
  lea rdi,[uitext]
.b:
  test eax,eax
  jz .bz
  dec eax
  mov cl,[rdi+rax]
  and cl,0xC0
  cmp cl,0x80
  je .b
.bz:
  mov byte [rdi+rax],0
  mov [uitn],eax
  jmp .on
.next:                          ; on to the next field there is
  mov byte [uiopen],0
  mov eax,[uifocus]
.nx:
  inc eax
  cmp eax,3
  jb .nx1
  xor eax,eax
.nx1:
  call .has
  jc .nx
  mov [uifocus],eax
  jmp .on
.up:
  cmp byte [uiopen],0
  je .prev
  cmp dword [uisel],0
  je .on
  dec dword [uisel]
  jmp .on
.prev:
  mov eax,[uifocus]
.pv:
  dec eax
  jns .pv1
  mov eax,2
.pv1:
  call .has
  jc .pv
  mov [uifocus],eax
  jmp .on
.down:
  cmp dword [uifocus],0
  jne .next
  cmp byte [uiopen],0
  je .opn
  mov eax,[uisel]
  inc eax
  cmp eax,[uiln]
  jae .on
  mov [uisel],eax
  jmp .on
.opn:
  mov byte [uiopen],1
  jmp .on
.enter:
  cmp dword [uifocus],0
  jne .go
  cmp byte [uiopen],0
  je .opn
  jmp .next                     ; chosen
.go:
  xor eax,eax
  ret
.has:                           ; CF if the form has no field eax
  cmp eax,1
  je .h1
  ja .hy
  cmp dword [uiln],0
  je .hn
.hy:
  clc
  ret
.h1:
  cmp qword [uilab2],0
  jne .hy
.hn:
  stc
  ret

ui_add:                         ; rsi = asciz: one more line for the list, copied. CF if it is full
  push rdi
  push rax
  push rcx
  cmp dword [uiln],128
  jae .no
  mov rdi,[uipp]
  lea rax,[uipool+UI_POOL-140]
  cmp rdi,rax
  jae .no
  mov eax,[uiln]
  inc dword [uiln]
  lea rcx,[uilist]
  mov [rcx+rax*8],rdi
  mov ecx,128
.c:
  lodsb
  stosb
  test al,al
  jz .e
  dec ecx
  jnz .c
  mov byte [rdi],0
  inc rdi
.e:
  mov [uipp],rdi
  clc
  jmp .r
.no:
  stc
.r:
  pop rcx
  pop rax
  pop rdi
  ret

; ---- step 1: a Wi-Fi network ----
ui_scan:                        ; the networks in reach -> [uinets], strongest first, [uinetn]
  push rbx
  push r12
  push r13
  mov dword [uinetn],0
%ifdef FAKEWIFI
  lea rsi,[.f1]
  mov ebx,-70
  call .put
  lea rsi,[.f2]
  mov ebx,-40
  call .put
  lea rsi,[.f1]
  mov ebx,-50
  call .put
  jmp .r
.f1: db 'Fake One',0
.f2: db 'Fake Two',0
%endif
  bs AllocatePool,2,8192,@wjsb
  test rax,rax
  jnz .r
  mov rdi,[wjsb]                ; no name: every network
  mov ecx,8192
  xor eax,eax
  rep stosb
  mov ecx,50
  mov edx,1
  mov rsi,[wjsb]
  mov r8d,36
  call wj_ioctl
  test rax,rax
  jnz .free
  mov ecx,4000000
  call ui_stall
  mov rdi,[wjsb]
  mov ecx,8192
  xor eax,eax
  rep stosb
  mov rdi,[wjsb]
  mov dword [rdi],8192
  mov ecx,51
  xor edx,edx
  mov rsi,[wjsb]
  mov r8d,8192
  call wj_ioctl
  test rax,rax
  jnz .free
  mov r12,[wjsb]
  mov r13d,[r12+8]
  add r12,12
.bss:
  test r13d,r13d
  jz .free
  mov rax,r12                   ; still inside the buffer?
  sub rax,[wjsb]
  cmp rax,8192-128
  jae .free
  movzx ecx,byte [r12+18]
  cmp ecx,32
  ja .nx
  lea rsi,[r12+19]
  lea rdi,[wjtmp]
  rep movsb
  mov byte [rdi],0
  movsx ebx,word [r12+78]
  lea rsi,[wjtmp]
  call .put
.nx:
  mov eax,[r12+4]
  cmp eax,64
  jb .free
  add r12,rax
  dec r13d
  jmp .bss
.free:
  bs FreePool,[wjsb]
.r:
  pop r13
  pop r12
  pop rbx
  ret
.put:                           ; rsi = name, ebx = signal: into its place; a name once, with its best signal
  push r12
  push r13
  cmp byte [rsi],' '
  jbe .pr
  mov r12,rsi
  xor r13d,r13d
.d:
  cmp r13d,[uinetn]
  jae .new
  imul eax,r13d,40
  lea rdi,[uinets+4]
  add rdi,rax
  mov rsi,r12
  call streqz
  je .old
  inc r13d
  jmp .d
.old:
  cmp ebx,[rdi-4]
  jle .pr
  mov [rdi-4],ebx
  jmp .rise
.new:
  cmp r13d,40
  jae .pr
  inc dword [uinetn]
  imul eax,r13d,40
  lea rdi,[uinets]
  add rdi,rax
  mov [rdi],ebx
  add rdi,4
  mov rsi,r12
  mov ecx,33
  rep movsb
.rise:                          ; stronger than the one before: change places
  test r13d,r13d
  jz .pr
  imul eax,r13d,40
  lea rdi,[uinets]
  add rdi,rax
  mov eax,[rdi]
  cmp eax,[rdi-40]
  jle .pr
  mov ecx,5
.sw:
  mov rax,[rdi+rcx*8-8]
  mov rdx,[rdi+rcx*8-48]
  mov [rdi+rcx*8-8],rdx
  mov [rdi+rcx*8-48],rax
  loop .sw
  dec r13d
  jmp .rise
.pr:
  pop r13
  pop r12
  ret

streqz:                         ; ZF if the strings at rsi and rdi are equal. Clobbers rax rcx
  xor ecx,ecx
.l:
  mov al,[rsi+rcx]
  cmp al,[rdi+rcx]
  jne .r
  inc ecx
  test al,al
  jnz .l
.r: ret

ui_wifi:                        ; at start: ask for a network if there is a Wi-Fi card and none is saved
  cmp byte [uion],0
  je .r
  call wj_load
  jnc .saved
  push rbx
  push r12
  call wj_find                  ; the card's service; its driver may not have been started
  jnc .have
%ifndef FAKEWIFI
  call bcm_find
  jc .no
  call ui_halt                  ; Apple's driver does not survive the other cores being busy, and it lists the networks
  uisay 'Looking for Wi-Fi networks',''
  xor r12d,r12d
.again:
  bs LocateHandleBuffer,0,0,0,@nh,@hbuf
  test rax,rax
  jnz .have
  xor ebx,ebx
.conn:
  mov rax,[hbuf]
  mov rsi,[rax+rbx*8]
  bs ConnectController,rsi,0,0,1
  call ui_tick
  inc rbx
  cmp rbx,[nh]
  jb .conn
  bs FreePool,[hbuf]
  call wj_find
  jnc .have
  mov ecx,1000000
  call ui_stall
  inc r12d
  cmp r12d,20
  jb .again
  mov dword [uinetn],0          ; no list, then; a name can still be typed
  jmp .ask
%endif
.have:
  call ui_halt
  uisay 'Looking for Wi-Fi networks',''
  call ui_scan
.ask:
  mov qword [uimsg],0
  mov byte [uifresh],1
  call ui_fork
  call ui_net
.no:
  pop r12
  pop rbx
.saved:
  call ui_whose
  uiset uititle,'Connecting to the network'
  lea rax,[wjname]
  cmp qword [wjn],0
  je .s
  uiset uititle,'Connecting to Wi-Fi'
.s:
  cmp qword [wjn],0
  jne .s2
  lea rax,[uihint-1]            ; an empty string
.s2:
  mov [uimsg],rax
  call ui_say
.r: ret

ui_joined:                      ; the network is there: said for a moment
  cmp byte [uion],0
  je .r
  lea rax,[wjname]
  uiset uititle,'Joined'
  cmp qword [wjn],0
  jne .n
  uiset uititle,'Connected'
  lea rax,[uihint-1]
.n:
  mov [uimsg],rax
  mov al,3
  call ui_panel
  mov ecx,1200000
  jmp ui_stall
.r: ret

ui_whose:                       ; will Apple's driver carry the network? Then the picture is drawn on this core
  cmp dword [uiapn],0
  je .r
  call bcm_find
  jc .r
  call wj_load
  jc .halt
  lea rsi,[p_nobcm]
  lea rdi,[bmark]
  mov ecx,8
  call fread
  jc .r                         ; no mark: ours will
.halt:
  call ui_halt
.r: ret

ui_again:                       ; the network did not take us: [uimsg] says why. CF if there is nothing new to try
  cmp byte [uion],0
  je .no
  call ui_net
  jc .no
  uiset uititle,'Connecting to Wi-Fi'
  lea rax,[wjname]
  mov [uimsg],rax
  call ui_say
  clc
  ret
.no:
  stc
  ret

ui_net:                         ; the form: -> [wjname], [wjpass], kept on the stick. CF if none was given
  push rbx
  push r12
.form:
  mov rax,[uimsg]
  push rax
  push rax
  call ui_open
  pop rax
  pop rax
  mov [uimsg],rax
  uiset uititle,'Join a Wi-Fi network'
  uiset uilab1,'Network'
  uiset uilab2,'Password'
  uiset uibtn,'Join'
  mov dword [uitmax],67
  lea rax,[uipool]
  mov [uipp],rax
  xor ebx,ebx
.l:
  cmp ebx,[uinetn]
  jae .le
  imul eax,ebx,40
  lea rsi,[uinets+4]
  add rsi,rax
  call ui_add
  inc ebx
  jmp .l
.le:
  cmp qword [wjn],0             ; the one tried last is chosen, and the password asked for
  je .fresh
  xor ebx,ebx
.f:
  cmp ebx,[uiln]
  jae .fa
  lea rax,[uilist]
  mov rdi,[rax+rbx*8]
  lea rsi,[wjname]
  call streqz
  je .fs
  inc ebx
  jmp .f
.fa:
  lea rsi,[wjname]
  call ui_add
.fs:
  mov [uisel],ebx
  mov dword [uifocus],1
  jmp .rest
.fresh:
  mov byte [uiopen],1
.rest:
  mov r12d,[uiln]               ; two more: r12 and the one after
  lea rsi,[.s_other]
  call ui_add
  lea rsi,[.s_wire]
  call ui_add
  cmp byte [uifresh],0          ; a saved network, and perhaps nobody here
  jne .ask
  mov qword [uitmo],45
.ask:
  call ui_form
  test eax,eax
  jnz .none
  mov eax,[uisel]
  cmp eax,r12d
  ja .cable
  je .other
  lea rcx,[uilist]
  mov rsi,[rcx+rax*8]
.name:                          ; rsi = the name
  lea rdi,[wjname]
  xor ecx,ecx
.n:
  mov al,[rsi+rcx]
  mov [rdi+rcx],al
  test al,al
  jz .ne
  inc ecx
  cmp ecx,33
  jb .n
.ne:
  mov [wjn],rcx
  mov ecx,[uitn]
  cmp ecx,68
  ja .bad
  push rcx
  lea rsi,[uitext]
  lea rdi,[wjpass]
  inc ecx
  rep movsb
  lea rdi,[uitext]              ; no longer needed here
  mov ecx,256
  xor eax,eax
  rep stosb
  pop rcx
  call wj_check
  jc .bad
  mov byte [uifresh],1
  call wj_store
  jc .store
  clc
  jmp .r
.store:
  print `[could not keep the network on the stick]\n`
  uiset uimsg,'Could not write that to the stick'
  jmp .form
.bad:
  uiset uimsg,'A password has 8 to 64 characters'
  jmp .form
.other:                         ; a name to type
  mov eax,[uitn]                ; (a password typed already is kept)
  push rax
  lea rsi,[uitext]
  lea rdi,[wjpass]
  lea ecx,[rax+1]
  cmp ecx,70
  jbe .ot
  mov ecx,70
.ot:
  rep movsb
  call ui_open
  uiset uititle,'Join a Wi-Fi network by its name'
  mov qword [uimsg],0
  uiset uilab2,'Name'
  uiset uibtn,'Next'
  mov dword [uitmax],34
  mov byte [uimask],0
  mov dword [uifocus],1
  call ui_form
  pop rcx
  test eax,eax
  jnz .none
  cmp dword [uitn],0
  je .form
  cmp dword [uitn],32
  ja .form
  lea rsi,[uitext]
  lea rdi,[wjname]
  push rcx
  mov ecx,[uitn]
  mov [wjn],rcx
  inc ecx
  rep movsb
  pop rcx
  test ecx,ecx
  jnz .typed
  mov qword [uimsg],0
  jmp .form                     ; now with that name in the list, and its password asked for
.typed:
  lea rsi,[wjpass]
  lea rdi,[uitext]
  mov [uitn],ecx
  inc ecx
  rep movsb
  lea rsi,[wjname]
  jmp .name
.cable:
  mov qword [wjn],0
  stc
  jmp .r
.none:
  cmp eax,1
  jne .late
  call ui_leave
.late:
  stc
.r:
  pop r12
  pop rbx
  ret
.s_other: db 'Another network...',0
.s_wire: db 'None: use a cable',0

wj_store:                       ; [wjname], [wjpass] -> \fumeos\wifi. CF if it cannot be written
  lea rsi,[p_upd]
  call mkdir
  lea rdi,[wjfile]              ; name, newline, password, newline
  lea rsi,[wjname]
  call wj_cpz
  lea rsi,[wjpass]
  call wj_cpz
  lea rax,[wjfile]
  mov rcx,rdi
  sub rcx,rax
  lea rsi,[p_wifi]
  lea rdi,[wjfile]
  call fwrite
  sbb rdx,rdx                   ; CF kept
  push rdx
  lea rdi,[wjfile]
  mov ecx,128
  xor eax,eax
  rep stosb
  pop rdx
  neg rdx
  ret

; ---- step 2: whose models, and the key ----
ui_key:                         ; -> [apikey], [keylen]. [uimsg] says what was wrong with the last one, or 0
  push rbx
.form:
  call ui_open
  uiset uititle,'Connect to a language model'
  uiset uilab1,'Provider'
  uiset uilab2,'API key'
  uiset uibtn,'Connect'
  lea rax,[uipool]
  mov [uipp],rax
  lea rsi,[.s_a]
  call ui_add
  lea rsi,[.s_o]
  call ui_add
  mov eax,[uiprov]
  mov [uisel],eax
  mov byte [uiopen],1
  cmp qword [uimsg],0
  je .ask
  mov byte [uiopen],0
  mov dword [uifocus],1
.ask:
  call ui_form
  test eax,eax
  jnz .esc
  mov eax,[uisel]
  mov [uiprov],eax
  cmp dword [uitn],8
  jb .short
  xor ecx,ecx                   ; Anthropic's begin with sk-ant-
  cmp dword [uitext],'sk-a'
  jne .o
  cmp dword [uitext+3],'ant-'
  je .k
.o:
  inc ecx
.k:
  cmp ecx,[uiprov]
  jne .wrong
  lea rsi,[uitext]
  lea rdi,[apikey]
  mov ecx,[uitn]
  mov [keylen],rcx
  inc ecx
  rep movsb
  lea rdi,[uitext]
  mov ecx,256
  xor eax,eax
  rep stosb
  mov byte [keynew],1
  mov qword [uimsg],0
  jmp .r
.short:
  uiset uimsg,'That is too short for an API key'
  jmp .form
.wrong:
  test ecx,ecx
  jz .isa
  uiset uimsg,'Anthropic keys begin with sk-ant-'
  jmp .form
.isa:
  uiset uimsg,'That is an Anthropic key, not an OpenAI key'
  jmp .form
.esc:
  call ui_leave
.r:
  pop rbx
  ret
.s_a: db 'Anthropic',0
.s_o: db 'OpenAI',0

ui_asking:                      ; talking to the provider
  cmp byte [uion],0
  je .r
  push rax
  uiset uititle,'Connecting to Anthropic'
  cmp dword [apikey],'sk-a'
  jne .o
  cmp dword [apikey+3],'ant-'
  je .s
.o:
  uiset uititle,'Connecting to OpenAI'
.s:
  lea rax,[uihint-1]
  mov [uimsg],rax
  call ui_say
  pop rax
.r: ret

ui_retry:                       ; it could not be reached
  call ui_open
  uiset uititle,'Could not reach the provider'
  mov rax,[neterr]
  mov [uimsg],rax
  uiset uibtn,'Try again'
  mov dword [uifocus],2
  call ui_form
  test eax,eax
  jz .r
  call ui_leave
.r: ret

; ---- step 3: the model ----
ui_model:                       ; ebx = how many are in [mlist] -> rax = which, from 0; CF if the terminal is to ask
  push r12
  call ui_open
  uiset uititle,'Choose a model'
  mov qword [uimsg],0
  uiset uilab1,'Model'
  uiset uibtn,'Select'
  lea rax,[uipool]
  mov [uipp],rax
  xor r12d,r12d
.l:
  cmp r12d,ebx
  jae .ask
  lea rax,[mlist]
  mov rsi,[rax+r12*8]
  key 'id'
  lea rdi,[uitext]
  jc .put
  inc rsi
  mov ecx,120
.c:
  lodsb
  cmp al,'"'
  je .put
  stosb
  dec ecx
  jnz .c
.put:
  mov byte [rdi],0
  lea rsi,[uitext]
  call ui_add
  jc .ask
  inc r12d
  jmp .l
.ask:
  mov byte [uitext],0
  mov byte [uiopen],1
  call ui_form
  test eax,eax
  jnz .esc
  mov eax,[uisel]
  clc
  jmp .r
.esc:
  call ui_leave
  stc
.r:
  pop r12
  ret
