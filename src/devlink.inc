; ---- dev link: build on another computer, try it here, read its log back there ----
; With \fumeos\dev on the stick ("a.b.c.d port secret", the secret 64 hex digits, written by
; tools/devlink.py), fumeos keeps what it shows in a log on the stick, and once the network is
; up talks to that computer: it sends the log, and takes a newer build signed with the secret,
; which it then tries through the self-update. A version on trial runs under the watchdog, so a
; hang comes back to the version before; the log of the try is sent at the next start.
; The talk is plain TCP: 'LOG ' len32 mac data -> 'K', and 'NEXT' have32 arch4 -> len32
; [mac32 image], and 'LINE' nonce32 -> len32 [mac32 line], the mac over nonce and line: a line to
; type at the prompt, as if typed here. A mac is HMAC-SHA-256(secret, SHA-256(data)).
LOG_ROOM equ 0x20000
PEND_MAX equ 0x80000

log_c:                          ; eax = UTF-16 unit -> UTF-8 in the log. Preserves all
  cmp eax,13
  je .r
%ifndef ARM
  cmp byte [nqtap],0
  je .nq
  call nq_put
.nq:
%endif
  push rax
  cmp eax,0x80
  jb .one
  cmp eax,0x800
  jb .two
  shr eax,12
  or al,0xE0
  call log_b
  mov eax,[rsp]
  shr eax,6
  and al,0x3F
  or al,0x80
  call log_b
  jmp .last
.two:
  shr eax,6
  or al,0xC0
  call log_b
.last:
  mov eax,[rsp]
  and al,0x3F
  or al,0x80
.one:
  call log_b
  pop rax
.r: ret

log_b:                          ; al -> the log. Preserves all
  push rcx
  push rdx
  mov rcx,[lpos]
  cmp rcx,LOG_ROOM
  jb .put
  push rsi                      ; full: keep the newer half
  push rdi
  lea rdi,[lbuf]
  lea rsi,[rdi+LOG_ROOM/2]
  mov ecx,LOG_ROOM/2
  rep movsb
  pop rdi
  pop rsi
  mov rcx,[lsent]
  sub rcx,LOG_ROOM/2
  jae .s
  xor ecx,ecx
.s:
  mov [lsent],rcx
  mov ecx,LOG_ROOM/2
.put:
  lea rdx,[lbuf]
  mov [rdx+rcx],al
  inc rcx
  mov [lpos],rcx
  pop rdx
  pop rcx
  ret

log_replay:                     ; after the screen was cleared: what was said before it, again
  mov rcx,[lpre]
  test rcx,rcx
  jz .t
  mov rax,[lpos]
  push rax
  lea rsi,[lbuf]
  push qword [rsi+rcx]
  mov byte [rsi+rcx],0
  call puts
  call flush
  pop rax
  mov rcx,[lpre]
  lea rsi,[lbuf]
  mov [rsi+rcx],al
  pop rax
  mov [lpos],rax                ; it is in the log once already
.t:
  cmp byte [ontrial],0
  je .r
  print `[the new version of fumeos, on trial until it reaches the model]\n`
  call log_sync                 ; so that a try which dies early still leaves its tracks
.r: ret

dev_init:                       ; at start: is there a computer to talk to?
  lea rsi,[p_dev]
  lea rdi,[devhdr]
  mov ecx,120
  call fread
  jc .r
  lea rsi,[devhdr]
  mov byte [rsi+rax],0
  call skipsp
  call parse_ip
  jc .bad
  mov [devip],eax
  call skipsp
  call atoi
  test rax,rax
  jz .bad
  cmp rax,65535
  ja .bad
  mov [devport],rax
  call skipsp
  lea rdi,[devkey]
  mov ecx,32
.k:
  call hex1
  jc .bad
  shl al,4
  mov dl,al
  call hex1
  jc .bad
  or al,dl
  stosb
  dec ecx
  jnz .k
  lea rsi,[p_devid]             ; the last build taken, so it is not taken again
  lea rdi,[devid]
  mov ecx,32
  call fread
  mov byte [devon],1
  jmp log_carry
