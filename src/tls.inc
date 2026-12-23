; ---- TLS 1.3 client: TLS_CHACHA20_POLY1305_SHA256, X25519, ECDSA certificates ----
; The whole handshake is kept in tb and hashed in one go wherever a transcript hash is due.
; Key block: key[32] iv[12] pad[4] seq[8]

random:                         ; rdi: 32 bytes. CF if the machine has no entropy source.
  push rbx
%ifdef ARM
  jmp .fw
%else
  push rdi
  mov eax,1
  cpuid
  pop rdi
  bt ecx,30
  jnc .fw
  mov ebx,4
.q:
  mov ecx,32
.try:
  rdrand rax
  jnc .again
  lea rdx,[rax+1]               ; all ones or zero: the known failure mode of broken parts
  cmp rdx,1
  ja .good
.again:
  dec ecx
  jnz .try
  sub rbx,4                     ; back to the start
  lea rdi,[rdi+rbx*8]
  jmp .fw
.good:
  stosq
  dec ebx
  jnz .q
  pop rbx
  clc
  ret
%endif
.fw:
  mov rbx,rdi
  bs LocateProtocol,@g_rng,0,@rngp
  test rax,rax
  jnz .none
  proto GetRNG,[rngp],0,32,rbx
  test rax,rax
  jnz .none
  pop rbx
  clc
  ret
.none:
%ifdef ARM                      ; no RNG protocol (U-Boot on a Mac): hash the jitter of the timer
  push r12
  push r13
  mov r12,rbx
  lea rdi,[jbuf]
  mov r13d,4096
.j:
  rdtsc
  mov ecx,eax
  and ecx,63
.spin:
  dec ecx
  jns .spin
  rdtsc
  stosw
  dec r13d
  jnz .j
  lea rsi,[jbuf]
  mov ecx,8192
  mov rdi,r12
  call sha256
  pop r13
  pop r12
  pop rbx
  clc
  ret
%else
  pop rbx
  nfail 'no random number source (RDRAND or EFI_RNG_PROTOCOL)'
%endif

setkey:                         ; r8 = traffic secret, rdi = key block
  push rbx
  mov rbx,rdi
  str_rsi 'key'
  xor r9d,r9d
  mov ecx,32
  push r8
  call label
  pop r8
  str_rsi 'iv'
  xor r9d,r9d
  mov ecx,12
  lea rdi,[rbx+32]
  call label
  mov qword [rbx+48],0
  pop rbx
  ret

nonce:                          ; rbx = key block -> r8 key, r9 nonce; advances the sequence
  mov rax,[rbx+48]
  inc qword [rbx+48]
  bswap rax
  mov edx,[rbx+32]
  mov [nn],edx
  xor rax,[rbx+36]
  mov [nn+4],rax
  mov r8,rbx
  lea r9,[nn]
  ret

tls_send:                       ; rsi, rcx, al = content type. CF on failure.
  push rbx
  push r12
  push r13
  push r14
  mov r12,rsi
  mov r13,rcx
  mov r14d,eax
.rec:
  mov ecx,16384
  cmp r13,rcx
  cmovb rcx,r13
  sub r13,rcx
  lea rdi,[txb]
  mov dword [rdi],0x00030317
  lea eax,[rcx+17]
  mov [rdi+4],al
  mov [rdi+3],ah
  add rdi,5
  mov rsi,r12
  push rcx
  rep movsb
  pop rcx
  mov r12,rsi
  mov al,r14b
  stosb
  inc rcx
  push rcx
  push rdi
  lea rbx,[txk]
  call nonce
  lea rsi,[txb+5]
  call cxor
  pop rbx                       ; where the tag goes
  pop rcx
  lea rdi,[txb]
  lea rsi,[txb+5]
  push rcx
  call atag
  pop rcx
  mov rax,[po_tag]
  mov [rbx],rax
  mov rax,[po_tag+8]
  mov [rbx+8],rax
  lea rsi,[txb]
  add rcx,21
  call tcp_send
  jc .r
  test r13,r13
  jnz .rec
.r:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

tls_next:                       ; next record -> al type, rsi, rcx. CF on error or end.
  push rbx
