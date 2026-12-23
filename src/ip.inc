; ---- our own TCP/IP: ARP, IPv4, DHCP and one TCP connection, on the card's raw frames ----
; The firmware lends only the card (Simple Network): frames out, frames in, when we ask. All the
; rest is here, so nothing of the firmware's runs behind our back: no timers, no deferred work,
; nothing a program run can starve. Frames are read only while we wait for one, which is when
; anything here can happen anyway. One connection at a time, as the rest of fumeos uses it.
; Turned on with /net own (\fumeos\ownnet on the stick); the firmware's stack stays the fallback.
%define SnpStart 8
%define SnpInit 24
%define SnpFilters 48
%define SnpStatus 88
%define SnpTx 96
%define SnpRx 104
%define OpenProtocol 280
OWN_TXN equ 8                   ; frames the card may still be sending
OWN_BUF equ 2048
T_FIN equ 1
T_SYN equ 2
T_RST equ 4
T_PSH equ 8
T_ACK equ 16

own_ms:                         ; -> rax = milliseconds, from the time stamp counter
  rdtsc
  shl rdx,32
  or rax,rdx
  xor edx,edx
  mov rcx,[tsms]
  div rcx
  ret

own_open:                       ; the card fumeos talks through: one with a link, else the first. CF if none works
%ifndef ARM
  cmp byte [bcmon],0            ; our own Wi-Fi driver has the chip: that, not a card the firmware lends
  jne own_bcm_open
%endif
  mov byte [ownbcm],0
  push rbx
  push r12
  mov rax,[tschz]
  xor edx,edx
  mov ecx,1000
  div rcx
  mov [tsms],rax
  mov byte [ownup],0
  xor ebx,ebx
  xor r12d,r12d                 ; the choice so far: card 0
.pick:
  cmp rbx,[nh]
  jae .chosen
  mov rax,[hbuf]
  mov rsi,[rax+rbx*8]
  bs HandleProtocol,rsi,@g_snp,@snp
  test rax,rax
  jnz .pn
  mov rax,[snp]
  mov rax,[rax+120]
  cmp byte [rax+651],0          ; link unknown, or up: this one
  je .take
  cmp byte [rax+652],0
  je .pn
.take:
  mov r12,rbx
  jmp .chosen
.pn:
  inc rbx
  jmp .pick
.chosen:
  mov [owncard],r12
  mov rax,[hbuf]
  mov rbx,[rax+r12*8]
  ; exclusive: the firmware's own network stack lets go of the card, so it takes no frames of ours
  bs OpenProtocol,rbx,@g_snp,@osnp,[IMG],0,0x20
  mov rdx,ERR|20                ; already ours: /net again
  cmp rax,rdx
  jne .o2
  xor eax,eax
.o2:
  mov [d_own],rax
  test rax,rax
  jz .opened
  bs HandleProtocol,rbx,@g_snp,@osnp    ; shared, then: it may work all the same
  test rax,rax
  jnz .no
.opened:
  mov rax,[osnp]
  mov rax,[rax+120]
  cmp dword [rax],0             ; stopped
  jne .st
  proto SnpStart,[osnp]
.st:
  mov rax,[osnp]
  mov rax,[rax+120]
  cmp dword [rax],1             ; started, not initialised
  jne .in
  proto SnpInit,[osnp],0,0
.in:
  mov rax,[osnp]
  mov rax,[rax+120]
  cmp dword [rax],2
  jne .no
  proto SnpFilters,[osnp],5,0,0,0,0     ; frames to us, and broadcasts
  mov rax,[osnp]
  mov rax,[rax+120]
  mov ecx,[rax+552]
  mov [omac],ecx
  mov cx,[rax+556]
  mov [omac+4],cx
  lea rdi,[otxbusy]
  xor eax,eax
  mov ecx,OWN_TXN
  rep stosb
  mov dword [tst],0
  mov dword [arpok],0
  mov byte [ownup],1
  print `  our own TCP/IP on card `
  mov rax,[owncard]
  call putdec
  cmp qword [d_own],0
  je .ex
  print ` (shared with the firmware: `
  mov rax,[d_own]
  call putst
  print `)`
.ex:
  print `\n`
  clc
  jmp .r
.no:
  stc
.r:
  pop r12
  pop rbx
  ret