.bad:
  print `[\\fumeos\\dev is not "address port secret"; the dev link stays off]\n`
.r: ret

hex1:                           ; rsi -> al = one hex digit's value, rsi past it. CF if none
  lodsb
  or al,0x20
  sub al,'0'
  cmp al,10
  jb .ok
  sub al,'a'-'0'
  cmp al,6
  jae .no
  add al,10
.ok:
  clc
  ret
.no:
  stc
  ret

log_carry:                      ; the log of the start before joins what waits to be sent
  push rbx
  bs AllocatePool,2,PEND_MAX*2,@devbuf
  test rax,rax
  jnz .r
  lea rsi,[p_pend]
  mov rdi,[devbuf]
  mov ecx,PEND_MAX
  call fread
  jnc .p
  xor eax,eax
.p:
  mov rbx,rax
  lea rsi,[p_slog]
  mov rdi,[devbuf]
  add rdi,rbx
  mov ecx,PEND_MAX
  call fread
  jc .free                      ; none
  add rbx,rax
  mov rdi,[devbuf]
  cmp rbx,PEND_MAX
  jbe .w
  lea rdx,[rbx-PEND_MAX]        ; too much: the newest part
  add rdi,rdx
  mov ebx,PEND_MAX
.w:
  lea rsi,[p_pend]
  mov rcx,rbx
  call fwrite
  jc .free
  lea rsi,[p_slog]
  call fdelete
.free:
  bs FreePool,[devbuf]
  mov qword [devbuf],0
.r:
  pop rbx
  ret

log_sync:                       ; the log so far onto the stick, in case what comes next kills us
  cmp byte [devon],0
  je .r
  call flush
  lea rsi,[p_slog]
  mov rcx,[lpos]
  sub rcx,[lsent]
  jz fdelete
  lea rdi,[lbuf]
  add rdi,[lsent]
  jmp fwrite
.r: ret

dev_timer:                      ; ask again now and then while the prompt waits
%ifndef ARM
  cmp byte [bcmon],0            ; our own Wi-Fi driver wants it too
  jne .want
%endif
  cmp byte [devon],0
  je .r
.want:
  cmp qword [devev],0
  jne .r
  bs CreateEvent,0x80000000,0,0,0,@devev
  test rax,rax
  jnz .no
  bs SetTimer,[devev],1,2500000 ; four times a second, to serve the Wi-Fi chip; dev_due counts
  ret
.no:
  mov qword [devev],0
.r: ret

cmd_dev:                        ; /dev [a.b.c.d[:port]]: talk to the dev link's computer now
  cmp byte [devon],0
  jne .on
  print `no dev link: \\fumeos\\dev is not on this stick (tools/devlink.py stick puts it there)\n`
  ret
.on:
  lea rsi,[inbuf+4]
  call skipsp
  cmp byte [rsi],0
  je .go
  call parse_ip
  jc .bad
  mov [devip],eax
  cmp byte [rsi],':'
  je .port
  cmp byte [rsi],' '
  jne .end
.port:
  inc rsi
  call skipsp
  call atoi
  test rax,rax
  jz .bad
  cmp rax,65535
  ja .bad
  mov [devport],rax
.end:
  call skipsp
  cmp byte [rsi],0
  jne .bad
  call dev_save
  print `[dev link: now `
  lea rsi,[devip]
  call putip
  print `:`
  mov rax,[devport]
  call putdec
  print `, kept in \\fumeos\\dev]\n`
.go:
  mov qword [devwait],0
  mov ecx,1
  jmp dev_sync
.bad:
  print `usage: /dev  or  /dev a.b.c.d  or  /dev a.b.c.d:port\n`
  ret

cmd_dump:                       ; /dump N: driver N of /wifi's list, as it sits in memory, to the dev link
  cmp byte [devon],0
  jne .on
  print `no dev link: \\fumeos\\dev is not on this stick\n`
  ret