.again:
  mov rcx,[rxrec]
  mov qword [rxrec],0
  call rx_drop
  mov ecx,5
  call rx_need
  jc .r
  movzx ebx,word [rxb+3]
  xchg bl,bh
  cmp ebx,16640
  ja .proto
  lea rcx,[rbx+5]
  call rx_need
  jc .r                         ; nothing taken: this can be called again
  lea rcx,[rbx+5]
  mov [rxrec],rcx
  mov al,[rxb]
  lea rsi,[rxb+5]
  mov rcx,rbx
  cmp al,20                     ; compatibility change_cipher_spec
  je .again
  cmp byte [rxenc],0
  je .type
  cmp al,23
  jne .proto
  sub rcx,16
  jbe .proto
  push rcx
  lea rbx,[rxk]
  call nonce
  push r8
  lea rdi,[rxb]
  call atag
  pop r8
  mov rcx,[rsp]
  lea rsi,[rxb+5]
  mov rax,[rsi+rcx]
  xor rax,[po_tag]
  mov rdx,[rsi+rcx+8]
  xor rdx,[po_tag+8]
  or rax,rdx
  jnz .mac
  lea r9,[nn]
  call cxor
  pop rcx
  lea rsi,[rxb+5]
.pad:
  sub rcx,1
  jb .proto
  mov al,[rsi+rcx]
  test al,al
  jz .pad
.type:
  cmp al,21
  je .alert
  clc
.r:
  pop rbx
  ret
.mac:
  pop rcx
  pop rbx
  nsoft 'a TLS record failed authentication'
.proto:
  pop rbx
  nsoft 'unexpected TLS data'
.alert:
  pop rbx
  cmp rcx,2
  jb .al1
  cmp byte [rsi+1],0
  je tcp_lost                   ; close_notify before the response was complete
.al1:
  nsoft 'the server sent a TLS alert'

hs_next:                        ; next handshake message -> al type, rsi body, rcx length
  mov rdx,[tn]                  ; it stays in tb; [tp] moves past it
  sub rdx,[tp]
  lea rsi,[tb]
  add rsi,[tp]
  cmp rdx,4
  jb .more
  mov ecx,[rsi]
  bswap ecx
  and ecx,0xFFFFFF
  sub rdx,4
  cmp rdx,rcx
  jb .more
  mov al,[rsi]
  add rsi,4
  lea rdx,[rcx+4]
  add [tp],rdx
  clc
  ret
.more:
  call tls_next
  jc .r
  cmp al,22
  jne .unexp
  mov rdx,[tn]
  add rdx,rcx
  cmp rdx,TB_SIZE
  ja .big
  lea rdi,[tb]
  add rdi,[tn]
  mov [tn],rdx
  rep movsb
  jmp hs_next
.unexp:
  nfail 'unexpected TLS data'
.big:
  nfail 'oversized TLS handshake'
.r: ret

thash:                          ; hash of the transcript up to [tp] -> th
  lea rsi,[tb]
  mov rcx,[tp]
  lea rdi,[th]
  jmp sha256

derive:                         ; r8 secret, rsi label, rdi out; context = th
  lea rdx,[th]
  mov r9d,32
  mov ecx,32
  jmp label

tls_open:                       ; connect to [hostip] and authenticate it. CF on failure.
  push rbx
  mov eax,[hostip]
  mov ecx,PORT
  cmp byte [ugen],0
  je .std
  mov ecx,[uport]
