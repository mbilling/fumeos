; ---- Wi-Fi joined by fumeos itself, through Apple's Wi-Fi service ----
; Apple's Broadcom driver (BCMDHD, run inside Apple's driver sandbox) puts an 802.11 service on
; the card: a single Ioctl(This, Selector, In, InSize, Out, OutSize), where a GUID names the
; request. Join takes 192 bytes: network type, authentication, security, the name, the cipher
; and the passphrase. The chip then does the WPA2 handshake itself. Info answers only once the
; card is on a network. The network's name and password are in \fumeos\wifi, two lines, from /join.
; The firmware joins only when its boot menu was used, so without this a restart loses Wi-Fi.

WJ_IOCTL equ 0                  ; the service's only entry

wj_find:                        ; -> [wjif]. CF if the firmware has no such service
%ifdef FAKEWIFI                 ; tests: a card that knows one password
  clc
  ret
%endif
%ifndef ARM
  cmp byte [bcmon],0            ; our own driver has the chip: Apple's, asked, finds no network and
  jne .no                       ; restarts the chip under us
%endif
  bs LocateHandleBuffer,2,@g_a80211,0,@wjnh,@wjhb
  test rax,rax
  jnz .no
  mov rax,[wjhb]
  mov rax,[rax]
  mov [wjh],rax
  bs FreePool,[wjhb]
  bs HandleProtocol,[wjh],@g_a80211,@wjif
  test rax,rax
  jnz .no
  clc
  ret
.no:
  stc
  ret

wj_info:                        ; -> [wjout]: channel, name, BSSID, signal. CF if on no network
%ifdef FAKEWIFI
  cmp byte [fakeon],1
  ret
%endif
  mov qword [wjosz],76
  proto WJ_IOCTL,[wjif],@g_winfo,0,0,@wjout,@wjosz
  test rax,rax
  jnz .no
  clc
  ret
.no:
  stc
  ret

wj_load:                        ; \fumeos\wifi -> [wjname],[wjn],[wjpass]. CF if absent or unusable
  lea rsi,[p_wifi]
  lea rdi,[wjfile]
  mov ecx,127
  call fread
  jc .r
  lea rsi,[wjfile]
  mov byte [rsi+rax],0
  lea rdi,[wjname]
  call wj_line
  mov [wjn],rcx
  lea rdi,[wjpass]
  call wj_line
  push rcx
  lea rdi,[wjfile]              ; the password only where it is needed
  mov ecx,128
  xor eax,eax
  rep stosb
  pop rcx
  jmp wj_check
.r: ret

wj_check:                       ; rcx = password length, [wjn] = name length: CF if not usable
  cmp qword [wjn],0
  je .bad
  cmp qword [wjn],32
  ja .bad
  test rcx,rcx                  ; none: an open network
  jz .ok
  cmp rcx,8
  jb .bad
  cmp rcx,64
  ja .bad
.ok:
  clc
  ret
.bad:
  stc
  ret

wj_line:                        ; rsi -> rdi up to the end of the line, zero-terminated; rcx = length
  xor ecx,ecx
.l:
  mov al,[rsi]
  test al,al
  jz .e
  inc rsi
  cmp al,10
  je .e
  cmp al,13
  je .l
  mov [rdi+rcx],al
  inc ecx
  cmp ecx,66
  jb .l
.e:
  mov byte [rdi+rcx],0
  ret

wj_join:                        ; asks the chip to join [wjname] with [wjpass]. rax = status
%ifdef FAKEWIFI
  cmp dword [wjpass],'righ'
  sete [fakeon]
  bs Stall,3000000              ; this core does nothing else meanwhile: the picture must go on
  xor eax,eax
  ret
%endif
  lea rdi,[wjp]
  mov ecx,192
  xor eax,eax
  rep stosb
  lea rdi,[wjp]
  mov word [rdi+4],1            ; a network with an access point
  mov word [rdi+6],1            ; open-system authentication (WPA comes after it)
  mov rcx,[wjn]
  mov [rdi+12],ecx
  lea rsi,[wjname]
  add rdi,16
  rep movsb
  lea rdi,[wjp]
  cmp byte [wjpass],0
  je .open
  mov word [rdi+8],4            ; WPA2 with a passphrase
  mov dword [rdi+80],5          ; AES
  lea rsi,[wjpass]
  add rdi,88
  xor ecx,ecx
