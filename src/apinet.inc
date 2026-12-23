; ---- the network for people and programs: /ipconfig, /ping, /curl and the services behind them ----
; One TCP connection at a time, on the same code the API is reached with. While [ugen] is set the
; host is [uhost], and http_do sends neither the API key nor anything else that is the API's.

user_on:                        ; [host] is now the user's
  mov rax,[host]
  mov [uwas],rax
  mov rax,[hostn]
  mov [uwas+8],rax
  mov eax,[hostip]
  mov [uwas+16],eax
  lea rax,[uhost]
  mov [host],rax
  mov rax,[uhostn]
  mov [hostn],rax
  mov dword [hostip],0
  mov byte [ugen],1
  ret

user_off:                       ; and the API's again
  mov rax,[uwas]
  mov [host],rax
  mov rax,[uwas+8]
  mov [hostn],rax
  mov eax,[uwas+16]
  mov [hostip],eax
  mov byte [ugen],0
  ret

ip_lit:                         ; rsi = asciz: eax = the address if it is a.b.c.d, else CF. Preserves rbx
  xor r8d,r8d
  xor r9d,r9d
.n:
  movzx eax,byte [rsi]
  sub eax,'0'
  cmp eax,9
  ja .no
  call atoi                     ; clobbers rdx
  cmp rax,255
  ja .no
  mov ecx,r9d
  shl eax,cl
  or r8d,eax
  add r9d,8
  movzx eax,byte [rsi]
  cmp r9d,32
  je .end
  inc rsi
  cmp al,'.'
  je .n
.no:
  stc
  ret
.end:
  test al,al
  jnz .no
  mov eax,r8d
  clc
  ret

user_resolve:                   ; [uhost], with user_on done -> [hostip]. CF on failure
  lea rsi,[uhost]
  call ip_lit
  jc resolve
  mov [hostip],eax
  clc
  ret

url_parse:                      ; rsi = a URL -> [uhost] [uhostn] [uport] [uhttp] [upath], rsi past it. CF: none
  mov byte [uhttp],0
  cmp dword [rsi],'http'
  jne url_host                  ; no scheme: https
  mov eax,[rsi+4]
  cmp eax,'s://'
  je .s
  and eax,0xFFFFFF
  cmp eax,'://'
  jne url_host
  mov byte [uhttp],1
  add rsi,7
  jmp url_host
.s:
  add rsi,8
url_host:                       ; the same from the host name on
  mov dword [uport],443
  cmp byte [uhttp],0
  je .p
  mov dword [uport],80
.p:
  lea rdi,[uhost]
  xor ecx,ecx
.h:
  movzx eax,byte [rsi]
  cmp al,'.'
  je .hk
  cmp al,'-'
  je .hk
  cmp al,'0'
  jb .he
  cmp al,'9'
  jbe .hk
  or al,0x20
  cmp al,'a'
  jb .he
  cmp al,'z'
  ja .he
.hk:
  mov [rdi+rcx],al
  inc rsi
  inc ecx
  cmp ecx,250
  jb .h
.bad:
  stc
  ret
.he:
  test ecx,ecx
  jz .bad
  mov byte [rdi+rcx],0
  mov [uhostn],rcx
  cmp byte [rsi],':'
  jne url_path
  inc rsi
  call atoi
  test rax,rax
  jz .bad
  cmp rax,65535
  ja .bad
  mov [uport],eax
url_path:                       ; rsi = from the path on
  lea rdi,[upath]
  mov byte [rdi],'/'
  mov ecx,1
  movzx eax,byte [rsi]
  cmp al,' '
  jbe .e
  cmp al,'#'
  je .frag
  cmp al,0x3F                   ; a question mark
  je .l
  cmp al,'/'
  jne .bad
  inc rsi
.l:
  movzx eax,byte [rsi]
  cmp al,' '
  jbe .e
  cmp al,126
  ja .bad
  cmp al,'#'
  je .frag
  mov [rdi+rcx],al
  inc rsi
  inc ecx
  cmp ecx,1000
  jb .l
.bad:
  stc
  ret
.frag:                          ; the browser's part
  inc rsi
  cmp byte [rsi],' '
  ja .frag
.e:
  mov byte [rdi+rcx],0
  clc
  ret

user_get:                       ; the URL parsed: fetched, redirects followed. rax as http_do's; body in RESP
  push rbx
  mov ebx,5