.std:
  call tcp_open
  jc .ret
  xor eax,eax
  mov [rxrec],rax
  mov [rxenc],rax
  lea rdi,[eph]
  call random
  jc .ret
  lea rdi,[rnd]
  call random
  jc .ret
  ; ClientHello
  lea rsi,[hello]
  lea rdi,[tb]
  mov ecx,hello_len
  rep movsb
  mov rcx,[hostn]               ; server_name last: the host differs by provider
  xor eax,eax
  mov [rdi],eax
  mov [rdi+4],eax
  lea eax,[rcx+5]
  mov [rdi+3],al
  sub eax,2
  mov [rdi+5],al
  sub eax,3
  mov [rdi+8],al
  add rdi,9
  mov rsi,[host]
  rep movsb
  mov [tn],rdi
  lea rdx,[tb]
  sub [tn],rdx
  mov rax,[tn]
  sub eax,4
  mov [rdx+3],al
  mov [rdx+2],ah
  lea rdx,[tb+hello_x-hello]
  mov rax,rdi
  sub rax,rdx
  mov [rdx-1],al
  mov [rdx-2],ah
  lea rsi,[rnd]
  lea rdi,[tb+hello_rnd-hello]
  mov ecx,4
  rep movsq
  lea rdi,[tb+hello_key-hello]
  lea rsi,[eph]
  lea rdx,[nine]
  call x25519
  mov rax,[tn]
  mov [tp],rax
  lea rdi,[txb]
  mov dword [rdi],0x00010316
  mov [rdi+4],al
  mov [rdi+3],ah
  add rdi,5
  lea rsi,[tb]
  mov rcx,rax
  rep movsb
  lea rsi,[txb]
  lea rcx,[rax+5]
  call tcp_send
  jc .ret

  ; ServerHello
  call hs_next
  jc .ret
  cmp al,2
  jne .bad
  cmp rcx,40
  jb .bad
  mov rax,[hrr]
  cmp rax,[rsi+2]
  je .bad                       ; HelloRetryRequest: it does not want X25519
  lea r10,[rsi+rcx]
  movzx eax,byte [rsi+34]
  lea rsi,[rsi+rax+35]
  lea rax,[rsi+5]
  cmp rax,r10
  ja .bad
  cmp word [rsi],0x0313         ; the one suite we offered
  jne .bad
  add rsi,5
  xor ebx,ebx                   ; bit 0: version seen, bit 1: key seen
.ext:
  lea rax,[rsi+4]
  cmp rax,r10
  ja .exts
  movzx ecx,word [rsi+2]
  xchg cl,ch
  lea rdx,[rax+rcx]
  cmp rdx,r10
  ja .bad
  cmp word [rsi],0x2B00
  jne .e1
  cmp ecx,2
  jne .bad
  cmp word [rax],0x0403
  jne .bad
  or ebx,1
.e1:
  cmp word [rsi],0x3300
  jne .e2
  cmp ecx,36
  jne .bad
  cmp dword [rax],0x20001D00
  jne .bad
  or ebx,2
  push rdx
  lea rsi,[rax+4]
  lea rdi,[peer]
  mov ecx,4
  rep movsq
  pop rdx
.e2:
  mov rsi,rdx
  jmp .ext
.exts:
  cmp ebx,3
  jne .bad
  mov rax,[tn]
  cmp rax,[tp]
  jne .bad                      ; nothing may follow ServerHello in the clear
  call thash
  lea rdi,[shared]
  lea rsi,[eph]
  lea rdx,[peer]
  call x25519
  mov rax,[shared]
  or rax,[shared+8]
  or rax,[shared+16]
  or rax,[shared+24]
  jz .bad
  xor eax,eax
  lea rdi,[eph]
  mov ecx,4
  rep stosq

  ; key schedule
  lea r8,[zero32]
  lea rsi,[zero32]
  call .extract                 ; early secret
  call .next
  lea rsi,[shared]
  call .extract                 ; handshake secret
  lea r8,[sec]
  str_rsi 's hs traffic'
  lea rdi,[s_hs]
  call derive
  lea r8,[sec]
  str_rsi 'c hs traffic'
  lea rdi,[c_hs]
  call derive
  call .next
  lea rsi,[zero32]
  call .extract                 ; master secret
  lea r8,[s_hs]
  lea rdi,[rxk]
  call setkey
  lea r8,[c_hs]
  lea rdi,[txk]
  call setkey
  mov byte [rxenc],1

  call hs_next                  ; EncryptedExtensions: nothing we asked for
  jc .ret
  cmp al,8
  jne .bad
  call hs_next
  jc .ret
  cmp al,11
  jne .bad
  call chain                    ; Certificate
  jc .ret
  call thash
  call hs_next
  jc .ret
  cmp al,15
  jne .bad
  ; CertificateVerify: the server holds the key its certificate names
  cmp rcx,8
  jb .bad
  mov eax,[leaf+C_CURVE]
  mov dx,[rsi+2]
  xchg dl,dh
  movzx r8d,dx
  lea rdx,[r8+4]
  cmp rdx,rcx
  jne .bad
  lea rdx,[rsi+4]
  cmp word [rsi],0x0304         ; ecdsa_secp256r1_sha256
  jne .cv3
  test eax,eax
  jnz .bad
  jmp .cvh
