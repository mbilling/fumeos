; ---- how good the Wi-Fi is, over time: measured in the background, a summary kept every ten minutes ----
; At an idle prompt, every 15 seconds: signal and noise at the chip, a question to the router (how long its
; answer took, or that none came), and the longest time nobody served the chip. While a program waits for a
; key: the signal only. Every two minutes a short scan on the channels where this network was heard, once an
; hour on all of them: so each access point has figures of its own. Rows go to the log, and from there over
; the dev link, and to \fumeos\netq.csv on the stick; over 256 KB that becomes netq-old.csv.
%ifndef ARM
%ifndef NQWIN
  %define NQWIN 600000          ; ms a summary covers
%endif
%ifndef NQFULL
  %define NQFULL 0x40000        ; bytes in the file before it moves aside
%endif
NQ_EACH equ 14000               ; ms between samples while a program waits
NQ_N    equ 64                  ; samples kept of one thing
NQ_APS  equ 16
NQA_CH  equ 6                   ; an access point: address, channel, samples, how many of them while joined
NQA_N   equ 8
NQA_J   equ 12
NQA_V   equ 16
NQA_SZ  equ NQA_V+NQ_N*4
NQ_PEND equ 8192

nq_now:                         ; -> rax = time stamp counter
  rdtsc
  shl rdx,32
  or rax,rdx
  ret

nq_since:                       ; rcx = a time -> eax = ms since then
  call nq_now
  sub rax,rcx
  jmp bcm_ms

nq_ready:                       ; CF if there is nothing to measure now
%ifdef NQTEST
  clc
  ret
%else
  cmp byte [bcmon],0
  je .no
  cmp byte [blost],0
  jne .no
  cmp qword [bdma],0
  je .no
  clc
  ret
.no:
  stc
  ret
%endif

nq_on:                          ; what is printed from here goes to the log and the file, not to the screen
  call flush
  mov al,[muted]
  mov [nqmut],al
  mov byte [muted],1
  mov byte [nqtap],1
  ret
nq_quiet:                       ; to the log only
  call flush
  mov al,[muted]
  mov [nqmut],al
  mov byte [muted],1
  ret
nq_off:
  call flush
  mov byte [nqtap],0
  mov al,[nqmut]
  mov [muted],al
  ret

nq_put:                         ; al = a character for the file. Preserves all
  push rcx
  push rdx
  mov ecx,[nqpn]
  cmp ecx,NQ_PEND
  jae .r
  lea rdx,[nqpend]
  mov [rdx+rcx],al
  inc dword [nqpn]
.r:
  pop rdx
  pop rcx
  ret

nq_add:                         ; eax = a sample, rdi = its count, the samples behind it
  mov ecx,[rdi]
  cmp ecx,NQ_N
  jae .r
  mov [rdi+rcx*4+4],eax
  inc dword [rdi]
.r: ret

nq_tick:                        ; an idle prompt, every 15 seconds
  call nq_ready
  jnc .on
  ret
.on:
  push rbx
  push r12
  call nq_now
  mov rbx,rax
  cmp qword [nqbeg],0
  jne .began
  mov [nqbeg],rax
.began:
  call nq_air
  call nq_router
  mov eax,[nqgap]
  mov dword [nqgap],0
  lea rdi,[nqgaps]
  call nq_add
  mov rcx,rbx                   ; what this cost: us
  call nq_now
  sub rax,rcx
  call nq_us
  lea rdi,[nqcost]
  call nq_add
  mov rcx,[nqbeg]
  call nq_since
  cmp eax,NQWIN
  jb .scan
  call nq_close
  jmp .r
.scan:
  inc dword [nqtk]
%ifndef NQTEST
  test dword [nqtk],7
  jnz .r
%endif
  call nq_scan
.r:
  pop r12
  pop rbx
  ret

nq_app:                         ; while a program waits for a key: the signal, now and then
  call nq_ready
  jc .r
  mov rcx,[nqlast]
  call nq_since
  cmp eax,NQ_EACH
  jb .r
  cmp qword [nqbeg],0
  jne nq_air
  call nq_now
  mov [nqbeg],rax
  jmp nq_air
.r: ret