.go:
%ifndef ARM
  cmp byte [insvc],0            ; for a program: may it, this host too that we were sent on to?
  je .may
  lea rsi,[uhost]
  mov al,'n'
  call perm
  jnc .may
  call user_no
  jmp .f
.may:
%endif
  mov byte [uloc],0
  call user_on
  lea rsi,[upath]
  xor edi,edi
  xor ecx,ecx
  lea rdx,[sink_resp]
  call http_do
  push rax
  call user_off
  pop rax
  test rax,rax
  jnz .r
  mov ecx,[rdata]
  cmp ecx,301
  jb .r
  cmp ecx,303
  jbe .re
  cmp ecx,307
  je .re
  cmp ecx,308
  jne .r
.re:
  cmp byte [uloc],0
  je .r
  dec ebx
  js .many
  cmp byte [insvc],0
  jne .q
  print `[it sends us on to `
  lea rsi,[uloc]
  call puts
  print `]\n`
  call flush
.q:
  mov al,[uhttp]
  push rax
  lea rsi,[uloc]
  cmp byte [rsi],'/'
  jne .abs
  cmp byte [rsi+1],'/'
  je .host
  call url_path
  jmp .got
.host:
  add rsi,2
  call url_host
  jmp .got
.abs:
  cmp dword [rsi],'http'
  jne .odd
  call url_parse
.got:
  pop rax
  jc .badl
  test al,al                    ; from encrypted to not: no
  jnz .go
  cmp byte [uhttp],0
  je .go
  call .down
  jmp .f
.odd:
  pop rax
.badl:
  call .badloc
  jmp .f
.many:
  call .toomany
.f:
  mov eax,1
.r:
  pop rbx
  ret
.down:    nfail 'it sends us on to an unencrypted address'
.badloc:  nfail 'it sends us on to an address this cannot follow'
.toomany: nfail 'it keeps sending us on'

; ---- ICMP ----
own_icmp:                       ; rsi = IPv4 header, rdi = message, r8 = its length
  cmp r8,8
  jb .r
  cmp r8,1480
  ja .r
  cmp dword [mysta],0
  je .r
  push rsi
  push rdi
  push r8
  mov rsi,rdi
  mov rcx,r8
  xor eax,eax
  call csum
  pop r8
  pop rdi
  pop rsi
  cmp ax,0xFFFF
  jne .r
  movzx eax,byte [rdi]
  cmp eax,8
  je .echo
  test eax,eax
  je .reply
  cmp eax,3
  jne .r
  cmp r8,8+20+8                 ; not reachable: is it our question that is quoted?
  jb .r
  cmp dword [rdi+8+20],8
  jb .r
  mov eax,[rdi+8+20+4]
  cmp eax,[pgid]
  jne .r
  mov byte [pgok],2
  ret
.reply:
  mov eax,[rdi+4]
  cmp eax,[pgid]
  jne .r
  mov eax,[rsi+12]
  cmp eax,[pgip]
  jne .r
  cmp byte [pgok],0
  jne .r
  rdtsc
  shl rdx,32
  or rax,rdx
  mov [pgt1],rax
  mov byte [pgok],1
.r: ret
.echo:                          ; somebody asks whether we are here
  mov eax,[rsi+16]
  cmp eax,[mysta]
  jne .r
  push rbx
  push r12
  push r13
  mov rbx,rdi
  mov r12,r8
  mov r13d,[rsi+12]
  call tx_get
  lea rsi,[opkt+6]
  mov ax,0x0008
  call eth_hdr
  lea ecx,[r12+20]
  mov al,1
  mov edx,r13d
  mov r8d,[mysta]
  call ip_hdr
  push rdi
  mov rsi,rbx
  mov rcx,r12
  rep movsb
  pop rdi
  mov byte [rdi],0
  mov rcx,r12
  call icmp_sum
  lea rcx,[r12+34]
  call tx_send
  pop r13
  pop r12
  pop rbx
  ret

icmp_sum:                       ; rdi = message, rcx = length: its checksum filled in
  mov word [rdi+2],0
  push rdi
  mov rsi,rdi
  xor eax,eax
  call csum
  not eax
  pop rdi
  mov [rdi+2],ax
  ret