.cv3:
  cmp word [rsi],0x0305         ; ecdsa_secp384r1_sha384
  jne .bad
  cmp eax,1
  jne .bad
.cvh:
  push rdx
  push r8
  lea rdi,[cvbuf]
  mov al,' '
  mov ecx,64
  rep stosb
  lea rsi,[cvstr]
  mov ecx,34
  rep movsb
  lea rsi,[th]
  mov ecx,4
  rep movsq
  lea rsi,[cvbuf]
  mov ecx,130
  lea rdi,[dg]
  mov ebx,32
  cmp dword [leaf+C_CURVE],0
  jne .cv384
  call sha256
  jmp .cvv
.cv384:
  mov ebx,48
  call sha384
.cvv:
  pop r8
  pop rdx
  mov ecx,ebx
  lea rsi,[dg]
  mov rdi,[leaf+C_PUB]
  mov eax,[leaf+C_CURVE]
  call ecdsa
  jc .sig

  call thash                    ; server Finished
  lea rdi,[s_hs]
  call .finkey
  call hs_next
  jc .ret
  cmp al,20
  jne .bad
  cmp rcx,32
  jne .bad
  lea rdi,[fin+4]
  call eq32
  jne .sig
  mov rax,[tn]
  cmp rax,[tp]
  jne .bad

  call thash                    ; application keys, then our Finished under the old ones
  lea r8,[sec]
  str_rsi 's ap traffic'
  lea rdi,[s_ap]
  call derive
  lea r8,[sec]
  str_rsi 'c ap traffic'
  lea rdi,[c_ap]
  call derive
  lea rdi,[c_hs]
  call .finkey
  mov dword [fin],0x20000014
  lea rsi,[fin]
  mov ecx,36
  mov al,22
  call tls_send
  jc .ret
  lea r8,[s_ap]
  lea rdi,[rxk]
  call setkey
  lea r8,[c_ap]
  lea rdi,[txk]
  call setkey
  clc
.ret:
  pop rbx
  ret
.bad:
  pop rbx
  nfail 'the server did not complete a TLS 1.3 handshake we support'
.sig:
  pop rbx
  nfail 'the server failed to prove its identity'

.extract:                       ; sec = HKDF-Extract(salt = sec or r8, ikm = rsi)
  mov ecx,32
  lea rdi,[sec]
  jmp hmac
.next:                          ; sec, r8 = Derive-Secret(sec, "derived", "")
  lea r8,[sec]
  str_rsi 'derived'
  lea rdx,[empty_hash]
  mov r9d,32
  mov ecx,32
  lea rdi,[sec]
  call label
  lea r8,[sec]
  ret
.finkey:                        ; rdi = traffic secret; fin+4 = HMAC(finished key, th)
  mov r8,rdi
  str_rsi 'finished'
  xor r9d,r9d
  mov ecx,32
  lea rdi,[fkey]
  call label
  lea r8,[fkey]
  lea rsi,[th]
  mov ecx,32
  lea rdi,[fin+4]
  jmp hmac

eq32:                           ; ZF if 32 bytes at rsi and rdi match; no early exit
  mov rax,[rsi]
  xor rax,[rdi]
  mov rdx,[rsi+8]
  xor rdx,[rdi+8]
  or rax,rdx
  mov rdx,[rsi+16]
  xor rdx,[rdi+16]
  or rax,rdx
  mov rdx,[rsi+24]
  xor rdx,[rdi+24]
  or rax,rdx
  ret