.on:
  push rbx
  push r12
  lea rsi,[inbuf+5]
  call skipsp
  cmp byte [rsi],'0'
  jb .use
  cmp byte [rsi],'9'
  ja .use
  call atoi
  mov rbx,rax
  call w_images
  cmp rbx,[wic]
  jae .none
  mov r12,rbx
  shl r12,5
  lea rax,[wimg]
  add r12,rax                   ; base, end, file GUID
  lea rdi,[dname]               ; drvN-GUIDDATA1.efi
  mov dword [rdi],'drv'
  add rdi,3
  mov rax,rbx
  call dev_save.dec
  mov al,'-'
  stosb
  mov ecx,3
.g:
  movzx eax,byte [r12+16+rcx]
  push rax
  shr eax,4
  call dev_save.hex
  pop rax
  and eax,15
  call dev_save.hex
  dec ecx
  jns .g
  mov dword [rdi],'.efi'
  mov byte [rdi+4],0
  mov rsi,[r12]
  mov rcx,[r12+8]
  sub rcx,rsi
  call dev_image
  jmp .r
.none:
  print `no driver with that number: /wifi lists them\n`
  jmp .r
.use:
  print `usage: /dump N, with N a driver number from /wifi\n`
.r:
  pop r12
  pop rbx
  ret

dev_image:                      ; rsi, rcx: a loaded driver, to the dev link as [dname]; says how it went. CF if not sent
  push rbx
  push r12
  mov rbx,rsi
  mov r12,rcx
  mov byte [nquiet],1
  mov dword [nqwait],10
  mov eax,[devip]
  mov rcx,[devport]
  call tcp_open
  jc .away
  mov [dlen],r12                ; a still copy: the driver runs and changes its data as we send
  bs AllocatePool,2,[dlen],@dcopy
  test rax,rax
  jnz .lost
  mov rsi,rbx
  mov rdi,[dcopy]
  mov rcx,r12
  rep movsb
  mov rsi,[dcopy]
  mov rcx,[dlen]
  call dev_file
  jc .fl
  bs FreePool,[dcopy]
  call tcp_close
  print `[dev link: sent `
  lea rsi,[dname]
  call puts
  print `, `
  mov rax,r12
  call putdec
  print ` bytes]\n`
  clc
  jmp .r
.fl:
  bs FreePool,[dcopy]
.lost:
  call tcp_close
.away:
  print `[dev link: could not send it]\n`
  stc
.r:
  mov byte [nquiet],0           ; the flags stay
  pop r12
  pop rbx
  ret

dev_file:                       ; rsi, rcx: a file named [dname] to the other computer. CF if not taken
  push rbx
  push r12
  mov rbx,rsi
  mov r12,rcx
  lea rdi,[devh]
  call sha256
  lea r8,[devkey]
  lea rsi,[devh]
  mov ecx,32
  lea rdi,[devhdr+8]
  call hmac
  lea rdi,[devhdr]
  mov dword [rdi],'FILE'
  mov [rdi+4],r12d
  lea rsi,[dname]
  add rdi,40
  mov ecx,32
  rep movsb
  lea rsi,[devhdr]
  mov ecx,72
  call tcp_send
  jc .r
  mov rsi,rbx
  mov rcx,r12
  pop r12
  pop rbx
  jmp dev_log.s0
.r:
  pop r12
  pop rbx
  ret

dev_save:                       ; \fumeos\dev again, with this address and port
  lea rdi,[devhdr]
  lea r8,[devip]
  xor ecx,ecx
.ip:
  movzx eax,byte [r8+rcx]
  call .dec
  mov al,'.'
  stosb
  inc ecx
  cmp ecx,4
  jb .ip
  mov byte [rdi-1],' '
  mov rax,[devport]
  call .dec
  mov al,' '
  stosb
  lea r8,[devkey]
  xor ecx,ecx