nq_us:                          ; rax = ticks, less than some minutes -> eax = us
  mov ecx,1000000
  mul rcx
  mov rcx,[tschz]
  test rcx,rcx
  jz .no
  cmp rdx,rcx
  jae .no
  div rcx
  ret
.no:
  xor eax,eax
  ret

nq_ask:                         ; ecx = command: its answer in [bans], 12 bytes at most. CF if none
  xor eax,eax
  mov [bans],rax
  mov [bans+8],eax
  lea rsi,[bans]
  mov edx,12
  call bcm_iocset
  jc .r
  cmp eax,1                     ; 0 is done
  cmc
.r: ret

nq_air:                         ; access point, channel, signal, noise
  push rbx
  push r12
  push r13
  call nq_quiet
  call nq_now
  mov [nqlast],rax
%ifdef NQTEST
  mov ebx,0x33221100            ; made up: -50, -51, -52 ... and another access point after three
  mov r12d,0x5544
  mov r13d,36
  inc dword [nqfake]
  cmp dword [nqfake],3
  jbe .f
  mov r12d,0x6644
  mov r13d,11
.f:
  mov eax,-50
  sub eax,[nqfake]
%else
  mov ecx,23
  lea rsi,[s_none]
  call bcm_ioctl
  jc .r
  test eax,eax
  jnz .r
  mov ebx,[bans]
  movzx r12d,word [bans+4]
  mov ecx,29
  call nq_ask
  jc .r
  movzx r13d,word [bans]
  mov ecx,127
  call nq_ask
  jc .r
  mov eax,[bans]
%endif
  mov ecx,1
  call nq_heard
  cmp ebx,[nqap]                ; another access point than before?
  jne .new
  cmp r12w,[nqap+4]
  je .same
.new:
  mov eax,[nqap]
  or ax,[nqap+4]
  mov [nqap],ebx
  mov [nqap+4],r12w
  mov [nqapch],r13w
  test eax,eax                  ; the first is no change
  jz .same
  inc dword [nqmoves]
  call nq_off
  call nq_on
  call nq_time
  print `;;moved to;`
  call nq_where
  print `;;;;;;\n`
.same:
  mov [nqapch],r13w
%ifndef NQTEST
  cmp byte [nqnono],0           ; this firmware does not tell the noise
  jne .r
  mov ecx,135
  call nq_ask
  mov eax,[bans]
  jc .nono
  test eax,eax
  js .noise
.nono:
  mov byte [nqnono],1
  jmp .r
.noise:
%else
  mov eax,-90
%endif
  lea rdi,[nqnoise]
  call nq_add
.r:
  call nq_off
  pop r13
  pop r12
  pop rbx
  ret

nq_heard:                       ; ebx, r12w = an access point, r13w = its channel, eax = dBm, ecx = 1 if joined
  push rcx
  push rax
  lea rdi,[nqaps]
  mov ecx,NQ_APS
.l:
  cmp ebx,[rdi]
  jne .n
  cmp r12w,[rdi+4]
  je .have
.n:
  mov eax,[rdi]
  or ax,[rdi+4]
  jz .free
  add rdi,NQA_SZ
  dec ecx
  jnz .l
  pop rax                       ; no room for more
  pop rcx
  ret
.free:
  mov [rdi],ebx
  mov [rdi+4],r12w
.have:
  mov [rdi+NQA_CH],r13w
  pop rax
  pop rcx
  mov edx,[rdi+NQA_N]
  cmp edx,NQ_N
  jae .r
  mov [rdi+rdx*4+NQA_V],eax
  inc dword [rdi+NQA_N]
  add [rdi+NQA_J],ecx
.r: ret

nq_router:                      ; how long the router takes to answer, if it does
%ifdef NQTEST
  inc dword [nqsent]
  mov eax,[nqsent]
  imul eax,eax,1000
  lea rdi,[nqrtt]
  jmp nq_add
