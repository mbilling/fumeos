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
%macro nstep 1                  ; name the connection step about to be taken, for ndiag
  call %%o
  db %1,0
%%o:
  pop qword [nstepn]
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

find_tcp:                       ; handles offering TCP (or for our own, the card) -> [nh],[hbuf], rax status
  bs LocateHandleBuffer,2,[nguidp],0,@nh,@hbuf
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
  mov qword [nfresh],0
  mov byte [own],0              ; whose TCP/IP: ours if \fumeos\ownnet says so
  lea rsi,[p_own]
  lea rdi,[netline]
  mov ecx,8
  call fread
  jc .fwn
  mov byte [own],1
.fwn:
%ifdef OWNNET
  mov byte [own],1
%endif
  cmp byte [bcmon],0            ; our own Wi-Fi driver: our own TCP/IP on it, always
  je .gn
  mov byte [own],1
.gn:
  lea rax,[g_tcpsb]
  cmp byte [own],0
  je .gd
  lea rax,[g_snp]
.gd:
  mov [nguidp],rax
  call find_tcp
  test rax,rax
  jz .have
  mov qword [nfresh],1          ; the card's driver starts only now: Wi-Fi has yet to join
  ; fast boot may have skipped the NIC: bind every driver to everything, look again.
  ; A Wi-Fi driver (Apple's Broadcom) brings its card up in the background, seconds later,
  ; and the network stack binds only when asked again: keep at it for a while
  xor r12d,r12d                 ; seconds waited
.again:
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
  bs FreePool,[hbuf]
  call find_tcp
  test rax,rax
  jz .have
%ifndef NETWAIT
  %define NETWAIT 30
%endif
  cmp r12d,NETWAIT
  jae .nonet
  print `\r  waiting for the network card's driver: `
  mov eax,r12d
  call putdec
  print ` s `
  inc r12d
  cmp byte [ontrial],0          ; a try: its tracks on the stick now and then
  je .st
  test r12d,3
  jnz .st
  call log_sync
.st:
%ifdef ARM
  bs Stall,1000000
%else
  mov ecx,1000000
  call ui_stall
%endif
  jmp .again
.nonet:
  test r12d,r12d
  jz .nn
  print `\n`
.nn:
  print `this firmware offers no TCP on any network card.\nEnable the UEFI network stack (often under PXE) in setup.\n`
  jmp .fail

.ownhave:                       ; our own TCP/IP, on the card itself
  cmp byte [bcmon],0            ; Apple's driver no longer has the chip: not a word to it
  jne .ob
  call net_cards
  call wifi_auto
.ob:
  call own_open
  jnc .owned
  print `  our own TCP/IP cannot use the card; the firmware's, then\n`
  mov byte [own],0
  lea rax,[g_tcpsb]
  mov [nguidp],rax
  call find_tcp
  test rax,rax
  jnz .nonet
  jmp .fwhave
.owned:
  mov qword [ustatic],1         ; connections name the address and gateway themselves
  mov qword [nsaved],0
  lea rsi,[p_net]
  lea rdi,[netline]
  mov ecx,63
  call fread
  jc .odh
  lea rdi,[netline]
  mov byte [rdi+rax],0
  mov rsi,rdi
  call parse_net
  jc .odh
  mov qword [nsaved],1
.odh:
  mov ecx,30                    ; a full wait, unless an address is saved and Wi-Fi was already on
  cmp qword [nsaved],0
  je .odw
  cmp qword [nfresh],0
  jne .odw
  mov ecx,15
.odw:
  call own_dhcp
  jc .ownno
.ownadr:
  print `\r  card `
  mov rax,[owncard]
  call putdec
  print ` has address `
  lea rsi,[mysta]
  call putip
  print `                         \n`
  call flush
  clc
  jmp .out
.ownno:
  print `\n`
  cmp qword [nsaved],0
  je .ownask
  lea rsi,[netline]
  call parse_net
  print `  no address from DHCP; using the address saved in \\fumeos.net\n`
  jmp .manual
.ownask:
  print `  no address from DHCP on card `
  mov rax,[owncard]
  call putdec
  print `\n`
  jmp .ask

.have:
%ifndef ARM
  cmp byte [bcmon],0
  jne .isours
  call bcm_auto                 ; a saved network and a chip we can drive: our own driver
  jc .theirs
  jmp .ours
.isours:
  cmp byte [bfresh],0           ; just started, address and all
  jne .ours
  call bcm_alive
  jnc .theirs
  call bcm_again
  jc .fail
.ours:
  mov byte [bfresh],0
  mov byte [own],1
  mov qword [ustatic],1
  mov qword [nsaved],0
  mov qword [owncard],0
  jmp .ownadr
.theirs:
  call bcm_find                 ; Apple's driver after all: not with the other cores busy
  jc .notbcm
  call ui_halt
.notbcm:
%endif
  cmp byte [own],0
  jne .ownhave
.fwhave:
  call net_cards                ; say what the firmware offers, one line per card
  call wifi_auto                ; a Wi-Fi network saved with /join: on it, or join it now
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
  cmp qword [nfresh],0          ; a Wi-Fi driver just started joins slowly: the full wait first
  jne .round
  mov r12d,150                  ; then DHCP gets 15 s (Wi-Fi may have only just joined), in case this is another network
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
%ifdef ARM
  bs Stall,100000
%else
  mov ecx,100000
  call ui_stall
%endif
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
  call upd_nettrouble
  cmp qword [nsaved],0
  je .report
  print `  no address from DHCP:\n`
  call net_codes
  print `  using the address saved in \\fumeos.net\n`
  jmp .manual
.report:
  print `  no address from DHCP on any card. Now:\n`
  call net_cards
  call net_codes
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
  cmp byte [own],0
  jne .ownup
  bs HandleProtocol,r13,@g_tcpsb,@tcpsb
  test rax,rax
  jnz .fail
.ownup:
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

net_codes:                      ; what each way onto the network answered, one line each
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
  je .bound
  cmp eax,2                     ; stopped or not started: again
  jb .redo
  jne .probe                    ; requesting, renewing: at work
  ; selecting: asking for an offer
  inc qword [dhsel]
  cmp qword [dhsel],8           ; 8 s without one: the request may have gone out before the
  jb .probe                     ; Wi-Fi link was keyed, and it gave up on the card. Again
.redo:                          ; stopped, or never got going: start it again
  mov qword [dhsel],0
  proto DhStop,[dhc]
  lea rdi,[dhcfgd]
  xor eax,eax
  mov ecx,9
  rep stosq
  proto DhConfigure,[dhc],@dhcfgd
  proto DhStart,[dhc],[evd3]
  mov [d_dhst],rax
  jmp .probe
.bound:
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
%ifndef ARM
  call ui_tick
%endif
  proto TcpPoll,[tcp]
  bs CheckEvent,rsi
  test rax,rax
  jz .ok
  cmp byte [nquiet],0           ; the dev link asks while the prompt waits: keys are for it
  jne .t
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jnz .t
  cmp word [keystroke],23
  jne .t
.stop:
  nfail 'cancelled'
.t:
  call svc_late
  jc .stop
  call tick
  bs CheckEvent,[evt]
  test rax,rax
  jnz .l
  nsoft 'timed out'
.ok:
  clc
  ret

tcp_open:                       ; eax = IPv4 address, ecx = port. CF on failure.
%ifndef ARM
  cmp byte [bcmon],0
  je .nb
  call bcm_quick
.nb:
%endif
  cmp byte [own],0
  jne own_tcp_open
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
  nstep 'new connection'
  proto CreateChild,[tcpsb],@child
  test rax,rax
  jnz .bad0
  nstep 'its protocol'
  bs HandleProtocol,[child],@g_tcp,@tcp
  test rax,rax
  jnz .bad
  nstep 'configure'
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
  nstep 'connect'
  proto TcpConnect,[tcp],@ctok
  test rax,rax
  jnz .bad
  mov rsi,[evc]
  mov ecx,20
  cmp byte [nquiet],0
  je .cw
  mov ecx,[nqwait]              ; a computer on this network answers soon, or is away
.cw:
  call wait_ev
  jc .undo
  mov rax,[ctok+8]
  test rax,rax
  jz wait_ev.ok
.bad:
  mov [tcpwhy],rax
  call ndiag
  call tcp_close
  nsoft 'could not connect'
.bad0:
  mov [tcpwhy],rax
  call ndiag
  nsoft 'could not connect'
.undo:
  xor eax,eax
  mov [tcpwhy],rax
  call ndiag
  call tcp_close
  stc
  ret

ndiag:                          ; rax = EFI status, 0 for no answer: which step failed, and how things stand
  cmp byte [nquiet],0
  je .say
  ret
.say:
  push rax
  print `\n  [port `
  movzx eax,word [tcfg+2+16]
  call putdec
  print `, `
  mov rsi,[nstepn]
  call puts
  pop rax
  test rax,rax
  jnz .e
  print `: no answer`
  jmp .m
.e:
  and eax,255
  push rax
  print `: error `
  pop rax
  call putdec
.m:
  print `; up `                 ; minutes since fumeos started
  rdtsc
  shl rdx,32
  or rax,rdx
  sub rax,[t0]
  xor edx,edx
  mov rcx,[tschz]
  div rcx
  xor edx,edx
  mov ecx,60
  div ecx
  call putdec
  print ` min`
  cmp qword [child],0
  je .x
  proto 0,[tcp],@tstate,0,@ipmd,0,@snpmd   ; TCP4 GetModeData: its state, the IP and link below it
  test rax,rax
  jnz .x
  print `; tcp state `
  mov eax,[tstate]
  call putdec
  print `, address `
  lea rsi,[ipmd+14]
  call putip
  print `/`
  lea rsi,[ipmd+18]
  call putip
  print ` configured `
  movzx eax,byte [ipmd+36]
  call putdec
  mov ecx,[ipmd+56]             ; the routes: subnet/mask>gateway
  cmp ecx,4
  jbe .rc
  mov ecx,4
.rc:
  mov rsi,[ipmd+64]
.rt:
  test ecx,ecx
  jz .lk
  test rsi,rsi
  jz .lk
  mov eax,[rsi+8]               ; the router, for gw_probe
  test eax,eax
  jz .ng
  mov [lastgw],eax
.ng:
  push rcx
  push rsi
  print `, route `
  mov rsi,[rsp]
  call putip
  print `/`
  mov rsi,[rsp]
  add rsi,4
  call putip
  print `>`
  mov rsi,[rsp]
  add rsi,8
  call putip
  pop rsi
  pop rcx
  add rsi,12
  dec ecx
  jmp .rt
.lk:
  print `, link `
  movzx eax,byte [snpmd+652]
  call putdec
  print ` (known `
  movzx eax,byte [snpmd+651]
  call putdec
  print `), card state `
  mov eax,[snpmd]
  call putdec
.x:
  print `]`
  ret

putip:                          ; rsi = four bytes -> a.b.c.d
  push rbx
  xor ebx,ebx
.l:
  movzx eax,byte [rsi+rbx]
  push rsi
  call putdec
  pop rsi
  inc ebx
  cmp ebx,4
  je .r
  push rsi
  print `.`
  pop rsi
  jmp .l
.r:
  pop rbx
  ret

dns_save:                       ; remember the host's address on the stick, for when lookups fail
  lea rsi,[dnsc+4]              ; the same as last time: nothing to write
  mov rdi,[host]
  call streq
  jne .w
  mov eax,[hostip]
  cmp eax,[dnsc]
  je .r
.w:
  mov eax,[hostip]
  mov [dnsc],eax
  lea rdi,[dnsc+4]
  mov rsi,[host]
  mov ecx,70
.c:
  lodsb
  stosb
  test al,al
  jz .z
  dec ecx
  jnz .c
.z:
  mov byte [rdi],0
  lea rsi,[p_dns]
  lea rdi,[dnsc]
  mov ecx,76
  call fwrite
.r: ret

dns_old:                        ; -> [hostip] = the address saved for this host. CF if none
  lea rsi,[p_dns]
  lea rdi,[dnsc]
  mov ecx,76
  call fread
  jc .r
  mov byte [dnsc+75],0
  lea rsi,[dnsc+4]
  mov rdi,[host]
  call streq
  jne .no
  mov eax,[dnsc]
  test eax,eax
  jz .no
  mov [hostip],eax
  clc
  ret
.no:
  stc
.r: ret

streq:                          ; rsi, rdi = asciz: ZF if equal
  push rsi
  push rdi
.l:
  mov al,[rsi]
  cmp al,[rdi]
  jne .r
  inc rsi
  inc rdi
  test al,al
  jnz .l
.r:
  pop rdi
  pop rsi
  ret

gw_probe:                       ; the lookup failed: does the router answer at all?
  mov eax,[lastgw]
  cmp qword [ustatic],0
  je .g
  mov eax,[mygw]
.g:
  test eax,eax
  jz .r
  mov [probeip],eax
  print `\n  [does the router `
  lea rsi,[probeip]
  call putip
  print ` answer? `
  mov eax,[probeip]
  mov ecx,80                    ; a refusal is an answer too: something is there
  call tcp_open
  jnc .yes
  movzx eax,byte [tcpwhy]       ; the status's code, without its error bit
  cmp eax,104                   ; connection closed, reset or refused
  jb .no
  cmp eax,106
  ja .no
.yes:
  call tcp_close
  print `\n  yes: the network works, the name servers do not]`
  ret
.no:
  print `\n  no: the network itself is not getting through]`
.r: ret

tcp_close:                      ; drops the connection and anything outstanding
  cmp byte [own],0
  jne own_tcp_close
  cmp qword [child],0
  je .r
  proto TcpConfigure,[tcp],0
  proto DestroyChild,[tcpsb],[child]
  mov qword [child],0
.r: ret

tcp_send:                       ; rsi, rcx
  cmp byte [own],0
  jne own_tcp_send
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
  mov byte [nclosed],1
  nsoft 'the connection was closed early'

rx_need:                        ; have at least rcx bytes in rxb
  cmp byte [own],0
  jne own_rx_need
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
  jnc .new
.public:
  mov eax,0x01010101            ; the DHCP server's resolver may not speak TCP
  call .ask
  jnc .new
  cmp byte [ugen],0             ; somebody else's host: we know no more
  jne .unk
  call dns_old                  ; no answer: the address it had last time, if we know it
  jnc .old
  call gw_probe                 ; and is it the names, or the network?
  nsoft 'could not look up the API host'
.unk:
  nsoft 'no address found for that name'
.old:
  print `\n  [could not look up the API host; using the address it had before, `
  lea rsi,[hostip]
  call putip
  print `]`
  jmp .have
.new:
  cmp byte [ugen],0
  jne .have
  call dns_save
.have:
  clc
  ret
.ask:
%ifdef DNSFAIL                  ; tests: every name server refuses
  mov eax,0x0202000A
  mov ecx,9
%else
  mov ecx,53
%endif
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
%include "ip.inc"
%include "bcm.inc"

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
  mov [nclosed],al
  cmp byte [insvc],0
  jne .nobusy
  call busy_start
.nobusy:
  cmp byte [ugen],0
  jne .user
  call resolve
  jc .fail
.tls:
  call tls_open
  jc .fail
  jmp .conn
.user:
  call user_resolve
  jc .fail
  cmp byte [uhttp],0
  je .tls
  mov eax,[hostip]
  mov ecx,[uport]
  call tcp_open
  jc .fail
.conn:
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
  cmp byte [ugen],0
  je .ua
  mov eax,[uport]
  cmp eax,443
  je .ua
  cmp eax,80
  je .ua
  emit ':'
  mov eax,[uport]
  call wdec
.ua:
  emit {13,10,'User-Agent: fumeos/0.1',13,10,'Connection: close',13,10}
  cmp byte [ugen],0             ; the API key is for the API alone
  je .auth
  emit 'Accept: */*'
  jmp .endh
.auth:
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
  call .send
  jc .fail
  test r12,r12
  jz .read
  mov rsi,r12
  mov rcx,r13
  call .send
  jc .fail
.read:
  cmp byte [hdone],0
  jne .ok
  mov al,[ugen]
  and al,[uhttp]
  jnz .raw
  call tls_next                 ; al=type rsi rcx
  jc .ended
  cmp al,22                     ; session tickets
  je .read
  cmp al,23
  jne .fail
  call feed
  jmp .read
.raw:                           ; not encrypted
  mov ecx,1
  call rx_need
  jc .ended
  lea rsi,[rxb]
  mov rcx,[rxn]
  call feed
  mov rcx,[rxn]
  call rx_drop
  jmp .read
.ended:                         ; a body of no stated length lasts until the server hangs up
  cmp byte [ugen],0
  je .fail
  cmp byte [nclosed],0
  je .fail
  cmp byte [ckst],4
  je .fail
  cmp byte [chunked],0
  jne .fail
  cmp byte [haslen],0
  jne .fail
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

.send:                          ; rsi, rcx
  mov al,[ugen]
  and al,[uhttp]
  jnz tcp_send
  mov al,23
  jmp tls_send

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
.ts:                            ; any number of spaces
  lodsb
  cmp al,' '
  je .ts
  cmp al,9
  je .ts
  dec rsi
  lea rdi,[n_chk]
  call ieq
  jne .f2
  mov byte [chunked],1
.f2:
  lea rsi,[head]
  lea rdi,[n_cl]
  call ieq
  jne .f3
  mov byte [haslen],1
.sp:
  lodsb
  cmp al,' '
  je .sp
  dec rsi
  call atoi
  mov [left],rax
  jmp .hn
.f3:
  cmp byte [ugen],0             ; where a redirect leads
  je .hn
  lea rsi,[head]
  lea rdi,[n_loc]
  call ieq
  jne .hn
.ls:
  lodsb
  cmp al,' '
  je .ls
  dec rsi
  lea rdi,[uloc]
.lc:
  lodsb                         ; head, and so this, is HEAD_SIZE at most
  stosb
  test al,al
  jnz .lc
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
n_te: db 'transfer-encoding:',0
n_chk: db 'chunked',0
n_cl: db 'content-length:',0
n_loc: db 'location:',0

sink_resp:                      ; collect into RESP
  mov rdx,[respn]
  cmp rdx,RESP_SIZE-8
  jae .r
  mov rdi,[RESP]
  mov [rdi+rdx],al
  inc qword [respn]
.r: ret

net_retry:                      ; a request failed. CF clear: it was the network, we waited, try again
  call flush
  mov byte [muted],1            ; why, for the log only
  print `\n[the connection failed: `
  mov rsi,[neterr]
  test rsi,rsi
  jz .nowhy
  call puts
.nowhy:
  print `; damaged segments so far: `
  mov eax,[tcpbad]
  call putdec
  print `]\n`
  call flush
  mov byte [muted],0
%ifndef ARM
  cmp byte [bcmon],0
  je .th
  call bcm_alive
  jnc .nw
  call bcm_again
  jmp .nw
.th:
%endif
  call wifi_recheck             ; Wi-Fi we joined ourselves: still on it? If not, join again
.nw:
  call log_sync                 ; CF set: give up (said nothing; http_report explains)
  cmp byte [ntrans],0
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
  cmp qword [ntries],2          ; still failing: set the network up again, as /net does
  jne .ok
  print `\n`
  call net_init
  mov dword [hostip],0
.ok:
  clc
  ret
.no:
  mov eax,1                     ; still a network failure, for http_report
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