own_ping:                       ; eax = address, ecx = ms to wait -> rax = microseconds. CF: no answer
  push rbx
  push r12
  mov [pgip],eax
  mov ebx,ecx
  mov byte [pgok],0
  call own_resolve
  jc .no
  call tx_get
  lea rsi,[nhmac]
  mov ax,0x0008
  call eth_hdr
  mov ecx,20+8+32
  mov al,1
  mov edx,[pgip]
  mov r8d,[mysta]
  call ip_hdr
  mov dword [rdi],8
  add dword [pgid],0x01010000   ; another number each time
  mov eax,[pgid]
  mov [rdi+4],eax
  xor ecx,ecx
.fill:
  lea eax,[rcx+'a']
  mov [rdi+rcx+8],al
  inc ecx
  cmp ecx,32
  jb .fill
  mov ecx,40
  call icmp_sum
  rdtsc
  shl rdx,32
  or rax,rdx
  mov [pgt0],rax
  mov ecx,34+40
  call tx_send
  call own_ms
  lea r12,[rax+rbx]
.w:
  cmp byte [pgok],0
  jne .got
  call own_step
  jc .no
  call own_ms
  cmp rax,r12
  jb .w
.no:
  stc
  jmp .r
.got:
  cmp byte [pgok],1
  jne .no
  mov rax,[pgt1]
  sub rax,[pgt0]
  mov ecx,1000000
  mul rcx
  div qword [tschz]
  clc
.r:
  pop r12
  pop rbx
  ret

; ---- commands ----
wip:                            ; rsi = four bytes -> a.b.c.d at [wp]
  push rbx
  push r12
  mov r12,rsi
  xor ebx,ebx
.l:
  movzx eax,byte [r12+rbx]
  call wdec
  inc ebx
  cmp ebx,4
  je .r
  emit '.'
  jmp .l
.r:
  pop r12
  pop rbx
  ret

net_text:                       ; how this machine is on the network, as text at [wp]
  push rbx
  cmp dword [mysta],0
  je .noip
  emit 'address  '
  lea rsi,[mysta]
  call wip
  emit `\nmask     `
  lea rsi,[mymask]
  call wip
  emit `\nrouter   `
  lea rsi,[mygw]
  call wip
  jmp .dns
.noip:
  emit 'address  the firmware has it'
.dns:
  cmp dword [dnsip],0
  je .card
  emit `\nnames    `
  lea rsi,[dnsip]
  call wip
.card:
  cmp byte [own],0
  je .fw
  emit `\ncard     `
  xor ebx,ebx
.m:
  lea rax,[omac]
  movzx eax,byte [rax+rbx]
  mov rdi,[wp]
  lea rdx,[hexdig]
  mov ecx,eax
  shr ecx,4
  mov cl,[rdx+rcx]
  mov [rdi],cl
  and eax,15
  mov al,[rdx+rax]
  mov [rdi+1],al
  add qword [wp],2
  inc ebx
  cmp ebx,6
  je .md
  emit ':'
  jmp .m
.md:
%ifndef ARM
  cmp byte [bcmon],0
  je .snp
  emit `\nthrough  fumeos's own Wi-Fi driver and TCP/IP, on `
  lea rsi,[wjname]
  call wstr
  jmp .e
.snp:
%endif
  emit `\nthrough  the firmware's card driver and fumeos's own TCP/IP`
  jmp .e
.fw:
  emit `\nthrough  the firmware's TCP/IP`
.e:
  emit `\n`
  mov rax,[wp]
  mov byte [rax],0
  pop rbx
  ret

cmd_ipconfig:
  push qword [wp]
  mov rax,[RESP]
  mov [wp],rax
  call net_text
  pop qword [wp]
  mov rsi,[RESP]
  call puts
  jmp flush

ping_ms:                        ; rax = microseconds: as 12.3
  xor edx,edx
  mov ecx,100
  div rcx
  xor edx,edx
  mov ecx,10
  div rcx
  push rdx
  call putdec
  print `.`
  pop rax
  jmp putdec

cmd_ping:                       ; rsi = who
  push rbx
  push r12
  push r13
  mov byte [uhttp],0
  call url_host
  jc .usage
  cmp byte [own],0
  jne .own
  print `[/ping needs fumeos's own TCP/IP: /net own turns it on]\n`
  jmp .r
.own:
%ifndef ARM
  cmp byte [bcmon],0
  je .up
  call bcm_quick
.up:
%endif
  call user_on
  call user_resolve
  mov eax,[hostip]
  mov r12d,eax
  call user_off                 ; only moves: CF stays
  jc .fail
  mov [pgto],r12d
  print `ping `
  lea rsi,[uhost]
  call puts
  print ` (`
  lea rsi,[pgto]
  call putip
  print `)\n`
  call flush
  xor ebx,ebx
  xor r13d,r13d
.l:
  mov eax,r12d
  mov ecx,2000
  call own_ping
  jc .none
  inc r13d
  push rax
  print `  answered after `
  pop rax
  call ping_ms
  print ` ms\n`
  jmp .n
.none:
  cmp word [keystroke],23
  je .esc
  cmp byte [pgok],2
  je .unr
  print `  no answer\n`
  jmp .n
.unr:
  print `  not reachable, says a router on the way\n`
.n:
  call flush
  inc ebx
  cmp ebx,4
  je .sum
  call own_ms                   ; a second between them, frames still taken
  push rax
.pause:
  call own_step
  jc .esc1
  call own_ms
  mov rcx,[rsp]
  add rcx,1000
  cmp rax,rcx
  jb .pause
  pop rax
  jmp .l
.esc1:
  pop rax
.esc:
  mov word [keystroke],0
.sum:
  mov eax,r13d
  call putdec
  print ` of `
  mov eax,ebx
  call putdec
  print ` answered\n`
  jmp .r
.fail:
  call user_why
  jmp .r
.usage:
  print `/ping HOST: is it there, and how far away? A name or an address\n`
.r:
  call flush
  pop r13
  pop r12
  pop rbx
  ret

user_why:                       ; [neterr], for a person
  print `failed: `
  mov rsi,[neterr]
  test rsi,rsi
  jz .n
  call puts
.n:
  print `\n`
  ret

cmd_curl:                       ; rsi = URL [NAME]
  push rbx
  push r12
  call url_parse
  jc .usage
.sp:
  lodsb
  cmp al,' '
  je .sp
  dec rsi
  mov rbx,rsi                   ; a document to keep it in, or nothing
  cmp byte [rbx],0
  je .go
  call mkdoc
  jc .usage
.go:
  mov qword [ntries],0
  call user_get
  test rax,rax
  jnz .fail
  print `HTTP `
  mov eax,[rdata]
  call putdec
  print `, `
  mov eax,[respn]
  call putdec
  print ` bytes`
  cmp qword [respn],RESP_SIZE-8
  jb .all
  print ` (the rest is cut off)`
.all:
  print `\n`
  cmp byte [rbx],0
  je .show
  mov rsi,rbx
  call mkdoc
  lea rsi,[p_docs]
  call mkdir
  lea rsi,[apath]
  mov rdi,[RESP]
  mov rcx,[respn]
  call fwrite
  jc .nosave
%ifndef ARM
  call doc_obj                  ; the user's now, whichever program made it
  call alw_disown
%endif
  print `saved as the document `
  mov rsi,rbx
  call puts
  print `\n`
  jmp .r
.nosave:
  print `could not write it to the stick\n`
  jmp .r
.show:
  mov r12,[respn]
  test r12,r12
  jz .r
  mov rdi,[RESP]                ; text?
  mov rcx,r12
  xor eax,eax
  repne scasb
  je .bin
  cmp r12,16000
  jbe .fits
  mov r12d,16000
.fits:
  mov rsi,[RESP]
  mov byte [rsi+r12],0
.c:
  movzx eax,byte [rsi]
  test al,al
  jz .ce
  cmp al,10
  je .o
  cmp al,9
  je .tab
  cmp al,' '
  jae .o
  inc rsi                       ; other controls could play tricks with the console
  jmp .c
.tab:
  mov byte [rsi],' '
.o:
  call uchar
  call outc
  jmp .c
.ce:
  print `\n`
  cmp qword [respn],16000
  jbe .r
  print `[the first 16000 bytes; /curl URL NAME saves all of it as a document]\n`
  jmp .r
.bin:
  print `[not text; /curl URL NAME saves it as a document]\n`
  jmp .r
.fail:
  call user_why
  jmp .r
.usage:
  print `/curl URL: fetch it and show it. /curl URL NAME: save it as the document NAME.\n`
  print `https is used where the URL does not say; NAME is 1-40 of A-Z a-z 0-9 . - _\n`
.r:
  call flush
  pop r12
  pop rbx
  ret

; ---- the services ----
net_in:                         ; a service that uses the network: nothing on the screen, keys left alone,
  push rax                      ; and as sv_key, in the firmware's own world. Preserves all
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
  call flush
  mov byte [insvc],1
  mov byte [muted],1
  mov byte [nquiet],1
  mov dword [nqwait],10