.k:
  movzx eax,byte [r8+rcx]
  push rax
  shr eax,4
  call .hex
  pop rax
  and eax,15
  call .hex
  inc ecx
  cmp ecx,32
  jb .k
  mov al,10
  stosb
  lea rsi,[p_dev]
  lea rcx,[devhdr]
  sub rdi,rcx
  xchg rcx,rdi
  jmp fwrite
.hex:
  add al,'0'
  cmp al,'9'
  jbe .h
  add al,'a'-'9'-1
.h:
  stosb
  ret
.dec:                           ; eax -> decimal at rdi. Keeps rcx
  push rcx
  push rdx
  xor ecx,ecx
.d1:
  xor edx,edx
  push rbx
  mov ebx,10
  div ebx
  pop rbx
  push rdx
  inc ecx
  test eax,eax
  jnz .d1
.d2:
  pop rax
  add al,'0'
  stosb
  dec ecx
  jnz .d2
  pop rdx
  pop rcx
  ret

dev_due:                        ; a quarter of a second at the prompt. CF if DEVPOLL seconds are not over yet
%ifndef ARM
  cmp byte [bcmon],0
  je .c
  call bcm_turn                 ; what the network sent does not wait in the chip
.c:
%endif
  inc dword [devtk]
  cmp dword [devtk],DEVPOLL*4
  ret

dev_poll:                       ; DEVPOLL seconds at an idle prompt
  mov dword [devtk],0
%ifndef ARM
  call nq_tick
%endif
  cmp qword [devwait],0
  je .go
  dec qword [devwait]
  ret
.go:
  xor ecx,ecx
  call dev_sync
  jnc .ok
%ifndef ARM
  cmp byte [bcmon],0            ; away, or is it our Wi-Fi?
  je .away
  cmp byte [blost],0            ; the connection just now tried to get it back, in vain
  jne .long
  call bcm_alive
  jnc .away
  call bcm_again
  pushf
  print `\n> `
  popf
  jnc .away
.long:                          ; no Wi-Fi to be had: each try takes the keyboard for a while
  cmp byte [devwatch],0
  jne .away
  mov qword [devwait],20
  ret
.away:
%endif
  cmp byte [devwatch],0
  jne .miss
  mov qword [devwait],4         ; the other computer is away: ask less often
  ret
.ok:
  mov byte [devmiss],0
  ret
.miss:                          ; it had us do something, and now it is out of reach
  inc byte [devmiss]
  cmp byte [devmiss],DEVLOST
  jb .r
  call fc_shut
  print `\n[dev link: lost since the line it sent; starting again]\n`
  call log_sync
  rt ResetSystem,0,0,0,0
.r: ret

dev_sync:                       ; ecx = 1 to say what happens: send the log, take a newer build
  cmp byte [devon],0            ; CF if the other computer could not be reached
  jne .on
  clc
  ret
.on:
  push rbx
  push r12
  push r13
  mov ebx,ecx
  mov [devloud],cl
  mov byte [nquiet],1
  mov dword [nqwait],3          ; at an idle prompt: soon, or not now
  test ecx,ecx
  jz .w
  mov dword [nqwait],10         ; at start: the network may have only just come up
.w:
  bs AllocatePool,2,UPD_ROOM,@devbuf
  test rax,rax
  jnz .nomem
  mov eax,[devip]
  mov rcx,[devport]
  call tcp_open
  jc .away
  lea rsi,[p_pend]              ; the logs of earlier starts
  mov rdi,[devbuf]
  mov ecx,UPD_ROOM
  call fread
  jc .cur
  mov rsi,[devbuf]
  mov rcx,rax
  call dev_log
  jc .lost
  lea rsi,[p_pend]
  call fdelete
.cur:
  call flush                    ; and this one's
  mov r12,[lpos]
  mov rcx,r12
  sub rcx,[lsent]
  jz .next
  lea rsi,[lbuf]
  add rsi,[lsent]
  call dev_log
  jc .lost
  mov [lsent],r12
  lea rsi,[p_slog]
  call fdelete
.next:
  mov rdi,[devbuf]              ; a line to type at the prompt? Signed with a number chosen now,
  mov ecx,4                     ; so an old one cannot be sent again
.nn:
  rdtsc
  shl rdx,32
  or rax,rdx
  xor rax,[lpos]
  stosq
  dec ecx
  jnz .nn
  lea rdi,[devhdr]
  mov dword [rdi],'LINE'
  mov rsi,[devbuf]
  add rdi,4
  mov ecx,32
  rep movsb
  lea rsi,[devhdr]
  mov ecx,36
  call tcp_send
  jc .lost
  mov ecx,4
  call rx_need
  jc .lost
  mov r12d,[rxb]
  mov ecx,4
  call rx_drop
  test r12,r12
  jz .nxt
  cmp r12,DEVCMD_MAX
  ja .lost
  mov ecx,32
  call rx_need
  jc .lost
  lea rsi,[rxb]
  lea rdi,[devmac]
  mov ecx,32
  rep movsb
  mov ecx,32
  call rx_drop
  mov rcx,r12
  call rx_need
  jc .lost
  lea rsi,[rxb]
  mov rdi,[devbuf]
  add rdi,32
  mov rcx,r12
  rep movsb
  mov rcx,r12
  call rx_drop
  mov rsi,[devbuf]              ; the number and the line, as signed
  lea rcx,[r12+32]
  lea rdi,[devh]
  call sha256
  lea r8,[devkey]
  lea rsi,[devh]
  mov ecx,32
  lea rdi,[devhdr]
  call hmac
  lea rsi,[devhdr]
  lea rdi,[devmac]
  xor eax,eax
  xor ecx,ecx
.cc:
  mov dl,[rsi+rcx]
  xor dl,[rdi+rcx]
  or al,dl
  inc ecx
  cmp ecx,32
  jb .cc
  test al,al
  jnz .cforged
  mov rsi,[devbuf]
  add rsi,32
  lea rdi,[devcmd]
  mov rcx,r12
  rep movsb
  mov byte [rdi],0
  mov byte [devcmdn],1
  jmp .nxt
.cforged:
  print `\n[dev link: refused a line not signed with this stick's secret]\n`
.nxt:
  lea rdi,[devhdr]
  mov dword [rdi],'NEXT'
  add rdi,4
  lea rsi,[devid]
  mov ecx,32
  rep movsb
%ifdef ARM
  mov dword [rdi],'A64 '
%else
  mov dword [rdi],'X64 '
%endif
  lea rsi,[devhdr]
  mov ecx,40
  call tcp_send
  jc .lost
  mov ecx,4
  call rx_need
  jc .lost
  mov r12d,[rxb]
  mov ecx,4
  call rx_drop
  test r12,r12
  jz .done                      ; nothing newer
  cmp r12,UPD_ROOM
  ja .lost
  mov ecx,32
  call rx_need
  jc .lost
  lea rsi,[rxb]
  lea rdi,[devmac]
  mov ecx,32
  rep movsb
  mov ecx,32
  call rx_drop
  mov r13,[devbuf]
.img:
  mov rcx,r13
  sub rcx,[devbuf]
  cmp rcx,r12
  jae .got
  cmp qword [rxn],0
  jne .take
  mov ecx,1
  call rx_need
  jc .lost
.take:
  mov rcx,r12
  add rcx,[devbuf]
  sub rcx,r13                   ; still to come
  cmp rcx,[rxn]
  jbe .t
  mov rcx,[rxn]
.t:
  push rcx
  lea rsi,[rxb]
  mov rdi,r13
  rep movsb
  mov r13,rdi
  pop rcx
  call rx_drop
  jmp .img
.got:
  call tcp_close
  mov rsi,[devbuf]
  mov rcx,r12
  lea rdi,[devh]
  call sha256
  lea r8,[devkey]
  lea rsi,[devh]
  mov ecx,32
  lea rdi,[devhdr]
  call hmac
  lea rsi,[devhdr]
  lea rdi,[devmac]
  xor eax,eax
  xor ecx,ecx
.cmp:
  mov dl,[rsi+rcx]
  xor dl,[rdi+rcx]
  or al,dl
  inc ecx
  cmp ecx,32
  jb .cmp
  test al,al
  jnz .forged
  mov rdi,[devbuf]
  mov rax,r12
  call upd_check
  jc .refused
  mov rdi,[devbuf]
  mov rcx,r12
  call upd_stage
  jc .nosave
  lea rsi,[devh]
  lea rdi,[devid]
  mov ecx,32
  rep movsb
  lea rsi,[p_devid]
  lea rdi,[devid]
  mov ecx,32
  call fwrite
  print `\n[dev link: a new build arrived]\n`
  bs FreePool,[devbuf]
  mov qword [devbuf],0
%ifndef ARM
  cmp byte [bcmon],0            ; our driver runs the Wi-Fi chip: the new build must find it at rest
  jne .again
%endif
  call upd_now                  ; started from here, Wi-Fi and all
.again:
  call fc_shut
  print `[starting again to try it]\n`
  call log_sync
  rt ResetSystem,0,0,0,0
.forged:
  print `\n[dev link: refused a build not signed with this stick's secret]\n`
  jmp .ok
.refused:
  print `\n[dev link: refused a build that is not a program for this machine]\n`
  jmp .ok
.nosave:
  print `\n[dev link: a new build arrived, but it could not be saved on the stick]\n`
  jmp .ok
.done:
  call tcp_close
  cmp byte [devloud],0
  je .ok
  print `[dev link: `
  lea rsi,[devip]
  call putip
  print ` has the log; no newer build]\n`
.ok:
  mov qword [devwait],0
  xor r13d,r13d
  jmp .out
.lost:
  call tcp_close
.away:
  cmp byte [devloud],0
  je .fail
  print `[dev link: `
  lea rsi,[devip]
  call putip
  print `:`
  mov rax,[devport]
  call putdec
  print ` does not answer]\n`
  jmp .fail
.nomem:
  mov qword [devbuf],0
.fail:
  mov r13d,1
.out:
  mov byte [nquiet],0
  cmp qword [devbuf],0
  je .nf
  bs FreePool,[devbuf]
  mov qword [devbuf],0
.nf:
  neg r13                       ; CF if it failed
  pop r13
  pop r12
  pop rbx
  ret

dev_log:                        ; rsi, rcx: one piece of log to the other computer. CF if not taken
  push rbx
  push r12
  mov rbx,rsi
  mov r12,rcx
  lea rdi,[devh]
  call sha256
  lea r8,[devkey]
  lea rsi,[devh]
  mov ecx,32
  lea rdi,[devhdr+8]
  call hmac
  lea rdi,[devhdr]
  mov dword [rdi],'LOG '
  mov [rdi+4],r12d
  lea rsi,[devhdr]
  mov ecx,40
  call tcp_send
  jc .r
  jmp .s
.s0:                            ; dev_file comes in here: rsi, rcx = data, after its own head
  push rbx
  push r12
  mov rbx,rsi
  mov r12,rcx
.s:
  mov rcx,r12
  test rcx,rcx
  jz .ack
  cmp rcx,0x4000
  jbe .s1
  mov ecx,0x4000
.s1:
  mov rsi,rbx
  add rbx,rcx
  sub r12,rcx
  call tcp_send
  jc .r
  jmp .s
.ack:
  mov ecx,1
  call rx_need
  jc .r
  cmp byte [rxb],'K'
  je .k
  cmp byte [devloud],0
  je .bad
  print `[dev link: the other computer does not take this stick's secret]\n`
  mov byte [devloud],0          ; said once
  jmp .bad
.k:
  mov ecx,1
  call rx_drop
  clc
  jmp .r
.bad:
  stc
.r:
  pop r12
  pop rbx
  ret

p_dev:   db '\fumeos\dev',0
p_devid: db '\fumeos\dev.id',0
p_slog:  db '\fumeos\log.txt',0
p_pend:  db '\fumeos\unsent.txt',0