%ifndef ARM
own_bcm_open:                   ; frames go through our own Wi-Fi driver's rings (bcm.inc)
  mov rax,[tschz]
  xor edx,edx
  mov ecx,1000
  div rcx
  mov [tsms],rax
  mov eax,[bmac]
  mov [omac],eax
  mov ax,[bmac+4]
  mov [omac+4],ax
  lea rdi,[otxbusy]
  xor eax,eax
  mov ecx,OWN_TXN
  rep stosb
  mov dword [tst],0
  mov dword [arpok],0
  mov qword [owncard],0
  mov byte [ownbcm],1
  mov byte [ownup],1
  print `  our own TCP/IP, on our own Wi-Fi driver\n`
  clc
  ret
%endif

; ---- frames ----
tx_reap:                        ; take back the frames the card has finished sending
%ifndef ARM
  cmp byte [ownbcm],0
  jne bcm_txc
%endif
  push rbx
  mov ebx,OWN_TXN*2
.l:
  mov qword [txdone],0
  proto SnpStatus,[osnp],0,@txdone
  test rax,rax
  jnz .r
  mov rax,[txdone]
  test rax,rax
  jz .r
  lea rdx,[otx]
  sub rax,rdx
  shr rax,11
  cmp rax,OWN_TXN
  jae .n
  lea rdx,[otxbusy]
  mov byte [rdx+rax],0
.n:
  dec ebx
  jnz .l
.r:
  pop rbx
  ret

tx_get:                         ; -> rdi = an empty frame buffer, its first 64 bytes zero
  push rbx
  mov eax,[txi]
  inc eax
  and eax,OWN_TXN-1
  mov [txi],eax
  call own_ms
  add rax,50
  mov rbx,rax
.w:
  mov eax,[txi]
  lea rdx,[otxbusy]
  cmp byte [rdx+rax],0
  je .free
  call tx_reap
  call own_ms
  cmp rax,rbx                   ; the card kept it too long: use it all the same
  jb .w
.free:
  mov eax,[txi]
  shl eax,11
  lea rdi,[otx]
  add rdi,rax
  mov [txcur],rdi
  push rdi
  xor eax,eax
  mov ecx,8
  rep stosq
  pop rdi
  pop rbx
  ret

tx_send:                        ; rcx = length of the frame in [txcur]
  push rbx
  cmp rcx,60
  jae .l
  mov ecx,60                    ; the shortest Ethernet frame, zero padded
.l:
  mov [txlen],rcx
%ifndef ARM
  cmp byte [ownbcm],0
  je .snp
  call bcm_tx
  jmp .r
.snp:
%endif
  xor ebx,ebx
.again:
  proto SnpTx,[osnp],0,[txlen],[txcur],0,0,0
  test rax,rax
  jz .sent
  call tx_reap                  ; its queue is full: take back what it sent, and again
  inc ebx
  cmp ebx,200
  jb .again
  jmp .r
.sent:
  mov eax,[txi]
  lea rdx,[otxbusy]
  mov byte [rdx+rax],1
  call tx_reap
.r:
  pop rbx
  ret

csum:                           ; rsi, rcx bytes, rax = sum so far -> eax = the folded sum
.l:
  cmp rcx,2
  jb .odd
  movzx edx,word [rsi]
  add rax,rdx
  add rsi,2
  sub rcx,2
  jmp .l
.odd:
  test rcx,rcx
  jz .f
  movzx edx,byte [rsi]
  add rax,rdx
.f:
  mov rdx,rax
  shr rdx,16
  jz .r
  and eax,0xFFFF
  add rax,rdx
  jmp .f
.r: ret

eth_hdr:                        ; rdi = frame, rsi = destination card address, ax = type as sent -> rdi past it
  mov ecx,[rsi]
  mov [rdi],ecx
  mov cx,[rsi+4]
  mov [rdi+4],cx
  mov ecx,[omac]
  mov [rdi+6],ecx
  mov cx,[omac+4]
  mov [rdi+10],cx
  mov [rdi+12],ax
  add rdi,14
  ret

ip_hdr:                         ; rdi, ecx = total length, al = protocol, edx = to, r8d = from -> rdi past it
  mov byte [rdi],0x45
  mov byte [rdi+1],0
  xchg cl,ch
  mov [rdi+2],cx
  mov cx,[ipid]
  inc cx
  mov [ipid],cx
  xchg cl,ch
  mov [rdi+4],cx
  mov word [rdi+6],0x0040       ; do not fragment
  mov byte [rdi+8],64
  mov [rdi+9],al
  mov word [rdi+10],0
  mov [rdi+12],r8d
  mov [rdi+16],edx
  push rdi
  mov rsi,rdi
  mov ecx,20
  xor eax,eax
  call csum
  not eax
  pop rdi
  mov [rdi+10],ax
  add rdi,20
  ret

own_poll:                       ; every frame waiting -> rax = how many
%ifndef ARM
  cmp byte [ownbcm],0
  je .snp
  mov eax,[brxn]
  push rax
  push rax
  call bcm_poll
  pop rdx
  pop rdx
  mov eax,[brxn]
  sub eax,edx
  ret
.snp:
%endif
  push rbx
  xor ebx,ebx
.l:
  cmp ebx,64
  jae .r
  mov qword [olen],OWN_BUF
  proto SnpRx,[osnp],0,@olen,@opkt,0,0,0
  test rax,rax
  jnz .r
  inc ebx
  call own_frame
  jmp .l
.r:
  mov eax,ebx
  pop rbx
  ret

own_step:                       ; one moment of waiting: frames in, the clock drawn, Esc. CF: cancelled
  call svc_late
  jc own_ret
  call own_poll
  test eax,eax
  jnz .k
  bs Stall,100
%ifndef ARM
  call ui_tick
%endif
.k:
  call tick
  cmp byte [nquiet],0           ; the dev link asks while the prompt waits: keys are for it
  jne .ok
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jnz .ok
  cmp word [keystroke],23
  jne .ok
  stc
  ret
.ok:
  clc
own_ret:
  ret

own_frame:                      ; the frame in [opkt], [olen] bytes
  mov rcx,[olen]
  cmp rcx,42
  jb .r
  movzx eax,word [opkt+12]
  cmp eax,0x0608
  je own_arp
  cmp eax,0x0008
  jne .r
  lea rsi,[opkt+14]
  movzx eax,byte [rsi]
  mov edx,eax
  and edx,15
  shl edx,2                     ; its header's length
  and eax,0xF0
  cmp eax,0x40
  jne .r
  cmp edx,20
  jb .r
  movzx eax,word [rsi+6]
  test eax,0xFF3F               ; a fragment: not for us
  jnz .r
  movzx ecx,word [rsi+2]
  xchg cl,ch
  mov rax,[olen]
  sub rax,14
  cmp rcx,rax
  ja .r
  cmp rcx,rdx
  jb .r
  mov eax,[rsi+16]
  cmp dword [mysta],0
  je .mine                      ; no address yet: whatever comes
  cmp eax,[mysta]
  je .mine
  cmp eax,-1
  jne .r
.mine:
  lea rdi,[rsi+rdx]
  mov r8,rcx
  sub r8,rdx                    ; what follows the header
  movzx eax,byte [rsi+9]
  cmp eax,6
  je own_tcp_rx
  cmp eax,1
  je own_icmp
  cmp eax,17
  jne .r
  cmp r8,8
  jb .r
  cmp word [rdi+2],0x4400       ; to port 68: DHCP's answers
  jne .r
  add rdi,8
  sub r8,8
  jmp own_dhcp_rx
.r: ret

; ---- ARP: card addresses for IPv4 ones ----
own_arp:                        ; [opkt]
  lea rsi,[opkt+14]
  cmp dword [rsi],0x00080100    ; Ethernet, IPv4
  jne .r
  mov eax,[rsi+14]              ; whoever sent it, if we asked for them
  cmp eax,[arpip]
  jne .req
  mov ecx,[rsi+8]
  mov [arpmac],ecx
  mov cx,[rsi+12]
  mov [arpmac+4],cx
  mov dword [arpok],1
.req:
  cmp word [rsi+6],0x0100       ; asked for us: answer
  jne .r
  mov eax,[mysta]
  test eax,eax
  jnz .us
  mov eax,[dhyi]                ; offered one by DHCP: a server may ask before it answers again
  test eax,eax
  jz .r
.us:
  cmp eax,[rsi+24]
  jne .r
  mov [arpme],eax
  call tx_get
  lea rsi,[opkt+14+8]
  mov ax,0x0608
  call eth_hdr
  mov dword [rdi],0x00080100
  mov dword [rdi+4],0x02000406  ; a reply
  mov eax,[omac]
  mov [rdi+8],eax
  mov ax,[omac+4]
  mov [rdi+12],ax
  mov eax,[arpme]
  mov [rdi+14],eax
  lea rsi,[opkt+14]
  mov eax,[rsi+8]
  mov [rdi+18],eax
  mov ax,[rsi+12]
  mov [rdi+22],ax
  mov eax,[rsi+14]
  mov [rdi+24],eax
  mov ecx,42
  call tx_send
.r: ret

own_resolve:                    ; eax = an IPv4 address -> [nhmac] = where its frames go. CF: no answer
  push rbx
  push r12
  mov edx,eax                   ; off our network: through the router
  xor edx,[mysta]
  and edx,[mymask]
  jz .on
  cmp dword [mygw],0
  je .on
  mov eax,[mygw]
.on:
  cmp eax,-1
  jne .ask
  mov dword [nhmac],-1
  mov word [nhmac+4],-1
  jmp .ok
.ask:
  cmp eax,[arpip]               ; asked before, and answered
  jne .new
  cmp dword [arpok],0
  jne .have
.new:
  mov [arpip],eax
  mov dword [arpok],0
  xor r12d,r12d                 ; tries
.try:
  inc r12d
  cmp r12d,4
  ja .no
  call tx_get
  lea rsi,[bcast]
  mov ax,0x0608
  call eth_hdr
  mov dword [rdi],0x00080100
  mov dword [rdi+4],0x01000406  ; a request
  mov eax,[omac]
  mov [rdi+8],eax
  mov ax,[omac+4]
  mov [rdi+12],ax
  mov eax,[mysta]
  mov [rdi+14],eax
  mov eax,[arpip]
  mov [rdi+24],eax
  mov ecx,42
  call tx_send
  call own_ms
  lea rbx,[rax+500]
.w:
  cmp dword [arpok],0
  jne .have
  call own_step
  jc .no
  call own_ms
  cmp rax,rbx
  jb .w
  jmp .try
.have:
  mov eax,[arpmac]
  mov [nhmac],eax
  mov ax,[arpmac+4]
  mov [nhmac+4],ax
.ok:
  clc
  jmp .r
.no:
  stc
.r:
  pop r12
  pop rbx
  ret

; ---- DHCP: an address, the router and a name server ----
dh_send:                        ; al = 1 discover, 3 request
  push rbx
  mov ebx,eax
  call tx_get
  lea rsi,[bcast]
  mov ax,0x0008
  call eth_hdr
  push rdi
  mov ecx,20+8+300
  mov al,17
  mov edx,-1
  xor r8d,r8d
  call ip_hdr
  push rdi                      ; all of it empty: what an earlier frame left here would name a relay,
  mov ecx,8+300                 ; and the server would answer to that
  xor eax,eax
  cld
  rep stosb
  pop rdi
  mov dword [rdi],0x43004400    ; from port 68 to 67
  mov dword [rdi+4],0x00003401  ; 308 bytes, no checksum
  add rdi,8
  mov dword [rdi],0x00060101    ; a request, Ethernet, 6-byte addresses
  mov eax,[dhxid]
  mov [rdi+4],eax
  mov word [rdi+10],0x0080      ; answer by broadcast: we have no address to answer to
  mov eax,[omac]
  mov [rdi+28],eax
  mov ax,[omac+4]
  mov [rdi+32],ax
  mov dword [rdi+236],0x63538263
  lea rsi,[rdi+240]
  mov byte [rsi],53
  mov byte [rsi+1],1
  mov [rsi+2],bl
  add rsi,3
  cmp bl,3
  jne .pl
  mov byte [rsi],50             ; the address offered
  mov byte [rsi+1],4
  mov eax,[dhyi]
  mov [rsi+2],eax
  mov byte [rsi+6],54           ; from this server
  mov byte [rsi+7],4
  mov eax,[dhsrv]
  mov [rsi+8],eax
  add rsi,12
.pl:
  mov byte [rsi],55             ; parameters: mask, router, name server
  mov byte [rsi+1],3
  mov byte [rsi+2],1
  mov byte [rsi+3],3
  mov byte [rsi+4],6
  mov byte [rsi+5],255
  pop rdi
  mov ecx,14+20+8+300
  call tx_send
  pop rbx
  ret

own_dhcp_rx:                    ; rdi = the message, r8 = its length
  cmp r8,240
  jb .r
  cmp byte [rdi],2              ; an answer
  jne .r
  mov eax,[rdi+4]
  cmp eax,[dhxid]
  jne .r
  cmp dword [rdi+236],0x63538263
  jne .r
  lea rsi,[rdi+240]             ; which server: the first to offer is the one we deal with, as two
  lea rdx,[rdi+r8]              ; may answer on the same network (a router and a mesh)
.s:
  lea rax,[rsi+2]
  cmp rax,rdx
  ja .sd
  movzx eax,byte [rsi]
  cmp eax,255
  je .sd
  test eax,eax
  jnz .so
  inc rsi
  jmp .s
.so:
  movzx ecx,byte [rsi+1]
  cmp eax,54
  jne .sn
  cmp ecx,4
  jb .sn
  mov eax,[rsi+2]
  cmp dword [dhsrv],0
  je .sd
  cmp eax,[dhsrv]
  jne .r                        ; the other server: not ours
  jmp .sd
.sn:
  lea rsi,[rsi+rcx+2]
  jmp .s
.sd:
  mov eax,[rdi+16]              ; the address for us
  mov [dhyi],eax
  lea rsi,[rdi+240]
  lea rdx,[rdi+r8]
  xor r9d,r9d                   ; its kind
.o:
  lea rax,[rsi+2]
  cmp rax,rdx
  ja .done
  movzx eax,byte [rsi]
  cmp eax,255
  je .done
  test eax,eax
  jnz .opt
  inc rsi
  jmp .o
.opt:
  movzx ecx,byte [rsi+1]
  lea r10,[rsi+2]
  add rsi,rcx
  add rsi,2
  cmp rsi,rdx
  ja .done
  cmp eax,53
  jne .o1
  movzx r9d,byte [r10]
  jmp .o
.o1:
  cmp ecx,4
  jb .o
  mov ecx,[r10]
  cmp eax,54
  jne .o2
  cmp dword [dhsrv],0
  jne .o
  mov [dhsrv],ecx
  jmp .o
.o2:
  cmp eax,1
  jne .o3
  mov [dhmask],ecx
  jmp .o
.o3:
  cmp eax,3
  jne .o4
  mov [dhgw],ecx
  jmp .o
.o4:
  cmp eax,6
  jne .o
  mov [dhdns],ecx
  jmp .o
.done:
  mov [dhgot],r9d
.r: ret

own_dhcp:                       ; ecx = seconds -> mysta, mymask, mygw, dnsip. CF if no answer
  push rbx
  push r12
  push r13
  push r14
  mov r14d,ecx
  rdtsc
  mov [dhxid],eax
  xor eax,eax
  mov [mysta],eax
  mov [dhgot],eax
  mov [dhsrv],eax
  mov [dhyi],eax
  mov [dhmask],eax
  mov [dhgw],eax
  mov [dhdns],eax
  mov r12d,1                    ; looking for an offer (1), asking for it (3)
  xor r13d,r13d                 ; seconds shown
  call own_ms
  mov rbx,rax                   ; when it started
  mov [dhnext],rax
.l:
  call own_ms
  cmp rax,[dhnext]
  jb .w
  add rax,2000
  mov [dhnext],rax
  mov eax,r12d
  call dh_send
.w:
  call own_step
  jc .no
  mov eax,[dhgot]
  test eax,eax
  jz .t
  mov dword [dhgot],0
  cmp eax,2
  jne .ack
  cmp r12d,1
  jne .t
  mov r12d,3                    ; an offer: ask for it, now
  call own_ms
  mov [dhnext],rax
  jmp .t
.ack:
  cmp eax,6                     ; refused: from the start, with any server
  jne .a5
  mov r12d,1
  mov dword [dhsrv],0
  mov dword [dhyi],0
  jmp .t
.a5:
  cmp eax,5
  jne .t
  cmp r12d,3
  jne .t
  mov eax,[dhyi]
  mov [mysta],eax
  mov eax,[dhmask]
  test eax,eax
  jnz .m
  mov eax,0x00FFFFFF
.m:
  mov [mymask],eax
  mov eax,[dhgw]
  mov [mygw],eax
  mov eax,[dhdns]
  mov [dnsip],eax
  clc
  jmp .r
.t:
  call own_ms                   ; once a second: how long it has been
  sub rax,rbx
  xor edx,edx
  mov ecx,1000
  div rcx
  cmp eax,r13d
  je .l
  mov r13d,eax
  cmp eax,r14d
  jae .no
  print `\r  waiting for an address (DHCP): `
  mov eax,r13d
  call putdec
  print ` s `
  call flush
  jmp .l
.no:
  mov dword [mysta],0
  stc
.r:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

; ---- TCP: one connection ----
own_win:                        ; -> eax = the window to offer: what rxb has room for
  mov eax,RX_SIZE
  sub rax,[rxn]
  ret

own_seg:                        ; r8d = flags, edx = sequence number, rsi = data, ecx = its length
  push rbx
  push r12
  push r13
  push r14
  mov ebx,r8d
  mov r12,rsi
  mov r13d,ecx
  mov r14d,edx
  call tx_get
  lea rsi,[nhmac]
  mov ax,0x0008
  call eth_hdr
  mov ecx,20
  test bl,T_SYN
  jz .h
  mov ecx,24                    ; with the largest segment we take
.h:
  mov [segh],ecx
  add ecx,r13d
  mov [seglen],ecx
  add ecx,20
  mov al,6
  mov edx,[trip]
  mov r8d,[mysta]
  call ip_hdr
  mov ax,[tlport]
  mov [rdi],ax
  mov ax,[trport]
  mov [rdi+2],ax
  mov eax,r14d
  bswap eax
  mov [rdi+4],eax
  xor eax,eax
  test bl,T_ACK
  jz .na
  mov eax,[rnx]
  bswap eax
.na:
  mov [rdi+8],eax
  mov eax,[segh]
  shl eax,2
  mov [rdi+12],al
  mov [rdi+13],bl
  call own_win
  mov [lastadv],eax
  xchg al,ah
  mov [rdi+14],ax
  mov dword [rdi+16],0
  cmp dword [segh],24
  jne .d
  mov dword [rdi+20],0xB4050402 ; 1460
.d:
  push rdi
  mov eax,[segh]
  add rdi,rax
  mov rsi,r12
  mov ecx,r13d
  rep movsb
  pop rdi
  movzx eax,word [mysta]        ; the checksum covers who it is from and to as well
  movzx edx,word [mysta+2]
  add eax,edx
  movzx edx,word [trip]
  add eax,edx
  movzx edx,word [trip+2]
  add eax,edx
  add eax,0x0600
  mov edx,[seglen]
  xchg dl,dh
  and edx,0xFFFF
  add eax,edx
  push rdi
  mov rsi,rdi
  mov ecx,[seglen]
  call csum
  not eax
  pop rdi
  mov [rdi+16],ax
  mov ecx,[seglen]
  add ecx,34
  call tx_send
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

own_mss:                        ; rdi = segment, rcx = its header's length -> [rmss]
  lea rsi,[rdi+20]
  lea rdx,[rdi+rcx]
.l:
  cmp rsi,rdx
  jae .r
  movzx eax,byte [rsi]
  test eax,eax
  jz .r
  cmp eax,1
  jne .o
  inc rsi
  jmp .l
.o:
  cmp eax,2
  jne .skip
  movzx eax,word [rsi+2]
  xchg al,ah
  cmp eax,1460
  jbe .set
  mov eax,1460
.set:
  cmp eax,64
  jb .r
  mov [rmss],eax
  ret
.skip:
  movzx eax,byte [rsi+1]
  cmp eax,2
  jb .r
  add rsi,rax
  jmp .l
.r: ret

own_tcp_ok:                     ; rsi = IPv4 header, rdi = segment, r8 = its length: CF if its checksum is
  push rsi                      ; wrong. Preserves those three
  push rdi
  push r8
  movzx eax,word [rsi+12]
  movzx edx,word [rsi+14]
  add eax,edx
  movzx edx,word [rsi+16]
  add eax,edx
  movzx edx,word [rsi+18]
  add eax,edx
  add eax,0x0600
  mov edx,r8d
  xchg dl,dh
  and edx,0xFFFF
  add eax,edx
  mov rsi,rdi
  mov ecx,r8d
  call csum
  pop r8
  pop rdi
  pop rsi
  cmp ax,0xFFFF
  je .ok
  stc
  ret
.ok:
  clc
  ret

own_tcp_rx:                     ; rsi = IPv4 header, rdi = segment, r8 = its length
  cmp dword [tst],0
  je .r
  cmp r8,20
  jb .r
  mov eax,[rsi+12]
  cmp eax,[trip]
  jne .r
  mov ax,[rdi]
  cmp ax,[trport]
  jne .r
  mov ax,[rdi+2]
  cmp ax,[tlport]
  jne .r
%ifdef BADSEG                   ; tests: every BADSEGth one arrives damaged
  inc dword [tcpn]
  mov eax,[tcpn]
  xor edx,edx
  mov ecx,BADSEG
  div ecx
  test edx,edx
  jnz .whole
  xor byte [rdi+r8-1],0x10
.whole:
%endif
  call own_tcp_ok
  jc .bad
  movzx ecx,byte [rdi+12]
  shr ecx,4
  shl ecx,2
  cmp ecx,20
  jb .r
  cmp rcx,r8
  ja .r
  mov r9,r8
  sub r9,rcx                    ; data
  lea r10,[rdi+rcx]
  movzx r11d,byte [rdi+13]
  mov eax,[rdi+4]
  bswap eax
  mov [sgseq],eax
  mov eax,[rdi+8]
  bswap eax
  mov [sgack],eax
  movzx eax,word [rdi+14]
  xchg al,ah
  mov [sgwin],eax
  test r11d,T_RST
  jz .nr
  mov dword [trst],1
  ret
.nr:
  cmp dword [tst],1
  jne .est
  mov eax,r11d                  ; waiting for SYN+ACK of our SYN
  and eax,T_SYN+T_ACK
  cmp eax,T_SYN+T_ACK
  jne .r
  mov eax,[sgack]
  cmp eax,[snx]
  jne .r
  mov [sun],eax
  mov eax,[sgseq]
  inc eax
  mov [rnx],eax
  mov eax,[sgwin]
  mov [swnd],eax
  mov dword [rmss],536
  call own_mss
  mov dword [tst],2
  mov r8d,T_ACK
  mov edx,[snx]
  xor ecx,ecx
  jmp own_seg
.est:
  test r11d,T_ACK
  jz .data
  mov eax,[sgack]
  mov edx,eax
  sub edx,[sun]
  test edx,edx
  jle .win                      ; nothing new
  mov ecx,[snx]
  sub ecx,eax
  js .win                       ; more than we sent
  mov [sun],eax
  mov dword [tprog],1
.win:
  mov eax,[sgwin]
  mov [swnd],eax
.data:
  test r9,r9
  jz .fin
  mov eax,[sgseq]
  cmp eax,[rnx]
  jne .ack                      ; not the next bytes: say again what we have
  mov ecx,RX_SIZE
  sub rcx,[rxn]
  mov rdx,r9
  cmp rdx,rcx
  jbe .take
  mov rdx,rcx
.take:
  lea rdi,[rxb]
  add rdi,[rxn]
  mov rsi,r10
  mov rcx,rdx
  rep movsb
  add [rxn],rdx
  add [rnx],edx
  cmp rdx,r9
  jne .ack                      ; no room for all of it: the rest comes again
.fin:
  test r11d,T_FIN
  jz .quiet
  mov eax,[sgseq]
  add eax,r9d
  cmp eax,[rnx]
  jne .ack
  inc dword [rnx]
  mov dword [tfin],1
  jmp .ack
.quiet:
  test r9,r9
  jz .r
.ack:
  mov r8d,T_ACK
  mov edx,[snx]
  xor ecx,ecx
  jmp own_seg
.bad:                           ; damaged on its way: as if it never came, so it comes again
  inc dword [tcpbad]
.r: ret

own_tcp_open:                   ; eax = IPv4 address, ecx = port. CF on failure
  push rbx
  push r12
  mov [trip],eax
  mov [tcfg+2+16],cx            ; for ndiag
  xchg cl,ch
  mov [trport],cx
  mov ax,[lport]
  inc ax
  or ax,0xC000
  mov [lport],ax
  xchg al,ah
  mov [tlport],ax
  xor eax,eax
  mov [rxn],rax
  mov [child],rax
  mov [trst],eax
  mov [tfin],eax
  mov [tprog],eax
  mov [tst],eax
  mov qword [tcpwhy],0
  nstep 'its router or host'
  mov eax,[trip]
  call own_resolve
  jc .fail
  nstep 'connect'
  rdtsc
  mov [sun],eax
  inc eax
  mov [snx],eax
  mov dword [tst],1
  mov ecx,20
  cmp byte [nquiet],0
  je .cw
  mov ecx,[nqwait]              ; a computer on this network answers soon, or is away
.cw:
  mov eax,ecx                   ; seconds to milliseconds: 1024 - 16 - 8
  shl eax,10
  mov edx,ecx
  shl edx,4
  sub eax,edx
  shl ecx,3
  sub eax,ecx
  mov ecx,eax
  call own_ms
  add rax,rcx
  mov r12,rax                   ; when to give up
  mov ebx,500                   ; the first wait for an answer
.syn:
  mov r8d,T_SYN
  mov edx,[sun]
  xor ecx,ecx
  call own_seg
  call own_ms
  add rax,rbx
  mov [tdead],rax
  add ebx,ebx
.w:
  cmp dword [tst],2
  je .ok
  cmp dword [trst],0
  jne .refused
  call own_step
  jc .cancel
  call own_ms
  cmp rax,r12
  jae .fail
  cmp rax,[tdead]
  jb .w
  jmp .syn
.ok:
  pop r12
  pop rbx
  clc
  ret
.refused:
  mov rax,ERR|106               ; as the firmware says it: connection refused
  mov [tcpwhy],rax
.fail:
  mov dword [tst],0
  mov rax,[tcpwhy]
  call ndiag
  pop r12
  pop rbx
  nsoft 'could not connect'
.cancel:
  mov dword [tst],0
  pop r12
  pop rbx
  nfail 'cancelled'

own_tcp_send:                   ; rsi, rcx: sent, and every byte acknowledged. CF on failure
  push rbx
  push r12
  push r13
  push r14
  push r15
  mov r12,rsi
  mov r13,rcx
  mov r14d,[snx]                ; where this starts
  cmp dword [tst],2
  jne .lost
  mov ebx,1000                  ; how long to wait for an acknowledgement
  xor r15d,r15d                 ; tries without one
  call own_ms
  add rax,rbx
  mov [tdead],rax
.l:
  cmp dword [trst],0
  jne .lost
  mov eax,[sun]
  sub eax,r14d
  cmp rax,r13
  jae .done
.fill:                          ; out with as much as its window takes
  mov eax,[snx]
  sub eax,r14d
  mov rsi,rax                   ; sent so far
  cmp rsi,r13
  jae .wait
  mov eax,[snx]
  sub eax,[sun]
  mov ecx,[swnd]
  cmp ecx,16384
  jbe .w1
  mov ecx,16384
.w1:
  sub ecx,eax
  jbe .wait
  mov eax,[rmss]
  cmp ecx,eax
  jbe .w2
  mov ecx,eax
.w2:
  mov rax,r13
  sub rax,rsi
  cmp rcx,rax
  jbe .w3
  mov ecx,eax
.w3:
  add rsi,r12
  mov edx,[snx]
  mov r8d,T_PSH+T_ACK
  push rcx
  call own_seg
  pop rcx
  add [snx],ecx
  jmp .fill
.wait:
  call own_step
  jc .cancel
  cmp dword [tprog],0
  je .t
  mov dword [tprog],0           ; acknowledged: the waits start over
  mov ebx,1000
  xor r15d,r15d
  call own_ms
  add rax,rbx
  mov [tdead],rax
.t:
  call own_ms
  cmp rax,[tdead]
  jb .l
  inc r15d                      ; nothing acknowledged in time: again, from the first byte it lacks
  cmp r15d,8
  ja .lost
  mov eax,[sun]
  mov [snx],eax
  cmp dword [swnd],0            ; its window was shut: one byte, to hear when it opens
  jne .tt
  mov dword [swnd],1
.tt:
  add ebx,ebx
  cmp ebx,30000
  jbe .t2
  mov ebx,30000
.t2:
  call own_ms
  add rax,rbx
  mov [tdead],rax
  jmp .l
.done:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  clc
  ret
.lost:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  jmp tcp_lost
.cancel:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  nfail 'cancelled'

own_rx_need:                    ; have at least rcx bytes in rxb
  push rbx
  push r12
  mov rbx,rcx
  call own_ms
  add rax,[rxwait]
  mov r12,rax
.l:
  cmp [rxn],rbx
  jae .ok
  cmp dword [trst],0
  jne .lost
  cmp dword [tfin],0
  jne .lost
  cmp dword [tst],2
  jne .lost
  call own_win                  ; room made since we last said: say so
  mov ecx,[lastadv]
  add ecx,2920
  cmp eax,ecx
  jbe .nw
  mov r8d,T_ACK
  mov edx,[snx]
  xor ecx,ecx
  call own_seg
.nw:
  call own_step
  jc .cancel
  call own_ms
  cmp rax,r12
  jb .l
  pop r12
  pop rbx
  mov byte [ntout],1
  nsoft 'timed out'
.ok:
  pop r12
  pop rbx
  clc
  ret
.lost:
  pop r12
  pop rbx
  jmp tcp_lost
.cancel:
  pop r12
  pop rbx
  nfail 'cancelled'

own_tcp_close:                  ; a FIN, and a moment for the answer
  push rbx
  cmp dword [tst],2
  jne .z
  cmp dword [trst],0
  jne .z
  mov r8d,T_FIN+T_ACK
  mov edx,[snx]
  xor ecx,ecx
  call own_seg
  inc dword [snx]
  call own_ms
  lea rbx,[rax+300]
.w:
  call own_poll
  mov eax,[sun]
  cmp eax,[snx]
  jne .t
  cmp dword [tfin],0
  jne .z
.t:
  call own_ms
  cmp rax,rbx
  jb .w
.z:
  mov dword [tst],0
  pop rbx
  ret

cmd_netset:                     ; /net own, /net firmware: whose TCP/IP
  cmp dword [inbuf+5],'own'
  je .own
  cmp dword [inbuf+5],'firm'
  je .fw
  print `[/net own: fumeos's own TCP/IP; /net firmware: the firmware's. /net alone sets the network up again]\n`
  stc
  ret
.own:
  lea rsi,[p_own]
  lea rdi,[onstr]
  mov ecx,3
  call fwrite
  print `[fumeos's own TCP/IP from now on: setting the network up again]\n`
  clc
  ret
.fw:
  lea rsi,[p_own]
  call fdelete
  print `[the firmware's TCP/IP from now on: setting the network up again]\n`
  clc
  ret
p_own: db '\fumeos\ownnet',0
onstr: db 'on',10

bcast: db 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0,0