%else
  mov eax,[mygw]
  test eax,eax
  jz .q
  mov [bgw],eax
  mov eax,[mysta]
  mov [bsta],eax
  mov dword [barplen],42
  push rbx
  call nq_quiet
  mov rax,[nquiet]
  push rax
  push rax
  mov byte [nquiet],1
  inc dword [nqsent]
  call nq_now
  mov rbx,rax
  mov dword [barpw],400         ; the prompt stands still meanwhile
  lea rsi,[nqrmac]              ; not [nhmac]: that is whoever the last connection went through
  mov eax,[rsi]
  or ax,[rsi+4]
  jnz .to
  lea rsi,[bcast]
.to:
  call bcm_arpq
  test eax,eax
  jz .lost
  call nq_now
  sub rax,rbx
  call nq_us
  lea rdi,[nqrtt]
  call nq_add
  jmp .r
.lost:
  inc dword [nqlost]
  mov dword [nqrmac],0          ; the next question goes to all
  mov word [nqrmac+4],0
.r:
  pop rax
  pop rax
  mov [nquiet],rax
  call nq_off
  pop rbx
.q: ret
%endif

nq_scan:                        ; look for this network's access points: on the channels known, or on all
%ifdef NQTEST                   ; made up: two of ours, and a neighbour's between them
  call nq_now
  mov [nqscat],rax
  mov byte [nqscing],1
  mov word [wjname],'N1'
  mov byte [wjname+2],0
  mov dword [bans+84+8],0xC0B0A000
  mov word [bans+84+12],0xE0D0
  mov dword [bans+84+18],2+('N1'<<8)
  mov word [bans+84+72],0xE02A
  mov word [bans+84+78],-60
  call .found
  mov byte [bans+84+20],'2'
  mov byte [bans+84+13],0xEE
  call .found
  mov byte [bans+84+20],'1'
  mov byte [bans+84+13],0xEF
  mov word [bans+84+72],0x100B
  mov word [bans+84+78],-70
  call .found
  push r12
  xor r12d,r12d
  lea rsi,[bans]
  call nq_scanev
  pop r12
  ret
.found:
  push r12
  mov r12d,8
  lea rsi,[bans]
  call nq_scanev
  pop r12
  ret
%else
  cmp byte [nqnoscan],0
  jne .r
  cmp dword [sndst],SS_UP       ; not while there may be sound
  je .r
  cmp dword [sndst],SS_REC
  je .r
  cmp byte [wjname],0
  je .r
  push rbx
  push r12
  lea rdi,[nqscb]
  mov ecx,NQSC_SZ
  xor eax,eax
  cld
  rep stosb
  lea rdi,[nqscb]
  mov dword [rdi],1             ; version, start, a number of ours
  mov word [rdi+4],1
  mov word [rdi+6],0x4651
  lea rsi,[wjname]              ; only this network
  xor ecx,ecx
.nm:
  mov al,[rsi+rcx]
  test al,al
  jz .nmd
  mov [rdi+rcx+12],al
  inc ecx
  cmp ecx,32
  jb .nm
.nmd:
  mov [rdi+8],ecx
  mov dword [rdi+44],-1         ; any address
  mov word [rdi+48],-1
  mov byte [rdi+50],2           ; any kind
  mov dword [rdi+52],-1         ; its own idea of how long
  mov dword [rdi+56],-1
  mov dword [rdi+60],-1
  mov dword [rdi+64],-1
  xor r12d,r12d                 ; channels
  mov eax,[nqscn]
  inc dword [nqscn]
  xor edx,edx
  mov ecx,30
  div ecx
  test edx,edx
  jz .send                      ; none given: all
  lea rsi,[nqaps]
  mov ebx,NQ_APS
.c:
  movzx eax,word [rsi+NQA_CH]
  test eax,eax
  jz .cd
  mov ecx,0x1000                ; 20 MHz wide
  cmp eax,14
  jbe .b
  mov ecx,0xD000                ; and in the 5 GHz band
.b:
  or eax,ecx
  xor ecx,ecx                   ; once each
.dup:
  cmp ecx,r12d
  jae .put
  cmp ax,[rdi+rcx*2+72]
  je .cn
  inc ecx
  jmp .dup
.put:
  mov [rdi+r12*2+72],ax
  inc r12d
.cn:
  add rsi,NQA_SZ
  dec ebx
  jnz .c
.cd:
  mov [rdi+68],r12d