; ---- certificates ----
; Accepted chain: leaf (names the host) <- one intermediate <- a pinned P-384 root key.
; For /curl and programs, up to four intermediates, and the roots in web-roots.bin as well.
chain:                          ; rsi,rcx = Certificate message body. CF with reason on rejection.
  push rbx
  push r12
  lea r12,[rsi+rcx]
  cmp rcx,8
  jb .bad
  add rsi,4                     ; empty context, list length
  ; validity is judged by the machine's clock
  push rsi
  rt GetTime,@etime,0
  pop rsi
  movzx eax,word [etime]
  lea rdi,[now]
  mov ecx,1000
  call .digits
  movzx eax,byte [etime+2]
  call .two
  movzx eax,byte [etime+3]
  call .two
  movzx eax,byte [etime+4]
  call .two
  movzx eax,byte [etime+5]
  call .two
  movzx eax,byte [etime+6]
  call .two
  push rsi                      ; a clock behind the day fumeos was built is wrong for sure
  lea rsi,[now]                 ; (a Mac's firmware clock can be far behind): use that day
  lea rdi,[builtat]
  mov ecx,14
.ck:
  movzx eax,byte [rsi]
  movzx edx,byte [rdi]
  cmp eax,edx
  jb .behind
  ja .clockok
  inc rsi
  inc rdi
  dec ecx
  jnz .ck
  jmp .clockok
.behind:
  cmp qword [clockwarn],0
  jne .usebuilt
  mov qword [clockwarn],1
  print `[this machine's clock says `
  lea rsi,[now]
  mov ecx,8
.cw:
  movzx eax,byte [rsi]
  call outc
  inc rsi
  dec ecx
  jnz .cw
  print `, before fumeos was built; certificates are checked against the build date]\n`
.usebuilt:
  lea rsi,[builtat]
  lea rdi,[now]
  mov ecx,14
.cp:
  movzx eax,byte [rsi]
  mov [rdi],al
  inc rsi
  inc rdi
  dec ecx
  jnz .cp
.clockok:
  pop rsi

  lea rdi,[leaf]
  call .one
  jc .out
  call hostmatch
  jc .name
  lea rdi,[inter]
  call .one
  jc .out
  mov [cnext],rsi
  mov dword [cdepth],0
  lea rdi,[inter]
  xor ecx,ecx
  call cacheck                  ; whoever signs has to be an authority, or any site could vouch for another
  jc .untrusted
  lea rsi,[leaf]
  mov rdi,[inter+C_PUB]
  mov eax,[inter+C_CURVE]
  call certsig
  jc .untrusted
.up:
  lea rbx,[roots]               ; roots sign nothing but CAs, so the intermediate is one
.root:
  lea rsi,[inter]
  mov rdi,rbx
  mov eax,1
  call certsig
  jnc .out
  add rbx,96
  lea rax,[roots_end]
  cmp byte [ugen],0
  je .pinned
  lea rax,[wroots_end]
.pinned:
  cmp rbx,rax
  jb .root
  cmp byte [ugen],0
  je .untrusted
  cmp dword [cdepth],3
  jae .untrusted
  mov rsi,[cnext]               ; not from a root itself: the next certificate has to have signed it
  cmp rsi,r12
  jae .untrusted
  lea rdi,[upper]
  call .one
  jc .out
  mov [cnext],rsi
  inc dword [cdepth]
  lea rdi,[upper]
  mov ecx,[cdepth]
  call cacheck
  jc .untrusted
  lea rsi,[inter]
  mov rdi,[upper+C_PUB]
  mov eax,[upper+C_CURVE]
  call certsig
  jc .untrusted
  lea rsi,[upper]
  lea rdi,[inter]
  mov ecx,9
  rep movsq
  jmp .up
.untrusted:
  pop r12
  pop rbx
  nfail 'the server certificate is not signed by a trusted root'
.name:
  pop r12
  pop rbx
  nfail 'the server certificate is for another host'
.bad:
  pop r12
  pop rbx
  nfail 'the server certificate could not be parsed'
.out:
  pop r12
  pop rbx
  ret
.two:
  mov ecx,10
.digits:
  xor edx,edx
  div ecx
  add al,'0'
  stosb
  push rdx
  mov eax,ecx
  xor edx,edx
  mov ecx,10
  div ecx
  mov ecx,eax
  pop rax
  test ecx,ecx
  jnz .digits
  ret
.one:                           ; parse the list entry at rsi into rdi; rsi -> next entry
  lea rax,[rsi+3]
  cmp rax,r12
  ja .pe
  mov ecx,[rsi]
  bswap ecx
  shr ecx,8
  mov rsi,rax
  lea r10,[rsi+rcx]
  lea rax,[r10+2]
  cmp rax,r12
  ja .pe
  push rax
  movzx eax,word [r10]
  xchg al,ah
  push rax
  call x509
  pop rax
  pop rsi
  lea rsi,[rsi+rax]             ; per-certificate extensions (flags of pop survive lea)
  ret
.pe:
  nfail 'the server sent an incomplete certificate chain'

x509:                           ; rsi .. r10 -> struct at rdi. CF with reason on rejection.
  push rbx
  push r12
  push r13
  mov rbx,rdi
%macro need 1                   ; next element must have this tag: rsi content, r12 = its end
  call der
  jc .bad
  cmp al,%1
  jne .bad
  lea r12,[rsi+rcx]
%endmacro
%macro needx 1                  ; the same, with two words on the stack
  call der
  jc .bad2
  cmp al,%1
  jne .bad2
  lea r12,[rsi+rcx]
%endmacro
  need 0x30                     ; Certificate
  mov r10,r12
  mov [rbx+C_TBS],rsi
  need 0x30                     ; TBSCertificate
  mov rax,r12
  sub rax,[rbx+C_TBS]
  mov [rbx+C_TBSN],rax
  push rsi
  push r12
  mov rsi,r12
  needx 0x30                    ; signatureAlgorithm
  call .alg
  jc .alg_bad2
  mov [rbx+C_HASH],rax
  mov rsi,r12
  needx 0x03                    ; signature
  cmp rcx,9
  jb .bad2
  inc rsi                       ; unused-bits octet
  dec rcx
  mov [rbx+C_SIG],rsi
  mov [rbx+C_SIGN],rcx
  pop r10
  pop rsi
  need 0xA0                     ; version
  mov rsi,r12
  need 0x02                     ; serial
  mov rsi,r12
  need 0x30                     ; signature algorithm again
  mov rsi,r12
  need 0x30                     ; issuer
  mov rsi,r12
  need 0x30                     ; validity
  push r12
  call .time
  jc .bad1
  mov rdx,[now]                 ; notBefore <= now
  bswap rdx
  cmp rdx,[tm]
  jb .early
  ja .after
  mov rdx,[now+6]
  bswap rdx
  cmp rdx,[tm+8]
  jb .early
.after:
  call .time
  jc .bad1
  mov rdx,[now]
  bswap rdx
  cmp rdx,[tm]
  ja .late
  jb .intime
  mov rdx,[now+6]
  bswap rdx
  cmp rdx,[tm+8]
  ja .late
.intime:
  pop rsi
  need 0x30                     ; subject
  mov rsi,r12
  need 0x30                     ; SubjectPublicKeyInfo
  mov r13,r12
  xor eax,eax                   ; only these two encodings exist for uncompressed keys
  cmp rcx,89
  je .c256
  cmp rcx,118
  jne .alg_bad
  inc eax
  lea rdi,[spki384]
  mov ecx,spki384_len
  jmp .cmp
.c256:
  lea rdi,[spki256]
  mov ecx,spki256_len
.cmp:
  mov [rbx+C_CURVE],rax
  repe cmpsb
  jne .alg_bad
  mov [rbx+C_PUB],rsi
  mov rsi,r13
  mov qword [rbx+C_EXTN],0
.opt:                           ; extensions are the [3] element, if any
  call der
  jc .ok
  cmp al,0xA3
  je .exts
  add rsi,rcx
  jmp .opt
.exts:
  need 0x30
  mov [rbx+C_EXT],rsi
  mov [rbx+C_EXTN],rcx
.ok:
  clc
  jmp .out
.alg:                           ; algorithm identifier contents rsi,rcx -> rax hash. CF if unknown.
  lea rdi,[oid_ecdsa]
  xor eax,eax
  cmp rcx,10
  jne .ano
  mov rdx,[rsi]
  cmp rdx,[rdi]
  jne .ano
  mov dx,[rsi+8]
  xchg dl,dh
  cmp dx,0x0302
  je .ayes
  cmp dx,0x0303
  jne .ano
  inc eax
.ayes:
  clc
  ret
.ano:
  stc
  ret
.time:                          ; UTCTime/GeneralizedTime at rsi -> tm as two big-endian qwords
  call der
  jc .tr
  lea rdi,[tm]
  cmp al,0x18
  je .gen
  cmp al,0x17
  jne .tno
  cmp rcx,13
  jne .tno
  mov ax,'20'
  cmp byte [rsi],'5'
  jb .cent
  mov ax,'19'
.cent:
  mov [rdi],ax
  add rdi,2
  mov ecx,12
  jmp .tcopy
.gen:
  cmp rcx,15
  jne .tno
  mov ecx,14
.tcopy:
  rep movsb
  inc rsi                       ; 'Z'
  mov rax,[tm+6]
  bswap rax
  mov [tm+8],rax
  mov rax,[tm]
  bswap rax
  mov [tm],rax
  clc
.tr: ret
.tno:
  stc
  ret
.bad2:
  pop r10
.bad1:
  pop rsi
.bad:
  call .why
  db 'the server certificate could not be parsed',0
.early:
  pop rsi
  call .why
  db 'a server certificate is not valid yet: is this machine',39,'s clock right?',0
.late:
  pop rsi
  call .why
  db 'a server certificate has expired: is this machine',39,'s clock right?',0
.alg_bad2:
  pop r10
  pop rsi
.alg_bad:
  call .why
  db 'the server certificate uses an unsupported algorithm',0
.why:
  pop qword [neterr]
  stc
.out:
  pop r13
  pop r12
  pop rbx
  ret

certsig:                        ; rsi = child struct, rdi = signer's x|y, eax = its curve. CF = bad
  push rbx
  push r12
  push r13
  mov rbx,rsi
  mov r12,rdi
  mov r13d,eax
  mov rsi,[rbx+C_TBS]
  mov rcx,[rbx+C_TBSN]
  lea rdi,[dg]
  cmp dword [rbx+C_HASH],0
  jne .h384
  call sha256
  mov ecx,32
  jmp .v
.h384:
  call sha384
  mov ecx,48
.v:
  lea rsi,[dg]
  mov rdx,[rbx+C_SIG]
  mov r8,[rbx+C_SIGN]
  mov rdi,r12
  mov eax,r13d
  call ecdsa
  pop r13
  pop r12
  pop rbx
  ret

cacheck:                        ; rdi = struct, ecx = intermediates below it: CF unless it may sign them
  push rbx
  push r12
  push r13
  mov r13d,ecx
  xor r12d,r12d
  mov rsi,[rdi+C_EXT]
  mov r10,rsi
  add r10,[rdi+C_EXTN]
.ext:
  cmp rsi,r10
  jae .end
  call der
  jc .no
  lea rbx,[rsi+rcx]
  cmp rcx,5
  jb .next
  cmp dword [rsi],0x1D550306
  jne .next
  cmp byte [rsi+4],30           ; limited to certain names, which we do not check
  je .no
  cmp byte [rsi+4],19           ; basicConstraints: [critical], { CA, [path length] }
  jne .next
  push r10
  mov r10,rbx
  add rsi,5
  call der
  jc .nob
  cmp al,1
  jne .oct
  add rsi,rcx
  call der
  jc .nob
.oct:
  cmp al,4
  jne .nob
  call der
  jc .nob
  cmp al,0x30
  jne .nob
  lea r10,[rsi+rcx]
  cmp rsi,r10
  jae .nob
  call der
  jc .nob
  cmp al,1
  jne .nob
  cmp rcx,1
  jne .nob
  cmp byte [rsi],0
  je .nob
  inc r12d
  inc rsi
  cmp rsi,r10
  jae .okb
  call der
  jc .nob
  cmp al,2
  jne .nob
  cmp rcx,1
  jne .nob
  movzx eax,byte [rsi]
  cmp eax,r13d
  jb .nob
.okb:
  pop r10
.next:
  mov rsi,rbx
  jmp .ext
.nob:
  pop r10
.no:
  xor r12d,r12d
.end:
  cmp r12d,1                    ; CF if none said so
  pop r13
  pop r12
  pop rbx
  ret

hostmatch:                      ; CF unless the leaf's subjectAltName lists [host]. Preserves rsi.
  push rsi
  push rbx
  mov rsi,[leaf+C_EXT]
  mov r10,rsi
  add r10,[leaf+C_EXTN]
.ext:                           ; Extension ::= SEQUENCE { OID, [BOOLEAN], OCTET STRING }
  cmp rsi,r10
  jae .no
  call der
  jc .no
  lea rbx,[rsi+rcx]
  cmp rcx,5
  jb .skip
  cmp dword [rsi],0x1D550306    ; 2.5.29.17
  jne .skip
  cmp byte [rsi+4],17
  je .san
.skip:
  mov rsi,rbx
  jmp .ext
.san:
  mov r10,rbx
  add rsi,5
  call der
  jc .no
  cmp al,1
  jne .oct
  add rsi,rcx
  call der
  jc .no
.oct:
  cmp al,4
  jne .no
  call der
  jc .no
.gn:
  cmp rsi,r10
  jae .no
  call der
  jc .no
  lea rbx,[rsi+rcx]
  cmp al,0x82                   ; dNSName
  jne .gnext
  cmp rcx,[hostn]
  jne .wild
  mov rdi,[host]
  push rsi
  push rcx
  repe cmpsb
  pop rcx
  pop rsi
  je .yes
.wild:                          ; *.example.com, for hosts other than the API: one label in place of the star
  cmp byte [ugen],0
  je .gnext
  cmp rcx,3
  jb .gnext
  cmp word [rsi],'*.'
  jne .gnext
  mov rdi,[host]
  mov rdx,[hostn]
.lab:
  test rdx,rdx
  jz .gnext
  cmp byte [rdi],'.'
  je .dot
  inc rdi
  dec rdx
  jmp .lab
.dot:
  cmp rdi,[host]
  je .gnext
  inc rsi
  dec rcx
  cmp rcx,rdx
  jne .gnext
  repe cmpsb
  je .yes
.gnext:
  mov rsi,rbx
  jmp .gn
.yes:
  pop rbx
  pop rsi
  clc
  ret
.no:
  pop rbx
  pop rsi
  stc
  ret

hello:                          ; ClientHello; random, key share, server name and lengths are filled in
  db 1,0,0,0
  db 3,3
hello_rnd: times 32 db 0
  db 0                          ; no session id
  db 0,2,0x13,0x03              ; TLS_CHACHA20_POLY1305_SHA256
  db 1,0
  db 0,0
hello_x:
  db 0,10,0,4,0,2,0,0x1D                                         ; x25519
  db 0,13,0,6,0,4,4,3,5,3                                        ; ecdsa p256/sha256, p384/sha384
  db 0,43,0,3,2,3,4                                              ; TLS 1.3
  db 0,51,0,38,0,36,0,0x1D,0,32                                  ; key_share
hello_key: times 32 db 0
hello_end:
hello_len equ hello_end-hello
hrr: db 0xCF,0x21,0xAD,0x74,0xE5,0x9A,0x61,0x11
empty_hash: db 0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24
  db 0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55
zero32: times 32 db 0
nine: db 9
  times 31 db 0
cvstr: db 'TLS 1.3, server CertificateVerify',0
oid_ecdsa: db 6,8,0x2A,0x86,0x48,0xCE,0x3D,4                     ; ...3.2 SHA-256, 3.3 SHA-384
spki256: db 0x30,0x13,6,7,0x2A,0x86,0x48,0xCE,0x3D,2,1,6,8,0x2A,0x86,0x48,0xCE,0x3D,3,1,7,3,0x42,0,4
spki256_len equ $-spki256
spki384: db 0x30,0x10,6,7,0x2A,0x86,0x48,0xCE,0x3D,2,1,6,5,0x2B,0x81,4,0,0x22,3,0x62,0,4
spki384_len equ $-spki384
roots:
%ifdef TESTROOT
  incbin TESTROOT
%else
  incbin "../certs/roots.bin"
%endif
roots_end:                      ; right behind them: more, for hosts other than the API
  incbin "../certs/web-roots.bin"
wroots_end:
