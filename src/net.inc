; ---- networking: the firmware's TCP, our own DNS, TLS and HTTP on top ----
%macro nfail 1+                 ; return CF=1 with a reason
  call %%o
  db %1,0
%%o:
  pop qword [neterr]
  mov byte [ntrans],0
  stc
  ret
%endmacro
%macro nsoft 1+                 ; the same, for a failure that trying again may cure
  call %%o
  db %1,0
%%o:
  pop qword [neterr]
  mov byte [ntrans],1
  stc
  ret
%endmacro

find_tcp:                       ; handles offering TCP -> [nh],[hbuf], rax status
  bs LocateHandleBuffer,2,@g_tcpsb,0,@nh,@hbuf
  ret

net_init:                       ; CF on failure
  push rbx
  push r12
  push r13
  bs CreateEvent,0,0,0,0,@evc
  bs CreateEvent,0,0,0,0,@evio
  bs CreateEvent,0x80000000,0,0,0,@evt
  bs CreateEvent,0,0,0,0,@evd1      ; for the older DHCP switch
  bs CreateEvent,0,0,0,0,@evd2
  bs CreateEvent,0,0,0,0,@evd3      ; for our own DHCP
  rdtsc
  mov [lport],ax
  print `network:\n`
  lea rdi,[d_cfg2]              ; what each way in answered: nothing tried yet
  mov rax,-1
  mov ecx,D_COUNT
  rep stosq
  mov qword [ustatic],0
  call find_tcp
  test rax,rax
  jz .have
  ; fast boot may have skipped the NIC: bind every driver to everything, look again
  bs LocateHandleBuffer,0,0,0,@nh,@hbuf
  test rax,rax
  jnz .nonet
  xor ebx,ebx
.conn:
  mov rax,[hbuf]
  mov rsi,[rax+rbx*8]
  bs ConnectController,rsi,0,0,1
  inc rbx
  cmp rbx,[nh]
  jb .conn
  call find_tcp
  test rax,rax
  jz .have
.nonet:
  print `this firmware offers no TCP on any network card.\nEnable the UEFI network stack (often under PXE) in setup.\n`
  jmp .fail

.have:
  call net_cards                ; say what the firmware offers, one line per card
  mov r12d,300                  ; 30 s on the cards there are
  mov byte [nround],0
  mov qword [nsaved],0
  lea rsi,[p_net]               ; an address typed in on an earlier boot?
  lea rdi,[netline]
  mov ecx,63
  call fread
  jc .round
  lea rdi,[netline]
  mov byte [rdi+rax],0
  mov rsi,rdi
  call parse_net
  jc .round
  mov qword [nsaved],1
  mov r12d,50                   ; then DHCP gets 5 s, in case this is another network
  mov byte [nround],1
.round:
  mov dword [ntick],0
.poll:
  xor ebx,ebx
.nic:
  mov rax,[hbuf]
  mov r13,[rax+rbx*8]
%ifdef NOCFG2
  jmp .old
%endif
  bs HandleProtocol,r13,@g_ip4cfg,@ipcfg
  mov [d_cfg2],rax
  test rax,rax
  jnz .old
  mov qword [ipsz],1024
  proto IpGetData,[ipcfg],0,@ipsz,@ipinfo
  mov [d_cfg2get],rax
  test rax,rax
  jnz .kick
  cmp dword [ipinfo+104],0
  jne .up
.kick:
  cmp dword [ntick],0           ; first pass of a round: no address yet, so (re)start DHCP
  jne .cfgonly
  mov dword [policy],0
  proto IpSetData,[ipcfg],1,4,@policy
  mov dword [policy],1
  proto IpSetData,[ipcfg],1,4,@policy
  mov [d_cfg2set],rax
.cfgonly:
  cmp qword [d_cfg2get],0       ; the newer service answers: leave it to work
  je .next
.old:
  call net_default              ; older firmware (Apple's): the other ways in
  jnc .upd
.next:
  inc rbx
  cmp rbx,[nh]
  jb .nic
  bs Stall,100000
  inc dword [ntick]
  mov eax,[ntick]               ; once a second: how long it has been
  xor edx,edx
  mov ecx,10
  div ecx
  test edx,edx
  jnz .quiet
  push rax
  print `\r  waiting for an address (DHCP): `
  pop rax
  call putdec
  print ` s `
  call flush
.quiet:
  dec r12d
  jnz .poll
  print `\n`
  cmp byte [nround],0
  jne .gaveup
  mov byte [nround],1           ; wake every driver: an adapter the firmware skipped may answer
  print `  no address yet; starting every network driver and trying again\n`
  bs LocateHandleBuffer,0,0,0,@nh,@hbuf
  test rax,rax
  jnz .gaveup
  xor ebx,ebx
.wake:
  mov rax,[hbuf]
  mov rsi,[rax+rbx*8]
  bs ConnectController,rsi,0,0,1
  inc rbx
  cmp rbx,[nh]
  jb .wake
  call find_tcp
  test rax,rax
  jnz .gaveup
  call net_cards
  mov r12d,200                  ; 20 s more
  jmp .round
.gaveup:
  cmp qword [nsaved],0
  je .report
  print `  using the address saved in \\fumeos.net\n`
  jmp .manual
.report:
  print `  no address from DHCP on any card. Now:\n`
  call net_cards
  print `  Ip4Config2 `
  mov rax,[d_cfg2]
  call putst
  print ` read `
  mov rax,[d_cfg2get]
  call putst
  print ` set `
  mov rax,[d_cfg2set]
  call putst
  print `; Ip4Config `
  mov rax,[d_old]
  call putst
  print ` start `
  mov rax,[d_oldst]
  call putst
  print ` read `
  mov rax,[d_oldget]
  call putst
  print ` stop `
  mov rax,[d_oldstop]
  call putst
  print `\n  DHCP4 `
  mov rax,[d_dhsb]
  call putst
  print ` configure `
  mov rax,[d_dhcfg]
  call putst
  print ` start `
  mov rax,[d_dhst]
  call putst
  print ` state `
  mov rax,[d_dhstate]
  call putst
  print `; default address `
  mov rax,[d_tcp]
  call putst
  print `\n`
  print `  "link down" means no cable, or Wi-Fi the firmware has not joined.\n  A wired port is the surest way; on a Mac, Apple's Thunderbolt or USB Ethernet adapter.\n`
.ask:                           ; or the user names a free address on the network
  print `  Type an address for this machine as address/prefix gateway,\n  e.g. 192.168.1.155/24 192.168.1.1 (saved for next time), or just Enter: `
  lea rdi,[netline]
  mov ecx,63
  xor edx,edx
  call readline
  test rax,rax
  jz .fail
  mov rbx,rax
  lea rsi,[netline]
  call parse_net
  jnc .save
  print `  could not read that\n`
  jmp .ask
.save:
  lea rsi,[p_net]
  lea rdi,[netline]
  mov rcx,rbx
  call fwrite
.manual:
  mov qword [ustatic],1         ; connections name the address and gateway themselves
  mov rax,[hbuf]
  mov r13,[rax]                 ; on the first card
  xor ebx,ebx
  jmp .upd
.fail:
  stc
  jmp .out
.upd:                           ; the firmware configured it itself
  push rbx
  print `\r  card `
  pop rax
  call putdec
  print ` is online                                \n`
  call flush
  bs HandleProtocol,r13,@g_tcpsb,@tcpsb
  test rax,rax
  jnz .fail
  mov dword [dnsip],0           ; no DHCP details to read: the public resolver it is
  clc
  jmp .out
.up:
  push rbx
  print `\r  card `
  pop rax
  push rax
  call putdec
  print ` has address `
  pop rbx
  xor ebx,ebx
.ip:
  lea rsi,[ipinfo+104]
  movzx eax,byte [rsi+rbx]
  call putdec
  inc ebx
  cmp ebx,4
  je .ipd
  mov eax,'.'
  call outc
  jmp .ip
.ipd:
  mov eax,10
  call outc
  call flush
  bs HandleProtocol,r13,@g_tcpsb,@tcpsb
  test rax,rax
  jnz .fail
  mov qword [ipsz],64           ; DNS servers, if DHCP named any
  proto IpGetData,[ipcfg],4,@ipsz,@dnsip
  clc
.out:
  pop r13
  pop r12
  pop rbx
  ret

net_default:                    ; r13 = a card the newer service cannot set up. CF until usable.
  mov eax,[ntick]
  xor edx,edx
  mov ecx,10
  div ecx
  test edx,edx                  ; once a second
  jnz .no
  test eax,eax
  jnz .check
  bs HandleProtocol,r13,@g_ip4old,@ipold
  mov [d_old],rax
  test rax,rax                  ; the older DHCP switch, if the card has it
  jnz .dh
  cmp byte [nround],0
  jne .takeover
  proto Ip4OldStart,[ipold],[evd1],[evd2]
  mov [d_oldst],rax             ; "already started" on a Mac: its own network code runs it
  jmp .dh
.takeover:                      ; a whole round and it gave no address: stop it, so our own
  proto Ip4OldStop,[ipold]      ; DHCP can have the card
  mov [d_oldstop],rax
.dh:
%ifndef NODHCP4
  cmp qword [dhc],0             ; our own DHCP through the firmware's DHCP4, once
  jne .check
  bs HandleProtocol,r13,@g_dhcpsb,@dhsb
  mov [d_dhsb],rax
  test rax,rax
  jnz .check
  mov qword [dhch],0
  proto CreateChild,[dhsb],@dhch
  mov [d_dhcfg],rax
  test rax,rax
  jnz .check
  bs HandleProtocol,[dhch],@g_dhcp,@dhc
  mov [d_dhcfg],rax
  test rax,rax
  jnz .nodh
  lea rdi,[dhcfgd]              ; all zero: the firmware's defaults
  xor eax,eax
  mov ecx,9
  rep stosq
  proto DhConfigure,[dhc],@dhcfgd
  mov [d_dhcfg],rax
  test rax,rax
  jnz .nodh
  proto DhStart,[dhc],[evd3]    ; runs in the background; its state is read below
  mov [d_dhst],rax
  jmp .check
.nodh:
  mov qword [dhc],0
.check:
  cmp qword [dhc],0
  je .probe
  proto DhMode,[dhc],@dhmode
  test rax,rax
  jnz .probe
  mov eax,[dhmode]
  mov [d_dhstate],rax
  cmp eax,4                     ; Dhcp4Bound
  jne .probe
  mov eax,[dhmode+80]           ; ClientAddress
  mov [mysta],eax
  mov eax,[dhmode+124]          ; SubnetMask
  mov [mymask],eax
  mov eax,[dhmode+120]          ; RouterAddress
  mov [mygw],eax
  mov qword [ustatic],1         ; connections now name the address and the gateway themselves
  clc
  ret
%else
.check:
%endif
.probe:
  cmp qword [d_old],0           ; the older service: has it an address already?
  jne .tcp
  mov qword [ipsz],1024
  proto Ip4OldGet,[ipold],@ipsz,@ipinfo
  mov [d_oldget],rax
  test rax,rax
  jnz .tcp
  mov eax,[ipinfo]              ; StationAddress
  test eax,eax
  jz .tcp
  mov [mysta],eax
  mov eax,[ipinfo+4]            ; SubnetMask
  mov [mymask],eax
  mov dword [mygw],0
  mov ecx,[ipinfo+8]            ; route table entries
  mov rsi,[ipinfo+16]           ; RouteTable: subnet, mask, gateway
  test rsi,rsi
  jz .static
.route:
  test ecx,ecx
  jz .static
  cmp dword [rsi],0             ; the default route names the gateway
  jne .rnext
  mov eax,[rsi+8]
  test eax,eax
  jz .rnext
  mov [mygw],eax
  jmp .static
.rnext:
  add rsi,12
  dec ecx
  jmp .route
.static:
  mov qword [ustatic],1         ; connections name the address and gateway themselves
  clc
  ret
.tcp:                           ; or the firmware sets the card up once a connection asks for it
  bs HandleProtocol,r13,@g_tcpsb,@tcpsb
  test rax,rax
  jnz .no
  mov qword [child],0
  proto CreateChild,[tcpsb],@child
  test rax,rax
  jnz .no
  bs HandleProtocol,[child],@g_tcp,@tcp
  test rax,rax
  jnz .drop
  mov dword [tcfg+2+12],0x01010101
  mov word [tcfg+2+16],443
  mov ax,[lport]
  inc ax
  or ax,0xC000
  mov [lport],ax
  mov [tcfg+2+10],ax
  mov byte [tcfg+1],64          ; TTL
  mov byte [tcfg+2],1           ; our default address
  mov byte [tcfg+2+18],1        ; active open
  proto TcpConfigure,[tcp],@tcfg
  mov [d_tcp],rax
  test rax,rax
  jnz .drop
  proto TcpConfigure,[tcp],0
.drop:
  proto DestroyChild,[tcpsb],[child]
  mov qword [child],0
  cmp qword [d_tcp],0
  jne .no
  clc
  ret
.no:
  stc
  ret

parse_net:                      ; rsi = "a.b.c.d[/n] [gateway]" -> mysta, mymask, mygw. CF if unreadable.
  call skipsp
  call parse_ip
  jc .r
  mov [mysta],eax
  mov ecx,24                    ; prefix, if none is given
  cmp byte [rsi],'/'
  jne .mask
  inc rsi
  call parse_dec
  jc .r
  mov ecx,eax
  cmp ecx,32
  ja .bad
.mask:
  lea rdi,[maskbits]            ; prefix -> mask, a byte at a time
  lea rdx,[mymask]
  xor r8d,r8d
.mb:
  mov eax,ecx
  cmp eax,8
  jbe .mbs
  mov eax,8
.mbs:
  movzx eax,byte [rdi+rax]
  mov [rdx+r8],al
  cmp ecx,8
  jae .mbsub
  xor ecx,ecx
  jmp .mbn
.mbsub:
  sub ecx,8
.mbn:
  inc r8d
  cmp r8d,4
  jb .mb
  call skipsp
  cmp byte [rsi],' '
  jbe .gwdef
  call parse_ip
  jc .r
  mov [mygw],eax
  clc
  ret
.gwdef:                         ; no gateway given: .1 of the subnet
  mov eax,[mysta]
  and eax,[mymask]
  or eax,0x01000000
  mov [mygw],eax
  clc
  ret
.bad:
  stc
.r:
  ret

skipsp:                         ; rsi past spaces
  cmp byte [rsi],' '
  jne .r
  inc rsi
  jmp skipsp
.r:
  ret

parse_dec:                      ; rsi -> eax (0..255), rsi past the digits. CF if none.
  xor eax,eax
  movzx edx,byte [rsi]
  sub edx,'0'
  cmp edx,9
  ja .bad
.d:
  mov r9d,eax                   ; eax*10 + digit
  shl eax,3
  add eax,r9d
  add eax,r9d
  add eax,edx
  cmp eax,255
  ja .bad
  inc rsi
  movzx edx,byte [rsi]
  sub edx,'0'
  cmp edx,9
  jbe .d
  clc
  ret
.bad:
  stc
  ret

parse_ip:                       ; rsi -> eax = a.b.c.d as it sits in memory. CF if not one.
  lea rdi,[ipbytes]
  xor ecx,ecx
.o:
  call parse_dec
  jc .r
  mov [rdi+rcx],al
  inc ecx
  cmp ecx,4
  je .done
  cmp byte [rsi],'.'
  jne .bad
  inc rsi
  jmp .o
.done:
  mov eax,[rdi]
  clc
  ret
.bad:
  stc
.r:
  ret

putst:                          ; rax = EFI status: - not tried, ok, E<n> error, W<n> warning
  cmp rax,-1
  je .none
  test rax,rax
  jz .ok
  mov rdx,rax
  shr rdx,63
  push rax
  mov eax,'W'
  test edx,edx
  jz .w
  mov eax,'E'
.w:
  call outc
  pop rax
  and eax,0x7FFFFFFF
  call putdec
  ret
.none:
  mov eax,'-'
  call outc
  ret
.ok:
  print `ok`
  ret

net_cards:                      ; one line per card in [hbuf]: name, hardware address, link, address
  push rbx
  push r12
  push r13
  xor ebx,ebx
.card:
  cmp rbx,[nh]
  jae .done
  mov rax,[hbuf]
  mov r12,[rax+rbx*8]
  print `  card `
  mov eax,ebx
  call putdec
  print `:`
  bs HandleProtocol,r12,@g_ip4cfg,@ipcfg
  test rax,rax
  jnz .snp
  mov qword [ipsz],1024
  proto IpGetData,[ipcfg],0,@ipsz,@ipinfo
  test rax,rax
  jnz .snp
  mov eax,' '
  call outc
  lea rsi,[ipinfo]              ; the firmware's name for it
  call putw16
.snp:
  bs HandleProtocol,r12,@g_snp,@snp
  test rax,rax
  jnz .addr
  mov rax,[snp]
  mov r13,[rax+120]             ; Mode
  mov eax,' '
  call outc
  lea rsi,[r13+552]             ; CurrentAddress
  mov ecx,[r13+4]               ; HwAddressSize
  call putmac
  print ` link `
  cmp byte [r13+651],0          ; MediaPresentSupported
  je .unk
  cmp byte [r13+652],0          ; MediaPresent
  je .down
  print `up`
  jmp .addr
.down:
  print `down`
  jmp .addr
.unk:
  print `unknown`
.addr:
  bs HandleProtocol,r12,@g_ip4cfg,@ipcfg
  test rax,rax
  jnz .nl
  mov qword [ipsz],1024
  proto IpGetData,[ipcfg],0,@ipsz,@ipinfo
  test rax,rax
  jnz .nl
  cmp dword [ipinfo+104],0
  je .nl
  print ` address `
  lea rsi,[ipinfo+104]
  xor ecx,ecx
.dot:
  movzx eax,byte [rsi+rcx]
  call putdec
  inc ecx
  cmp ecx,4
  je .nl
  mov eax,'.'
  call outc
  jmp .dot
.nl:
  mov eax,10
  call outc
  inc rbx
  jmp .card
.done:
  call flush
  pop r13
  pop r12
  pop rbx
  ret

putw16:                         ; rsi = CHAR16 text, at most 32
  push rcx
  push rsi
  mov ecx,32
.l:
  movzx eax,word [rsi]
  test eax,eax
  jz .e
  call outc
  add rsi,2
  dec ecx
  jnz .l
.e:
  pop rsi
  pop rcx
  ret

putmac:                         ; rsi = bytes, ecx = how many (6 if unknown)
  push rcx
  push rsi
  test ecx,ecx
  jz .six
  cmp ecx,32
  jbe .l
.six:
  mov ecx,6
.l:
  movzx eax,byte [rsi]
  call puthexb
  inc rsi
  dec ecx
  jz .e
  mov eax,':'
  call outc
  jmp .l
.e:
  pop rsi
  pop rcx
  ret

puthexb:                        ; al -> two hex digits
  push rax
  push rdx
  movzx edx,al
  mov eax,edx
  shr eax,4
  call .dig
  mov eax,edx
  and eax,15
  call .dig
  pop rdx
  pop rax
  ret
.dig:
  add eax,'0'
  cmp eax,'9'
  jbe .o
  add eax,7
.o:
  call outc
  ret

; ---- TCP ----
wait_ev:                        ; rsi=event, rcx=seconds. CF on timeout or Esc.
  imul rcx,10000000
  mov rdi,rcx
  bs SetTimer,[evt],2,rdi
.l:
  proto TcpPoll,[tcp]
  bs CheckEvent,rsi
  test rax,rax
  jz .ok
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jnz .t
  cmp word [keystroke],23
  jne .t
  nfail 'cancelled'
.t:
  call tick
  bs CheckEvent,[evt]
  test rax,rax
  jnz .l
  nsoft 'timed out'
.ok:
  clc
  ret

tcp_open:                       ; eax = IPv4 address, ecx = port. CF on failure.
  mov [tcfg+2+12],eax
  mov [tcfg+2+16],cx
  mov ax,[lport]                ; the firmware would reuse one port, colliding with the
  inc ax                        ; connection we just dropped: walk 49152-65535 instead
  or ax,0xC000
  mov [lport],ax
  mov [tcfg+2+10],ax
  mov byte [tcfg+1],64          ; TTL
  mov byte [tcfg+2],1           ; our default address
  cmp qword [ustatic],0
  je .dflt
  mov byte [tcfg+2],0           ; or the one our own DHCP got
  mov eax,[mysta]
  mov [tcfg+2+1],eax
  mov eax,[mymask]
  mov [tcfg+2+5],eax
.dflt:
  mov byte [tcfg+2+18],1        ; active open
  xor eax,eax
  mov [rxn],rax
  mov [child],rax
  bs CheckEvent,[evc]           ; clear anything stale
  bs CheckEvent,[evio]
  proto CreateChild,[tcpsb],@child
  test rax,rax
  jnz .bad0
  bs HandleProtocol,[child],@g_tcp,@tcp
  test rax,rax
  jnz .bad
  proto TcpConfigure,[tcp],@tcfg
  test rax,rax
  jnz .bad
  cmp qword [ustatic],0
  je .conn
  cmp dword [mygw],0
  je .conn
  proto TcpRoutes,[tcp],0,@zero4,@zero4,@mygw   ; default route through the DHCP gateway
.conn:
  mov rax,[evc]
  mov [ctok],rax
  proto TcpConnect,[tcp],@ctok
  test rax,rax
  jnz .bad
  mov rsi,[evc]
  mov ecx,20
  call wait_ev
  jc .undo
  cmp qword [ctok+8],0
  je wait_ev.ok
.bad:
  call tcp_close
.bad0:
  nsoft 'could not connect'
.undo:
  call tcp_close
  stc
  ret

tcp_close:                      ; drops the connection and anything outstanding
  cmp qword [child],0
  je .r
  proto TcpConfigure,[tcp],0
  proto DestroyChild,[tcpsb],[child]
  mov qword [child],0
.r: ret

tcp_send:                       ; rsi, rcx
  mov [txd+24],rsi
  mov [txd+4],ecx
  mov [txd+16],ecx
  mov dword [txd+8],1
  mov byte [txd],1              ; push
  lea rdx,[txd]
  mov [iotok+16],rdx
  mov rax,[evio]
  mov [iotok],rax
  proto TcpTransmit,[tcp],@iotok
  test rax,rax
  jnz tcp_lost
  mov rsi,[evio]
  mov ecx,60
  call wait_ev
  jc .r
  cmp qword [iotok+8],0
  jne tcp_lost
.r: ret
tcp_lost:
  nsoft 'the connection was closed early'

rx_need:                        ; have at least rcx bytes in rxb
  push rbx
  mov rbx,rcx
.l:
  cmp [rxn],rbx
  jae .ok
  lea rax,[rxb]
  add rax,[rxn]
  mov [rxd+24],rax
  mov eax,RX_SIZE
  sub eax,[rxn]
  mov [rxd+4],eax
  mov [rxd+16],eax
  mov dword [rxd+8],1
  lea rax,[rxd]
  mov [iotok+16],rax
  mov rax,[evio]
  mov [iotok],rax
  proto TcpReceive,[tcp],@iotok
  test rax,rax
  jnz .lost
  mov rsi,[evio]
  mov ecx,300                   ; the model may think for a while; the API sends pings
  call wait_ev
  jc .r
  cmp qword [iotok+8],0
  jne .lost
  mov eax,[rxd+4]
  add [rxn],rax
  jmp .l
.ok:
  clc
.r:
  pop rbx
  ret
.lost:
  pop rbx
  jmp tcp_lost

rx_drop:                        ; discard the first rcx bytes of rxb
  lea rdi,[rxb]
  lea rsi,[rdi+rcx]
  sub [rxn],rcx
  mov rcx,[rxn]
  rep movsb
  ret

; ---- DNS: one A query over TCP, so no second transport is needed ----
resolve:                        ; -> [hostip], CF on failure
%ifdef ADDR
  mov dword [hostip],ADDR
%endif
  cmp dword [hostip],0
  jne .have
  mov eax,[dnsip]
  test eax,eax
  jz .public
  call .ask
  jnc .have
.public:
  mov eax,0x01010101            ; the DHCP server's resolver may not speak TCP
  call .ask
  jnc .have
  nsoft 'could not look up the API host'
.have:
  clc
  ret
.ask:
  mov ecx,53
  call tcp_open
  jc .r
  lea rdi,[txb]
  add rdi,2                     ; id, recursion desired, one question
  mov dword [rdi],0x00016D66
  mov dword [rdi+4],0x00000100
  mov dword [rdi+8],0
  add rdi,12
  mov rsi,[host]
.lab:
  mov rdx,rdi                   ; length byte
  inc rdi
.ch:
  lodsb
  cmp al,'.'
  je .lend
  test al,al
  jz .lend
  stosb
  jmp .ch
.lend:
  lea rcx,[rdi-1]
  sub rcx,rdx
  mov [rdx],cl
  test al,al
  jnz .lab
  mov byte [rdi],0
  mov dword [rdi+1],0x01000100  ; type A, class IN
  add rdi,5
  lea rsi,[txb]
  mov rcx,rdi
  sub rcx,rsi
  lea eax,[rcx-2]
  xchg al,ah
  mov [rsi],ax
  call tcp_send
  jc .x
  mov ecx,2
  call rx_need
  jc .x
  movzx ecx,word [rxb]
  xchg cl,ch
  cmp ecx,4096
  ja .x
  cmp ecx,12
  jb .x
  add ecx,2
  push rcx
  call rx_need
  pop rcx
  jc .x
  lea rsi,[rxb+2]
  lea r10,[rxb-11]
  add r10,rcx          ; room for a fixed record header must remain
  mov ax,[rsi+6]
  xchg al,ah
  movzx r8d,ax                  ; answers
  add rsi,12
  call .name
  add rsi,4
.ans:
  dec r8d
  js .x
  call .name
  cmp rsi,r10
  jae .x
  movzx ecx,word [rsi+8]
  xchg cl,ch
  cmp dword [rsi],0x01000100
  je .a
  lea rsi,[rsi+rcx+10]
  jmp .ans
.a:
  cmp ecx,4
  jne .x
  mov eax,[rsi+10]
  mov [hostip],eax
  call tcp_close
  clc
  ret
.x:
  call tcp_close
  stc
.r: ret
.name:                          ; skip a possibly compressed name
  cmp rsi,r10
  jae .nr
  movzx eax,byte [rsi]
  inc rsi
  test eax,eax
  jz .nr
  cmp eax,0xC0
  jae .ptr
  add rsi,rax
  jmp .name
.ptr:
  inc rsi
.nr: ret

%include "tls.inc"

; ---- HTTP/1.1 ----
; rsi=path; rdi=body (0: GET), rcx=length; rdx=byte sink for a 200 response.
; rax = 0: [rdata] is the status code; other statuses' bodies land in RESP.
; rax = 1: [neterr] says what went wrong.
http_do:
  push rbx
  push r12
  push r13
  mov rbx,rsi
  mov r12,rdi
  mov r13,rcx
  mov [sink],rdx
  xor eax,eax
  mov [rdata],rax
  mov [hdone],rax
  mov [chunked],rax
  mov [haslen],rax
  mov [left],rax
  mov [ckst],rax
  mov [respn],rax
  mov [linen],rax
  mov byte [ckst],4
  mov [phase],rax
  call busy_start
  call resolve
  jc .fail
  call tls_open
  jc .fail
  push qword [wp]               ; request head
  lea rax,[head]
  mov [wp],rax
  test r12,r12
  jnz .post
  emit 'GET '
  jmp .path
.post:
  emit 'POST '
.path:
  mov rsi,rbx
  call wstr
  emit {' HTTP/1.1',13,10,'Host: '}
  mov rsi,[host]
  call wstr
  emit {13,10,'User-Agent: fumeos/0.1',13,10,'Connection: close',13,10}
  cmp qword [oai],0
  jne .bearer
  emit {'anthropic-version: 2026-10-21',13,10,'x-api-key: '}
  jmp .key
.bearer:
  emit 'Authorization: Bearer '
.key:
  lea rsi,[apikey]
  call wstr
  test r12,r12
  jz .endh
  emit {13,10,'Content-Type: application/json',13,10,'Content-Length: '}
  mov rax,r13
  call wdec
.endh:
  emit {13,10,13,10}
  mov rcx,[wp]
  pop qword [wp]
  lea rsi,[head]
  sub rcx,rsi
  mov al,23
  call tls_send
  jc .fail
  test r12,r12
  jz .read
  mov rsi,r12
  mov rcx,r13
  mov al,23
  call tls_send
  jc .fail
.read:
  cmp byte [hdone],0
  jne .ok
  call tls_next                 ; al=type rsi rcx
  jc .fail
  cmp al,22                     ; session tickets
  je .read
  cmp al,23
  jne .fail
  call feed
  jmp .read
.ok:
  call tcp_close
  xor eax,eax
  jmp .ret
.fail:
  call tcp_close
  mov dword [hostip],0          ; look the name up afresh next time
  mov eax,1
.ret:
  call busy_end
  mov rdx,[RESP]
  mov rcx,[respn]
  mov word [rdx+rcx],0
  pop r13
  pop r12
  pop rbx
  ret

wdec:                           ; rax in decimal to [wp]
  xor edx,edx
  mov ecx,10
  div rcx
  push rdx
  test rax,rax
  jz .d
  call wdec
.d:
  pop rax
  add al,'0'
  mov rdi,[wp]
  stosb
  mov [wp],rdi
  ret

ieq:                            ; ZF if rsi starts with lowercase asciz rdi, ignoring case
  mov al,[rdi]
  test al,al
  jz .r
  mov dl,[rsi]
  cmp dl,'A'
  jb .c
  cmp dl,'Z'
  ja .c
  or dl,0x20
.c:
  cmp al,dl
  jne .r
  inc rsi
  inc rdi
  jmp ieq
.r: ret

atoi:                           ; decimal at rsi -> rax
  xor eax,eax
.l:
  movzx edx,byte [rsi]
  sub edx,'0'
  cmp edx,9
  ja .r
  lea rax,[rax+rax*4]
  lea rax,[rdx+rax*2]
  inc rsi
  jmp .l
.r: ret

feed:                           ; rsi, rcx: undo framing, pass body bytes to the sink
  test rcx,rcx
  jz .r
  cmp qword [hdone],0
  jne .r
  lodsb
  dec rcx
  cmp byte [ckst],4
  je .head
  cmp byte [chunked],0
  jne .ck
  call [sink]
  cmp byte [haslen],0
  je feed
  dec qword [left]
  jnz feed
.fin:
  mov byte [hdone],1
.r: ret
.ck:
  mov edx,[ckst]                ; 0 size, 1 data, 2 after data, 3 chunk extension, 4 header
  cmp edx,1
  jb .size
  je .data
  cmp al,10
  jne feed
  cmp edx,3
  je .eol
  mov dword [ckst],0
  jmp feed
.data:
  call [sink]
  dec qword [left]
  jnz feed
  mov dword [ckst],2
  jmp feed
.size:
  cmp al,10
  je .eol
  call hexval
  jc .ext
  shl qword [left],4
  add [left],rax
  jmp feed
.ext:
  mov dword [ckst],3
  jmp feed
.eol:
  cmp qword [left],0
  je .fin
  mov dword [ckst],1
  jmp feed

.head:                          ; collect one header line in head
  mov rdx,[linen]
  lea rdi,[head]
  cmp al,13
  je feed
  cmp al,10
  je .hl
  cmp rdx,HEAD_SIZE-2
  jae feed
  mov [rdi+rdx],al
  inc qword [linen]
  jmp feed
.hl:
  mov byte [rdi+rdx],0
  mov qword [linen],0
  push rsi
  push rcx
  test rdx,rdx
  jz .blank
  cmp dword [rdata],0
  jne .field
  lea rsi,[head+9]              ; "HTTP/1.1 200"
  call atoi
  mov [rdata],eax
  jmp .hn
.field:
  lea rsi,[head]
  lea rdi,[n_te]
  call ieq
  jne .f2
  mov byte [chunked],1
.f2:
  lea rsi,[head]
  lea rdi,[n_cl]
  call ieq
  jne .hn
  mov byte [haslen],1
.sp:
  lodsb
  cmp al,' '
  je .sp
  dec rsi
  call atoi
  mov [left],rax
.hn:
  pop rcx
  pop rsi
  jmp feed
.blank:
  mov eax,[rdata]
  cmp eax,200
  jb .interim                   ; 1xx: the real status line follows
  mov dword [ckst],0
  cmp eax,200
  je .b2
  lea rax,[sink_resp]
  mov [sink],rax
.b2:
  cmp byte [haslen],0
  je .hn
  cmp qword [left],0
  jne .hn
  mov byte [hdone],1
  jmp .hn
.interim:
  mov dword [rdata],0
  jmp .hn
n_te: db 'transfer-encoding: chunked',0
n_cl: db 'content-length:',0

sink_resp:                      ; collect into RESP
  mov rdx,[respn]
  cmp rdx,RESP_SIZE-8
  jae .r
  mov rdi,[RESP]
  mov [rdi+rdx],al
  inc qword [respn]
.r: ret

net_retry:                      ; a request failed. CF clear: it was the network, we waited, try again
  cmp byte [ntrans],0           ; CF set: give up (said nothing; http_report explains)
  je .no
  cmp qword [ntries],4
  jae .no
  inc qword [ntries]
  push rbx
  mov rbx,[ntries]
  imul rbx,20                   ; 2, 4, 6, 8 seconds, with the timer showing
  call busy_start
.nap:
  bs Stall,100000
  call tick
  dec rbx
  jnz .nap
  call busy_end
  pop rbx
  clc
  ret
.no:
  stc
  ret

http_report:                    ; rax = http_do's result: explain a failure
  test rax,rax
  jnz .net
  print `HTTP `
  mov eax,[rdata]
  call putdec
  print `: `
  mov rsi,[RESP]
  key 'error'
  jc .nl
  push rsi
  key 'code'                    ; OpenAI quotes a refused key back: say it plainly instead
  jc .msg
  isstr 'invalid_api_key'
  jne .msg
  pop rsi
  print `invalid API key`
  jmp .nl
.msg:
  pop rsi
  key 'message'
  jc .nl
  call putj
  jmp .nl
.net:
  print `connection failed: `
  mov rsi,[neterr]
  call puts
.nl:
  mov eax,10
  call outc
  jmp flush