%ifndef ARM
  pushfq
  pop qword [nsfl]
  cli
  call prot_leave
  lidt [oidt]
  sti
%endif
  jmp net_out.r

net_out:                        ; preserves all
  push rax
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
  call flush
%ifndef ARM
  cli
  call prot_enter
  lidt [nidt]
  push qword [nsfl]
  popfq
%endif
  mov byte [nquiet],0
  mov byte [muted],0
  mov byte [insvc],0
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

svc_late:                       ; in a service, and the program is to stop: CF. Preserves all but rax, rdx
  cmp byte [insvc],0
  je .no
  cmp byte [xkill],0
  jne .y
  cmp byte [xstop],0
  jne .y
  rdtsc
  shl rdx,32
  or rax,rdx
  cmp rax,[xdeadline]
  jae .y
.no:
  clc
  ret
.y:
  stc
  ret

user_close:                     ; the program's connection, if there is one
  cmp byte [uopen],0
  je .r
  mov byte [uopen],0
  call tcp_close
.r: ret

service sv_netinfo              ; rcx = buffer, rdx = room (>= 400) -> rax = length of the text
  ckw rcx,rdx
  jc svc_bad
  mov rbx,rcx
  push qword [wp]
  mov rax,[RESP]
  mov [wp],rax
  mov r12,rdx
  call net_text
  mov rcx,[wp]
  pop qword [wp]
  mov rsi,[RESP]
  sub rcx,rsi
  jmp svc_text

svc_text:                       ; rsi, rcx = text, rbx = the program's buffer, r12 = its room: over, and out
  test r12,r12
  jz .z
  dec r12
  cmp rcx,r12
  jbe .f
  mov rcx,r12
.f:
  mov rax,rcx
  mov rdi,rbx
  rep movsb
  mov byte [rdi],0
  jmp svc_ret
.z:
  xor eax,eax
  jmp svc_ret

service sv_neterr               ; rcx = buffer, rdx = room -> rax = length: why the last call failed
  ckw rcx,rdx
  jc svc_bad
  mov rbx,rcx
  mov r12,rdx
  mov rsi,[neterr]
  xor ecx,ecx
  test rsi,rsi
  jz .n
.l:
  cmp byte [rsi+rcx],0
  je .n
  inc rcx
  jmp .l
.n:
  jmp svc_text

service sv_resolve              ; rcx = name -> eax = its IPv4 address as in memory, 0 if none
  xor eax,eax
  ckz rcx
  jc svc_ret
  mov rsi,rcx
  call net_in
  call user_close
  xor ebx,ebx
  mov byte [uhttp],0
  call url_host
  jc .r
%ifndef ARM
  lea rsi,[uhost]
  mov al,'n'
  call perm
  jc .denied
%endif
  call user_on
  call user_resolve
  jc .n
  mov ebx,[hostip]
%ifndef ARM
  mov [okip],ebx                ; /ping's: no second question for the same machine
%endif
.n:
  call user_off
.r:
  call net_out
  mov eax,ebx
  jmp svc_ret
%ifndef ARM
.denied:
  call user_no
  jmp .r
%endif

service sv_ping                 ; ecx = IPv4 address, rdx = ms to wait -> rax = microseconds, -1 no answer
  mov eax,ecx
  mov ecx,edx
  or rbx,-1
  call net_in
  cmp byte [own],0
  je .r
%ifndef ARM
  cmp eax,[okip]
  je .ok
  push rax
  push rcx
  call ip_obj
  mov al,'n'
  call perm
  pop rcx
  pop rax
  jc .denied
.ok:
%endif
  call own_ping
  jc .r
  mov rbx,rax
.r:
  call net_out
  mov rax,rbx
  jmp svc_ret
%ifndef ARM
.denied:
  call user_no
  jmp .r
%endif

service sv_connect              ; rcx = name, rdx = port, r8 = 1 for TLS -> rax = 0, -1 failed
  ckz rcx
  jc svc_bad
  mov rsi,rcx
  mov r12,rdx
  mov rdi,r8
  or rbx,-1
  call net_in
  call user_close
  xor eax,eax
  test rdi,rdi
  jnz .tls
  inc eax
.tls:
  mov [uhttp],al
  call url_host
  jc .bad
  lea rax,[r12-1]
  cmp rax,65534
  ja .bad
  mov [uport],r12d