.send:
  call nq_quiet
  call nq_now
  mov [nqscat],rax
  mov byte [nqscing],1
  lea rsi,[s_escan]
  lea rdx,[nqscb]
  lea r8d,[r12*2+72]
  call bcm_setvar
  jc .bad
  test eax,eax
  jz .ok
.bad:
  mov byte [nqscing],0
  mov byte [nqnoscan],1
  print `[Wi-Fi: this firmware does not take our scan; no more of them]\n`
.ok:
  call nq_off
  pop r12
  pop rbx
.r: ret
%endif

nq_scanev:                      ; rsi = an event of a scan, r12d = its status
  cmp byte [nqscing],0
  je .r
  cmp r12d,8                    ; one more found
  je .one
  mov byte [nqscing],0
  push rsi
  mov rcx,[nqscat]
  call nq_since
  pop rsi
  lea rdi,[nqscms]
  jmp nq_add
.one:
  push rbx
  push r12
  push r13
  add rsi,84                    ; behind the event and the head of the results: the access point
  movzx ecx,byte [rsi+18]       ; its network's name: ours?
  cmp ecx,32
  ja .x
  lea rdi,[wjname]
  xor edx,edx
.nm:
  cmp edx,ecx
  jae .nmd
  mov al,[rsi+rdx+19]
  cmp al,[rdi+rdx]
  jne .x
  inc edx
  jmp .nm
.nmd:
  cmp byte [rdi+rdx],0
  jne .x
  mov ebx,[rsi+8]
  movzx r12d,word [rsi+12]
  movzx eax,word [rsi+72]
  call nq_chan
  mov r13d,eax
  movsx eax,word [rsi+78]
  test eax,eax
  jns .x
  xor ecx,ecx
  call nq_heard
.x:
  pop r13
  pop r12
  pop rbx
.r: ret

nq_chan:                        ; eax = channel as the chip writes it -> eax = the number of its first 20 MHz
  mov ecx,eax
  mov edx,eax
  movzx eax,al
  and edx,0x3800
  shr ecx,8
  and ecx,7
  cmp edx,0x1800
  je .w40
  cmp edx,0x2000
  je .w80
  ret
.w40:
  and ecx,1
  lea eax,[rax+rcx*4-2]
  ret
.w80:
  and ecx,3
  lea eax,[rax+rcx*4-6]
  ret

nq_drop:                        ; the network is gone: a row of its own
  inc dword [nqdrops]
  call nq_on
  call nq_time
  print `;;drop;`
  call nq_where
  print `;event `
  xor eax,eax                   ; 0: the chip said nothing, the router was silent
  cmp byte [blost],0
  je .e
  mov eax,[blostev]
.e:
  call putdec
  print `;reason `
  mov eax,[blostwy]
  call putdec
  print `;unserved ms `
  mov eax,[blostgap]
  call putdec
  print `;ms since scan `
  cmp qword [nqscat],0
  je .none
  mov rcx,[nqscat]
  call nq_since
  call putdec
.none:
  print `;;\n`
  jmp nq_off

nq_where:                       ; the access point; its channel
  lea rsi,[nqap]
  mov ecx,6
  call putmac
  print `;`
  movzx eax,word [nqapch]
  jmp putdec

nq_time:                        ; the machine's clock: 2026-12-23 14:50:00
  rt GetTime,@etime,0
  movzx eax,word [etime]
  call putdec
  mov al,'-'
  movzx ecx,byte [etime+2]
  call .two
  mov al,'-'
  movzx ecx,byte [etime+3]
  call .two
  mov al,' '
  movzx ecx,byte [etime+4]
  call .two
  mov al,':'
  movzx ecx,byte [etime+5]
  call .two
  mov al,':'
  movzx ecx,byte [etime+6]
.two:
  movzx eax,al
  call outc
  mov eax,ecx
  cmp eax,10
  jae putdec
  push rax
  mov eax,'0'
  call outc
  pop rax
  jmp putdec

nq_close:                       ; the ten minutes are over: their rows, then afresh
  call nq_on
  call nq_rows
  call nq_off
  call nq_save
nq_reset:
  call nq_now
  mov [nqbeg],rax
  xor eax,eax
  lea rdi,[nqwin]
  mov ecx,(nqwinend-nqwin)/4
  cld
  rep stosd
  lea rdi,[nqaps]
  mov ecx,NQ_APS