.c:
  mov al,[rsi+rcx]
  mov [rdi+rcx],al
  inc ecx
  test al,al
  jnz .c
.open:
  proto WJ_IOCTL,[wjif],@g_wjoin,@wjp,192,0,0
  push rax
  lea rdi,[wjp]
  mov ecx,192
  xor eax,eax
  rep stosb
  pop rax
  ret

wj_wait:                        ; CF unless the card is on a network within 20 s
  push rbx
  xor ebx,ebx
.l:
  call wj_info
  jnc .r
%ifdef FAKEWIFI
  cmp ebx,4
%else
  cmp ebx,40
%endif
  jae .no
%ifdef ARM
  bs Stall,500000
%else
  mov ecx,500000
  call ui_stall
%endif
  inc ebx
  jmp .l
.no:
  stc
.r:
  pop rbx
  ret

wj_same:                        ; ZF if the network the card is on is [wjname]
  mov eax,[wjout+4]
  cmp rax,[wjn]
  jne .r
  lea rsi,[wjout+8]
  lea rdi,[wjname]
  xor ecx,ecx
.l:
  cmp rcx,[wjn]
  jae .r                        ; ZF set by the cmp
  mov al,[rsi+rcx]
  cmp al,[rdi+rcx]
  jne .r
  inc ecx
  jmp .l
.r: ret

wj_putname:                     ; the name of the network the card is on, from [wjout]
  mov ecx,[wjout+4]
  cmp ecx,32
  jbe .n
  mov ecx,32
.n:
  lea rsi,[wjout+8]
  lea rdi,[wjtmp]
  rep movsb
  mov byte [rdi],0
  lea rsi,[wjtmp]
  jmp puts

wifi_auto:                      ; at start: join the saved network, unless the card is on it already
  call wj_load
  jc .r
  call wj_find
  jc .none
  call wj_info
  jc .join
  call wj_same
  je .there
.join:
  print `  Wi-Fi: joining "`
  lea rsi,[wjname]
  call puts
  print `" `
  call flush
  call wj_join
  test rax,rax
  jnz .refused
  call wj_wait
  jc .noans
  print `joined\n`
  mov qword [nfresh],1          ; only just joined: the full wait for an address
  ret
.there:
  print `  Wi-Fi: on "`
  lea rsi,[wjname]
  call puts
  print `" already\n`
  ret
.none:
  print `  Wi-Fi: no Apple Wi-Fi service on this machine; joining stays with the firmware\n`
  ret
.refused:
  print `refused: `
  call putst
  print `\n`
  ret
.noans:
  print `no answer in 20 s: check the name and the password with /join\n`
%ifndef ARM
  uiset uimsg,'Could not join: wrong password? Try again'
  call ui_again
  jnc .join
%endif
.r: ret

wifi_recheck:                   ; a connection failed: is the card still on the saved network?
  push rax                      ; every register kept: the caller is in the middle of a request
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
  mov byte [wjrev],0
  call .go
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rax
  ret
.go:
  call wj_load
  jc .r
  call wj_find
  jc .r
  call wj_info
  jc .gone
  print `\n[`                   ; on it: say how it stands, for the log
  call wj_status.on
  print `]`
  ret
.gone:
  print `\n[Wi-Fi: the card is on no network any more; joining "`
  lea rsi,[wjname]
  call puts
  print `" again: `
  call flush
.again:
  call wj_join
  test rax,rax
  jnz .dead
  call wj_wait
  jc .dead
  print `joined]`
  ret
.dead:                          ; the driver itself is stuck: start it again, once, and join
  cmp byte [wjrev],0
  jne .no
  mov byte [wjrev],1
  call wj_revive
  jc .no
  jmp .again
.no:
  print `no answer]`
.r: ret

wifi_after:                     ; a program ended: Wi-Fi we joined ourselves still there?
  push rax                      ; (programs have cost Apple's Wi-Fi driver its network before)
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
  call user_close
  call wj_load
  jc .r
  call wj_find
  jc .r
  call wj_info
  jnc .r
  print `\n[Wi-Fi: lost while the program ran]`
  mov byte [wjrev],0
  call wifi_recheck.go
.r:
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rax
  ret

wj_revive:                      ; take Apple's Wi-Fi driver off the Broadcom card and start it again.
  push rbx                      ; CF if the card or the service does not come back
  push r12
  print `the driver is stuck, restarting it: `
  call flush
  bs LocateHandleBuffer,2,@w_pci,0,@wjnh,@wjhb
  test rax,rax
  jnz .fail
  xor ebx,ebx
.h:
  cmp rbx,[wjnh]
  jae .gone
  mov rax,[wjhb]
  mov r12,[rax+rbx*8]
  bs HandleProtocol,r12,@w_pci,@wjpci
  test rax,rax
  jnz .n
  mov qword [wjvid],0
  proto 48,[wjpci],2,0,1,@wjvid ; Pci.Read: vendor and device
  cmp word [wjvid],0x14E4
  je .found
.n:
  inc rbx
  jmp .h
.found:
  bs FreePool,[wjhb]
  bs DisconnectController,r12,0,0
  bs ConnectController,r12,0,0,1
  xor ebx,ebx                   ; its firmware loads in the background: up to 20 s for the service
.w:
  call wj_find
  jnc .ok
  cmp ebx,20
  jae .fail
  bs Stall,1000000
  inc ebx
  jmp .w
.gone:
  bs FreePool,[wjhb]
.fail:
  print `it did not come back. `
  stc
  jmp .r
.ok:
  clc
.r:
  pop r12
  pop rbx
  ret

wj_status:                      ; /wifi's first line: the network the card is on
  call wj_find
  jc .none
  call wj_info
  jc .not
  print `  `
  call .on
  print `\n`
  ret
.on:                            ; [wjout] -> Wi-Fi: on "name", channel, signal
  print `Wi-Fi: on "`
  call wj_putname
  print `", channel `
  mov eax,[wjout]
  call putdec
  print `, signal `
  movsx eax,word [wjout+72]
  test eax,eax
  jns .p
  neg eax
  push rax
  print `-`
  pop rax
.p:
  call putdec
  print ` dBm`
  ret
.not:
  print `  Wi-Fi: on no network\n`
  ret
.none:
  print `  Wi-Fi: no Apple Wi-Fi service\n`
  ret

wj_ioctl:                       ; ecx = chip command, edx = 1 to set, rsi = buffer, r8 = length (in and out)
  mov [wjcmd+12],cx             ; through the driver's raw command selector, family ...9FB2
  mov [wjcmd+14],dl
  mov byte [wjcmd+15],0         ; the main interface
  mov [wjbuf],rsi
  mov [wjlen],r8
  proto WJ_IOCTL,[wjif],@wjcmd,[wjbuf],[wjlen],0,0
  ret

cmd_scan:                       ; /scan: the access points of the saved network (all, if none saved)
  push rbx
  push r12
  push r13
  call wj_find
  jc .nosvc
  call wj_load
  jnc .named
  mov qword [wjn],0
.named:
  mov qword [wjsb],0
  bs AllocatePool,2,8192,@wjsb
  test rax,rax
  jnz .out
  mov rdi,[wjsb]                ; WLC_SCAN with only a name: the chip's defaults, that name only
  mov ecx,8192
  xor eax,eax
  rep stosb
  mov rdi,[wjsb]
  mov rcx,[wjn]
  mov [rdi],ecx
  lea rsi,[wjname]
  add rdi,4
  rep movsb
  mov ecx,50
  mov edx,1
  mov rsi,[wjsb]
  mov r8d,36
  call wj_ioctl
  test rax,rax
  jnz .err
  print `scanning`
  mov ebx,8                     ; 4 s
.w:
  print `.`
  call flush
  bs Stall,500000
  dec ebx
  jnz .w
  print `\n`
  mov rdi,[wjsb]                ; WLC_SCAN_RESULTS into the same buffer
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
  jnz .err
  call wj_info                  ; the one the card is on, to mark it
  jnc .on
  mov dword [wjout+40],0
  mov word [wjout+44],0
.on:
  mov r12,[wjsb]
  mov r13d,[r12+8]              ; count
  add r12,12                    ; the first wl_bss_info
  test r13d,r13d
  jnz .bss
  print `  no access point answered\n`
  jmp .roam
.bss:
  print `  `
  lea rsi,[r12+8]               ; BSSID
  mov ecx,6
  call putmac
  print `  channel `
  movzx eax,byte [r12+72]       ; chanspec: the channel in its low byte
  call putdec
  print `  signal `
  movsx eax,word [r12+78]
  test eax,eax
  jns .p
  neg eax
  push rax
  print `-`
  pop rax
.p:
  call putdec
  print ` dBm  "`
  movzx ecx,byte [r12+18]
  cmp ecx,32
  jbe .sl
  mov ecx,32
.sl:
  lea rsi,[r12+19]
  lea rdi,[wjtmp]
  rep movsb
  mov byte [rdi],0
  lea rsi,[wjtmp]
  call puts
  print `"`
  mov eax,[r12+8]               ; the one the card is on?
  cmp eax,[wjout+40]
  jne .nx
  mov ax,[r12+12]
  cmp ax,[wjout+44]
  jne .nx
  print `  <- on this one`
.nx:
  print `\n`
  mov eax,[r12+4]               ; length of this entry
  cmp eax,64
  jb .roam
  add r12,rax
  dec r13d
  jz .roam
  mov rax,r12                   ; still inside the buffer?
  sub rax,[wjsb]
  cmp rax,8192-128
  jb .bss
.roam:
  mov rdi,[wjsb]                ; WLC_GET_ROAM_TRIGGER, for the record
  mov dword [rdi],0
  mov dword [rdi+4],0
  mov ecx,54
  xor edx,edx
  mov rsi,[wjsb]
  mov r8d,8
  call wj_ioctl
  test rax,rax
  jnz .free
  print `  roams below `
  mov rax,[wjsb]
  mov eax,[rax]
  test eax,eax
  jns .q
  neg eax
  push rax
  print `-`
  pop rax
.q:
  call putdec
  print ` dBm\n`
  jmp .free
.err:
  print `the chip refused: `
  call putst
  print `\n`
.free:
  bs FreePool,[wjsb]
  jmp .out
.nosvc:
  print `no Apple Wi-Fi service on this machine\n`
.out:
  pop r13
  pop r12
  pop rbx
  ret

cmd_join:                       ; /join: the Wi-Fi network to join at every start
  print `Wi-Fi network name (nothing: forget the saved one): `
  lea rdi,[wjname]
  mov ecx,37
  xor edx,edx
  call readline
  mov [wjn],rax
  test rax,rax
  jz .forget
  print `password (nothing: an open network): `
  lea rdi,[wjpass]
  mov ecx,69
  mov edx,1                     ; not shown, so not in the log either
  call readline
  mov rcx,rax
  call wj_check
  jc .bad
%ifdef ARM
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
%else
  call wj_store
%endif
  jc .nowrite
  print `[kept on the stick in \\fumeos\\wifi; fumeos joins it at every start]\n`
  call wj_find
  jc .nosvc
  print `joining... `
  call flush
  call wj_join
  test rax,rax
  jnz .refused
  call wj_wait
  jc .noans
  print `joined; the address comes in a few seconds\n`
  ret
.forget:
  lea rsi,[p_wifi]
  call fdelete
  print `[no Wi-Fi network saved now; the firmware's boot menu joins as before]\n`
  ret
.bad:
  print `not kept: a name has 1 to 32 characters, a WPA2 password 8 to 64\n`
  ret
.nowrite:
  print `could not write \\fumeos\\wifi\n`
  ret
.nosvc:
  print `this machine has no Apple Wi-Fi service: fumeos cannot join by itself here\n`
  ret
.refused:
  print `refused: `
  call putst
  print `\n`
  ret
.noans:
  print `no answer in 20 s: is the name right, and the password?\n`
  ret

wj_cpz:                         ; rsi asciz -> rdi, then a newline; rdi past it
  mov al,[rsi]
  test al,al
  jz .e
  mov [rdi],al
  inc rsi
  inc rdi
  jmp wj_cpz
.e:
  mov byte [rdi],10
  inc rdi
  ret

p_wifi: db '\fumeos\wifi',0
g_a80211: guid 0x71B4903C,0x14EC,0x42C4,0xBDC6CE1449930E49  ; Apple's 802.11 service
g_wjoin:  guid 0x2B7682F6,0x4088,0x4C6E,0x90DC7A2C3B76583E  ; its join request
wjcmd:    guid 0xB4910A35,0x88C5,0x4328,0x90089FB200000000  ; the raw command family: command, set, interface
g_winfo:  guid 0x2AE26F3D,0x6258,0x4C4A,0xBC18ADF996FD9871  ; its info request

; ---- /test: what kind of program costs Apple's Wi-Fi driver its network ----
cmd_test:
  call wt_tss
  cmp byte [inbuf+6],'i'        ; /test idle: no program at all, Wi-Fi watched for 15 minutes
  je wt_idle
  cmp byte [inbuf+6],'s'        ; /test spin: fumeos itself busy for a minute, no program, no firmware calls
  je wt_spin
  cmp byte [inbuf+6],'l'        ; /test layers: what we swap in for a program, one part at a time
  je wt_layers
  cmp byte [inbuf+5],0
  je .all
  print `[/test, /test idle, /test spin or /test layers]\n`
  ret
.all:
%ifdef ARM
  print `\n[/test is for Intel Macs]\n`
  ret
%else
  push rbx
  push r12
  print `\nFour programs, about a minute each; Wi-Fi checked after every one. Keys end test 2 early: touch nothing.\n`
  call wj_find
  jc .none
  call wj_info
  jc .off
  xor r12d,r12d
.next:
  cmp r12d,4
  jae .done
  lea rax,[wt_names]
  movsxd rsi,dword [rax+r12*4]
  add rsi,rax
  call puts
  call log_sync
  lea rax,[wt_progs]
  movsxd rsi,dword [rax+r12*4]
  add rsi,rax
  mov rdi,[XBUF]
.cp:
  lodsb
  stosb
  test al,al
  jnz .cp
  mov qword [secs],300
  call assemble
  jc .asm
  test r12d,r12d                ; test 1 times itself with the TSC: its last qword, a minute of ticks
  jnz .run
  mov rax,[tschz]
  imul rax,rax,60
  mov rdx,[xbase]
  add rdx,[xsize]
  mov [rdx-8],rax
.run:
  call xrun
  print ` ended (`
  movzx eax,byte [xhow]
  call putdec
  print ` = 0 returned, 1 fault, 2 out of time); Wi-Fi: `
  call wj_info
  jc .lost
  print `still on\n`
  call log_sync
  inc r12d
  jmp .next
.lost:
  print `LOST\n`
  call log_sync
  call wifi_recheck
  jmp .r
.done:
  print `[all four ran and Wi-Fi survived]\n`
  call log_sync
  jmp .r
.asm:
  print `[the test program did not assemble]\n`
  jmp .r
.none:
  print `[no Apple Wi-Fi service on this machine]\n`
  jmp .r
.off:
  print `[Wi-Fi is not on a network now: nothing to test]\n`
.r:
  pop r12
  pop rbx
  ret

wt_names: dd wt_n1-wt_names,wt_n2-wt_names,wt_n4-wt_names,wt_n3-wt_names
wt_progs: dd wt_p1-wt_progs,wt_p2-wt_progs,wt_p4-wt_progs,wt_p3-wt_progs
wt_n1: db `  1: counting for a minute, no calls at all...`,0
wt_n2: db `  2: waiting for a key 50 ms at a time, 1200 times...`,0
wt_n4: db `  3: the firmware's Stall called straight from the program, 1 ms, 60000 times...`,0
wt_n3: db `  4: graphics: fill the screen and wait 16 ms, 2000 frames...`,0
wt_p1: db "0F31 48C1E220 4809D0 480305%dl 4889C1 :l F390 0F31 48C1E220 4809D0 4839C8 72!l B801000000 C3 :dl 0000000000000000",0
wt_p2: db "53 56 4883EC28 4C89D3 BEB0040000 :l B932000000 FF5308 FFCE 75!l B802000000 4883C428 5E 5B C3",0
wt_p4: db "53 56 4883EC28 488B5A60 BE60EA0000 :l B9E8030000 FF93F8000000 FFCE 75!l B804000000 4883C428 5E 5B C3",0
wt_p3: db "53 56 57 4883EC30 4C89D3 488B4260 488D0D%gop 31D2 4C8D442420 FF9040010000 "
       db "B901000000 FF5340 488B442420 488B4018 488B4818 48894C2420 488B4820 48C1E902 48894C2428 "
       db "BED0070000 :l 488B7C2420 488B4C2428 69C607050300 F3AB B910000000 FF5308 FFCE 75!l "
       db "B803000000 4883C430 5F 5E 5B C3 :gop DEA94290DC23384A96FB7ADED080516A",0
%endif

wt_idle:
  push rbx
  print `\nNo program: Wi-Fi checked every second for 15 minutes. Any key stops it.\n`
  call wj_find
  jc .none
  call wj_info
  jc .off
  xor ebx,ebx
.l:
  bs Stall,1000000
  inc ebx
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .stop
  call wj_info
  jc .lost
  mov eax,ebx                   ; a line a minute, sent on, so the log shows how long it held
  xor edx,edx
  mov ecx,60
  div ecx
  test edx,edx
  jnz .n
  print `  still on after `
  mov eax,ebx
  call putdec
  print ` s\n`
  call log_sync
.n:
  cmp ebx,900
  jb .l
  print `[Wi-Fi held for 15 minutes with no program running]\n`
  call log_sync
  jmp .r
.lost:
  print `  Wi-Fi LOST after `
  mov eax,ebx
  call putdec
  print ` s, with no program running\n`
  call log_sync
  call wifi_recheck
  jmp .r
.stop:
  print `[stopped after `
  mov eax,ebx
  call putdec
  print ` s; Wi-Fi still on]\n`
  jmp .r
.none:
  print `[no Apple Wi-Fi service on this machine]\n`
  jmp .r
.off:
  print `[Wi-Fi is not on a network now: nothing to test]\n`
.r:
  pop rbx
  ret

wt_tss:                         ; the firmware's task segment: the stacks the CPU takes on interrupts
%ifndef ARM
  push rbx
  sgdt [wjtmp]
  str ax
  movzx ebx,ax
  print `\n[firmware task register `
  mov eax,ebx
  call puthex16
  and ebx,-8
  jz .r
  movzx eax,word [wjtmp]
  cmp ebx,eax
  ja .r
  mov rsi,[wjtmp+2]
  add rsi,rbx                   ; its descriptor: base in bytes 2-4, 7 and 8-11
  movzx eax,word [rsi+2]
  movzx ecx,byte [rsi+4]
  shl ecx,16
  or eax,ecx
  movzx ecx,byte [rsi+7]
  shl ecx,24
  or eax,ecx
  mov ecx,[rsi+8]
  shl rcx,32
  or rax,rcx
  mov rbx,rax
  print `, segment at `
  mov rax,rbx
  call puthex64
  print `: rsp0 `
  mov rax,[rbx+4]
  call puthex64
  print ` ist1 `
  mov rax,[rbx+36]
  call puthex64
  print ` ist2 `
  mov rax,[rbx+44]
  call puthex64
.r:
  print `]\n`
  call log_sync
  pop rbx
%endif
  ret

wt_spin:
%ifdef ARM
  print `\n[/test is for Intel Macs]\n`
  ret
%else
  print `\nfumeos counts for a minute itself: no program, nothing of ours swapped in, no firmware calls...`
  call wj_find
  jc .none
  call wj_info
  jc .off
  rdtsc
  shl rdx,32
  or rax,rdx
  mov rcx,[tschz]
  imul rcx,rcx,60
  add rcx,rax
.l:
  pause
  rdtsc
  shl rdx,32
  or rax,rdx
  cmp rax,rcx
  jb .l
  print ` done; Wi-Fi: `
  call wj_info
  jc .lost
  print `still on\n`
  ret
.lost:
  print `LOST\n`
  jmp wifi_recheck
.none:
  print `\n[no Apple Wi-Fi service on this machine]\n`
  ret
.off:
  print `\n[Wi-Fi is not on a network now: nothing to test]\n`
  ret
%endif

wt_layers:                      ; a minute of counting under each part of a program's setup, added in turn
%ifdef ARM
  print `\n[/test is for Intel Macs]\n`
  ret
%else
  push rbx
  print `\nWhat in a program run costs the Wi-Fi, a minute each:\n`
  mov qword [wtsecs],60
  mov byte [wtnone],0
  call wj_find
  jc .none
  call wj_info
  jc .off
.go:
  movzx ebx,byte [xprot]
  mov byte [xprot],0
  ; Our task register cost Apple's driver the network; now it keeps its own. What else in a run?
  print `  1: our tables and interrupt table, Apple's task segment kept, no program...`
  cli
  call idt_build
  call prot_enter
  lidt [nidt]
  sti
  call wt_count
  cli
  lidt [oidt]
  call prot_leave
  sti
  call wt_check
  jc .r
  print `  2: a real program, counting, protection off...`
  lea rsi,[wt_p1]
  mov rdi,[XBUF]
.cp:
  lodsb
  stosb
  test al,al
  jnz .cp
  mov qword [secs],300
  call assemble
  jc .asm
  mov rax,[tschz]
  imul rax,[wtsecs]
  mov rdx,[xbase]
  add rdx,[xsize]
  mov [rdx-8],rax
%ifdef MARKS
  mov al,[noprot]
  push rax
  mov byte [noprot],1
%endif
  call xrun
%ifdef MARKS
  pop rax
  mov [noprot],al
%endif
  call wt_check
  jc .r
  print `[both held: the protected run itself is the cause]\n`
  jmp .r
.asm:
  print ` [did not assemble]\n`
  jmp .r
.r:
  mov [xprot],bl
  pop rbx
  ret
.none:                          ; still worth running, a second each: the switching itself is tested
  print `[no Apple Wi-Fi service on this machine: a second each, nothing checked]\n`
  mov qword [wtsecs],1
  mov byte [wtnone],1
  jmp .go
.off:
  print `[Wi-Fi is not on a network now: nothing to test]\n`
  pop rbx
  ret

wt_count:                       ; [wtsecs] of counting, no calls
  rdtsc
  shl rdx,32
  or rax,rdx
  mov rcx,[tschz]
  imul rcx,[wtsecs]
  add rcx,rax
.l:
  pause
  rdtsc
  shl rdx,32
  or rax,rdx
  cmp rax,rcx
  jb .l
  ret

wt_check:                       ; Wi-Fi after it: CF if lost
  cmp byte [wtnone],0
  je .ck
  print ` done\n`
  clc
  ret
.ck:
  print ` Wi-Fi: `
  call wj_info
  jc .lost
  print `still on\n`
  clc
  ret
.lost:
  print `LOST\n`
  call wifi_recheck
  stc
  ret
%endif

%ifndef ARM
wt_ftss:                        ; -> rsi = the firmware's task segment, 0 if none
  sgdt [wjtmp]
  str ax
  movzx ecx,ax
  xor esi,esi
  and ecx,-8
  jz .r
  movzx eax,word [wjtmp]
  cmp ecx,eax
  ja .r
  mov rsi,[wjtmp+2]
  add rsi,rcx
  movzx eax,word [rsi+2]
  movzx ecx,byte [rsi+4]
  shl ecx,16
  or eax,ecx
  movzx ecx,byte [rsi+7]
  shl ecx,24
  or eax,ecx
  mov ecx,[rsi+8]
  shl rcx,32
  or rax,rcx
  mov rsi,rax
.r:
  ret
%endif