%ifndef ARM
  lea rsi,[uhost]
  mov al,'n'
  call perm
  jc .denied
%endif
  call user_on
  call user_resolve
  jc .no
  mov qword [uleft],0
  cmp byte [uhttp],0
  jne .plain
  call tls_open
  jmp .o
.plain:
  mov eax,[hostip]
  mov ecx,[uport]
  call tcp_open
.o:
  jc .no
  mov byte [uopen],1
  xor ebx,ebx
  jmp .off
.no:
  call tcp_close
.off:
  call user_off
  jmp .r
.bad:
  call .badname
.r:
  call net_out
  mov rax,rbx
  jmp svc_ret
%ifndef ARM
.denied:
  call user_no
  jmp .r
%endif
.badname: nfail 'not a host name and port'
%ifndef ARM
user_no: nfail 'the person at the keyboard said no to this host'
%endif

service sv_send                 ; rcx = data, rdx = length -> rax = 0, -1 failed
  ckr rcx,rdx
  jc svc_bad
  mov rsi,rcx
  mov rcx,rdx
  or rbx,-1
  cmp byte [uopen],0
  je .out
  test rcx,rcx
  jz .z
  call net_in
  cmp byte [uhttp],0
  jne .plain
  mov al,23
  call tls_send
  jmp .s
.plain:
  call tcp_send
.s:
  jc .n
  xor ebx,ebx
.n:
  call net_out
  jmp .out
.z:
  xor ebx,ebx
.out:
  mov rax,rbx
  jmp svc_ret

service sv_recv                 ; rcx = buffer, rdx = room, r8 = ms -> rax = bytes, 0 closed, -1 none yet, -2 failed
  ckw rcx,rdx
  jc svc_bad
  mov rdi,rcx
  mov r12,rdx
  mov rbx,-2
  cmp byte [uopen],0
  je .out
  test r12,r12
  jz .out
  call net_in
  mov [rxwait],r8
  mov byte [ntout],0
  mov byte [nclosed],0
  push rdi
  cmp byte [uhttp],0
  jne .plain
.more:
  cmp qword [uleft],0
  jne .have
  call tls_next
  jc .end
  cmp al,22                     ; session tickets
  je .more
  cmp al,23
  jne .fail
  mov [uat],rsi
  mov [uleft],rcx
  jmp .more
.have:
  pop rdi
  mov rcx,[uleft]
  cmp rcx,r12
  jbe .c1
  mov rcx,r12
.c1:
  mov rbx,rcx
  mov rsi,[uat]
  rep movsb
  mov [uat],rsi
  sub [uleft],rbx
  jmp .r
.plain:
  mov ecx,1
  call rx_need
  jc .end
  pop rdi
  mov rcx,[rxn]
  cmp rcx,r12
  jbe .c2
  mov rcx,r12
.c2:
  mov rbx,rcx
  lea rsi,[rxb]
  rep movsb
  mov rcx,rbx
  call rx_drop
  jmp .r
.end:
  or rbx,-1
  cmp byte [ntout],0
  jne .p
  mov rbx,-2
  cmp byte [nclosed],0
  je .p
  xor ebx,ebx
  jmp .p
.fail:
  mov rbx,-2
.p:
  pop rdi
.r:
  mov qword [rxwait],RXWAIT
  call net_out
.out:
  mov rax,rbx
  jmp svc_ret

service sv_close
  call net_in
  call user_close
  call net_out
  xor eax,eax
  jmp svc_ret

service sv_get                  ; rcx = URL, rdx = buffer, r8 = room -> rax = bytes, -1 failed; rdx = HTTP status
  ckz rcx
  jc svc_bad
  ckw rdx,r8
  jc svc_bad
  mov rsi,rcx
  mov rdi,rdx
  mov r12,r8
  or rbx,-1
  call net_in
  call user_close
  mov dword [rdata],0
  push rdi
  call url_parse
  jc .bad
  call user_get
  pop rdi
  test rax,rax
  jnz .r
  mov rcx,[respn]
  cmp rcx,r12
  jbe .f
  mov rcx,r12
.f:
  mov rbx,rcx
  mov rsi,[RESP]
  rep movsb
  jmp .r
.bad:
  pop rdi
  call .badurl
.r:
  call net_out
  mov rax,rbx
  mov edx,[rdata]
%ifndef ARM
  mov [xrdx],rdx                ; the way back to the program clears the registers
%endif
  jmp svc_ret
.badurl: nfail 'not a URL this can use'