.a:
  mov qword [rdi+NQA_N],0
  add rdi,NQA_SZ
  dec ecx
  jnz .a
  ret

nq_row:                         ; the start of a row: when, and how many seconds it covers
  call nq_time
  mov al,';'
  movzx eax,al
  call outc
  mov rcx,[nqbeg]
  call nq_since
  xor edx,edx
  mov ecx,1000
  div ecx
  call putdec
  mov eax,';'
  jmp outc

nq_rows:                        ; everything about the time since [nqbeg]
  push rbx
  push r12
  lea rbx,[nqaps]
  mov r12d,NQ_APS
.a:
  cmp dword [rbx+NQA_N],0
  je .an
  call nq_row
  mov eax,[rbx+NQA_J]
  test eax,eax
  jz .hd
  print `signal, joined;`
  jmp .ap
.hd:
  print `signal, heard;`
.ap:
  mov rsi,rbx
  mov ecx,6
  call putmac
  print `;`
  movzx eax,word [rbx+NQA_CH]
  call putdec
  print `;`
  lea rsi,[rbx+NQA_V]
  mov ecx,[rbx+NQA_N]
  call nq_stats
.an:
  add rbx,NQA_SZ
  dec r12d
  jnz .a
  call nq_row
  print `noise;;;`
  lea rsi,[nqnoise]
  call .set
  call nq_row
  print `router us;;;`
  lea rsi,[nqrtt]
  call .set
  call nq_row
  print `chip unserved ms;;;`
  lea rsi,[nqgaps]
  call .set
  call nq_row
  print `scan ms;;;`
  lea rsi,[nqscms]
  call .set
  call nq_row
  print `cost us;;;`
  lea rsi,[nqcost]
  call .set
  call nq_row
  print `asked router `
  mov eax,[nqsent]
  call putdec
  print `, no answer `
  mov eax,[nqlost]
  call putdec
  print `, drops `
  mov eax,[nqdrops]
  call putdec
  print `, moves `
  mov eax,[nqmoves]
  call putdec
  print `;;;;;;;;\n`
  pop r12
  pop rbx
  ret
.set:
  mov ecx,[rsi]
  add rsi,4
nq_stats:                       ; rsi = numbers, ecx = how many -> n;min;max;mean;median;sd and the end of the row
  push rbx
  push r12
  mov r12,rsi
  mov ebx,ecx
  mov eax,ecx
  call putdec
  test ebx,ebx
  jnz .some
  print `;;;;;\n`
  jmp .r
.some:
  lea rdi,[nqsort]              ; sorted, by putting each in its place
  xor ecx,ecx
.i:
  mov eax,[r12+rcx*4]
  mov edx,ecx
.j:
  test edx,edx
  jz .in
  cmp eax,[rdi+rdx*4-4]
  jge .in
  mov esi,[rdi+rdx*4-4]
  mov [rdi+rdx*4],esi
  dec edx
  jmp .j
.in:
  mov [rdi+rdx*4],eax
  inc ecx
  cmp ecx,ebx
  jb .i
  mov eax,[nqsort]
  call .whole
  lea rdi,[nqsort]
  mov eax,[rdi+rbx*4-4]
  call .whole
  xor eax,eax                   ; the mean
  xor ecx,ecx
  lea rdi,[nqsort]
.s:
  movsxd rdx,dword [rdi+rcx*4]
  add rax,rdx
  inc ecx
  cmp ecx,ebx
  jb .s
  cvtsi2sd xmm0,rax
  cvtsi2sd xmm3,rbx
  divsd xmm0,xmm3
  xorps xmm2,xmm2               ; and how far they are from it
  xor ecx,ecx
.q:
  movsxd rdx,dword [rdi+rcx*4]
  cvtsi2sd xmm1,rdx
  subsd xmm1,xmm0
  mulsd xmm1,xmm1
  addsd xmm2,xmm1
  inc ecx
  cmp ecx,ebx
  jb .q
  divsd xmm2,xmm3
  sqrtsd xmm2,xmm2
  mov eax,10
  cvtsi2sd xmm3,rax
  mulsd xmm0,xmm3
  mulsd xmm2,xmm3
  cvtsd2si rax,xmm0
  cvtsd2si rdx,xmm2
  push rdx
  push rdx
  call .tenth
  mov eax,ebx                   ; the median: the middle one, or between the two there
  shr eax,1
  lea rdi,[nqsort]
  movsxd rdx,dword [rdi+rax*4]
  test ebx,1
  jnz .odd
  movsxd rcx,dword [rdi+rax*4-4]
  jmp .med
.odd:
  mov rcx,rdx
.med:
  lea rax,[rcx+rdx]
  imul rax,rax,5
  call .tenth
  pop rax
  pop rax
  call .tenth
  print `\n`
.r:
  pop r12
  pop rbx
  ret
.whole:                         ; ; and eax, which may be below 0
  push rax
  mov eax,';'
  call outc
  pop rax
  test eax,eax
  jns putdec
  push rax
  mov eax,'-'
  call outc
  pop rax
  neg eax
  jmp putdec
.tenth:                         ; ; and rax tenths
  push rax
  mov eax,';'
  call outc
  pop rax
  test rax,rax
  jns .t
  push rax
  mov eax,'-'
  call outc
  pop rax
  neg rax
.t:
  xor edx,edx
  mov ecx,10
  div rcx
  push rdx
  push rdx
  call putdec
  mov eax,'.'
  call outc
  pop rax
  pop rax
  jmp putdec

nq_save:                        ; the rows that wait, behind those on the stick. Not while there is sound
  cmp dword [nqpn],0
  je .q
  cmp dword [sndst],SS_UP
  je .q
  cmp dword [sndst],SS_REC
  je .q
  push rbx
  push r12
  call .open
  jc .r
  cmp qword [nqpos],NQFULL
  jb .fits
  proto FileClose,[fh]
  call .aside
  call .open
  jc .r
.fits:
  cmp qword [nqpos],0
  jne .rows
  mov qword [fsz],nq_headn
  proto FileWrite,[fh],@fsz,@nq_head
.rows:
  mov eax,[nqpn]
  mov r12,rax
  mov [fsz],rax
  proto FileWrite,[fh],@fsz,@nqpend
  mov rbx,rax
  proto FileClose,[fh]
  or rax,rbx
  jnz .r                        ; they wait for the next time
  cmp [fsz],r12
  jne .r
  mov dword [nqpn],0
.r:
  pop r12
  pop rbx
.q: ret
.open:                          ; at its end; made if it is not there
  lea rsi,[p_nq]
  mov rdx,ERR|3
  xor r8d,r8d
  call fopen
  jc .or
  or rbx,-1
  proto FileSetPos,[fh],rbx
  proto FileGetPos,[fh],@nqpos
  test rax,rax
  jz .or
  proto FileClose,[fh]
  stc
.or: ret
.aside:
  bs AllocatePool,2,NQFULL+0x10000,@nqbuf
  test rax,rax
  jnz .ar
  lea rsi,[p_nq]
  mov rdi,[nqbuf]
  mov ecx,NQFULL+0x10000
  call fread
  jc .af
  lea rsi,[p_nqo]
  mov rdi,[nqbuf]
  mov rcx,rax
  call fwrite
  jc .af
  lea rsi,[p_nq]
  call fdelete
.af:
  bs FreePool,[nqbuf]
.ar: ret

cmd_netq:                       ; /netq: the figures so far
  call nq_ready
  jc .no
  cmp qword [nqbeg],0
  je .soon
  lea rsi,[nq_head]
  call puts
  call nq_rows
  print `[a summary goes to \\fumeos\\netq.csv on the stick every ten minutes]\n`
  ret
.soon:
  print `[nothing measured yet: the first look is after 15 seconds at the prompt]\n`
  ret
.no:
  print `[the Wi-Fi is measured only while fumeos's own driver runs it: /bcm]\n`
  ret

s_escan: db 'escan',0
p_nq: db '\fumeos\netq.csv',0
p_nqo: db '\fumeos\netq-old.csv',0
nq_head: db 'time;seconds;what;access point;channel;n;min;max;mean;median;sd',10
nq_headn equ $-nq_head
  db 0
%endif
