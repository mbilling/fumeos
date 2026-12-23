; ---- what fumefs needs beyond TLS: XChaCha20-Poly1305, HKDF, PBKDF2, P-256 with a secret scalar ----
; Built on crypto.inc. tools/vaultcrypt.py is the reference, test/seal.py compares the two.
; All of these clear what they leave in memory. The includer provides pb_poll (see pbkdf2).

; ---- XChaCha20-Poly1305 ----
; r8 = 32-byte key, r9 = 24-byte nonce, rsi,rcx = data in place (<= 65536), rdi,rdx = associated data (<= 64),
; rax = 16-byte tag
xunseal:                        ; CF if the tag is wrong (or a length too large): the data is left as it was
  cmp rcx,65536
  ja sl_no
  cmp rdx,64
  ja sl_no
  push rbx
  push rbp
  push r12
  push r13
  push r14
  push r15
  push rax
  push rsi
  push rcx
  call sl_start
  call sl_mac
  pop rcx
  pop rsi
  pop rdx
  mov rax,[rdx]                 ; all 16 bytes, whatever the first ones say
  xor rax,[sl_tag]
  mov rdx,[rdx+8]
  xor rdx,[sl_tag+8]
  or rax,rdx
  jnz .bad
  call sl_crypt
  call sl_wipe
  clc
  jmp sl_pop
.bad:
  call sl_wipe
  stc
sl_pop:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret
sl_no:
  stc
  ret

xseal:                          ; writes the tag to [rax]. CF only if a length is too large
  cmp rcx,65536
  ja sl_no
  cmp rdx,64
  ja sl_no
  push rbx
  push rbp
  push r12
  push r13
  push r14
  push r15
  push rax
  call sl_start
  push rsi
  push rcx
  push rdi
  push rdx
  call sl_crypt
  pop rdx
  pop rdi
  pop rcx
  pop rsi
  call sl_mac
  pop rdx
  mov rax,[sl_tag]
  mov [rdx],rax
  mov rax,[sl_tag+8]
  mov [rdx+8],rax
  call sl_wipe
  clc
  jmp sl_pop

sl_start:                       ; r8, r9 -> sl_key, sl_nonce, the tag's one-time key. Preserves rsi rdi rcx rdx
  push rcx
  push rdx
  mov eax,[r9]                  ; HChaCha20 is a ChaCha20 block without the sum at its end: take that off again
  add r9,4
  call chacha
  sub r9,4
  lea r10,[cc_ks]
  lea r11,[sl_key]
  lea rdx,[cc_sigma]
  mov ecx,4
.h:
  mov eax,[r10]
  sub eax,[rdx]
  mov [r11],eax
  mov eax,[r10+48]
  sub eax,[r9]
  mov [r11+16],eax
  add r10,4
  add r11,4
  add rdx,4
  add r9,4
  dec ecx
  jnz .h
  mov rax,[r9]                  ; the last 8 bytes of the nonce
  mov [sl_nonce+4],rax
  xor eax,eax
  mov [sl_nonce],eax
  lea r8,[sl_key]
  lea r9,[sl_nonce]
  call chacha                   ; block 0
  mov rax,0x0FFFFFFC0FFFFFFF
  and rax,[cc_ks]
  mov [sl_r],rax
  mov rax,0x0FFFFFFC0FFFFFFC
  and rax,[cc_ks+8]
  mov [sl_r+8],rax
  mov rax,[cc_ks+16]
  mov [sl_s],rax
  mov rax,[cc_ks+24]
  mov [sl_s+8],rax
  pop rdx
  pop rcx
  ret

sl_crypt:                       ; rsi,rcx ^= keystream from block 1 on. Clobbers rbx rbp
  mov rbp,rcx
  lea r8,[sl_key]
  lea r9,[sl_nonce]
  mov ebx,1
  jmp .n
.b:
  mov eax,ebx
  inc ebx
  call chacha
%assign _o 0
%rep 4
  movdqu xmm4,[rsi+_o]
  pxor xmm4,[cc_ks+_o]
  movdqu [rsi+_o],xmm4
%assign _o _o+16
%endrep
  add rsi,64
.n:
  sub rbp,64
  jae .b
  add rbp,64
  jz .e
  mov eax,ebx
  call chacha
  lea rdx,[cc_ks]
.x:
  mov al,[rdx]
  xor [rsi],al
  inc rdx
  inc rsi
  dec rbp
  jnz .x
.e:
  ret

; Poly1305 with numbers of its own instead of mmul: h = rbx rbp r12 (a little over 130 bits), r = r13 r14,
; r15 = r14*5/4, which is what r14 counts for beyond 2^130
sl_mac:                         ; rdi,rdx = associated data, rsi,rcx = ciphertext -> sl_tag. Clobbers all
  mov [sl_len],rdx
  mov [sl_len+8],rcx
  push rsi
  xor ebx,ebx
  xor ebp,ebp
  xor r12d,r12d
  mov r13,[sl_r]
  mov r14,[sl_r+8]
  mov r15,r14
  shr r15,2
  add r15,r14
  mov rsi,rdi
  mov rcx,rdx
  call .seg
  pop rsi
  mov rcx,[sl_len+8]
  call .seg
  lea rsi,[sl_len]
  mov ecx,1
  call .blocks
  mov rax,rbx                   ; h or h-p, without a branch: h+5 reaches 2^130 if h >= p
  add rax,5
  mov rdx,rbp
  adc rdx,0
  mov rcx,r12
  adc rcx,0
  shr rcx,2
  neg rcx                       ; all ones if h >= p
  xor rax,rbx
  and rax,rcx
  xor rax,rbx
  xor rdx,rbp
  and rdx,rcx
  xor rdx,rbp
  add rax,[sl_s]
  adc rdx,[sl_s+8]
  mov [sl_tag],rax
  mov [sl_tag+8],rdx
  ret
.seg:                           ; absorb rsi,rcx, filled up with zeros to 16 bytes
  push rcx
  shr rcx,4
  jz .rest
  call .blocks
.rest:
  pop rcx
  and ecx,15
  jz .r
  xor eax,eax
  mov [sl_last],rax
  mov [sl_last+8],rax
  lea rdi,[sl_last]
  rep movsb
  lea rsi,[sl_last]
  mov ecx,1
.blocks:                        ; rcx > 0 blocks of 16 bytes at rsi
  add rbx,[rsi]
  adc rbp,[rsi+8]
  adc r12,1
  add rsi,16
  mov rax,r13                   ; r8 r9 = h0*r0 + h1*r1*5/4
  mul rbx
  mov r8,rax
  mov r9,rdx
  mov rax,r15
  mul rbp
  add r8,rax
  adc r9,rdx
  mov rax,r14                   ; r10 r11 = h0*r1 + h1*r0 + h2*r1*5/4
  mul rbx
  mov r10,rax
  mov r11,rdx
  mov rax,r13
  mul rbp
  add r10,rax
  adc r11,rdx
  mov rax,r15                   ; h2 is at most 6 here, so this and the next fit 64 bits
  imul rax,r12
  add r10,rax
  adc r11,0
  imul r12,r13
  mov rbx,r8
  mov rbp,r10
  add rbp,r9
  adc r12,r11
  mov rax,r12                   ; what is beyond 2^130 comes back times 5
  mov rdx,r12
  and rax,-4
  shr rdx,2
  add rax,rdx
  and r12,3
  add rbx,rax
  adc rbp,0
  adc r12,0
  dec rcx
  jnz .blocks
.r:
  ret

sl_wipe:                        ; secrets of this file and of ChaCha20. Clobbers rax rcx rdi
  lea rdi,[sl_sec]
  mov ecx,SL_SEC/8
  xor eax,eax
  rep stosq
  lea rdi,[cc_st]
  mov ecx,16                    ; cc_ks too
  rep stosq
  pxor xmm0,xmm0
  pxor xmm1,xmm1
  pxor xmm2,xmm2
  pxor xmm3,xmm3
  pxor xmm4,xmm4
  ret
sl_wipesha:                     ; the same, and what sha256 and hmac leave
  call sl_wipe
  lea rdi,[sh_h]
  mov ecx,8
  rep stosq
  lea rdi,[sh_w]
  mov ecx,80
  rep stosq
  lea rdi,[sh_pad]
  mov ecx,18
  rep stosq
  lea rdi,[hm_buf]
  mov ecx,48
  rep stosq
  lea rdi,[hm_in]
  mov ecx,4
  rep stosq
  ret

; ---- HKDF-SHA-256, 32 bytes ----
hkdf32:                         ; rsi,rcx = secret (<= 64), r8 = 16-byte salt, rdx,r9 = info (<= 160), rdi = out
  cmp rcx,64                    ; CF only if a length is too large
  ja sl_no
  cmp r9,160
  ja sl_no
  push rbx
  push rdi
  push rsi
  push rcx
  lea rdi,[sl_key]              ; hmac wants 32 bytes; zeros at the end of a key change nothing
  mov rax,[r8]
  mov [rdi],rax
  mov rax,[r8+8]
  mov [rdi+8],rax
  xor eax,eax
  mov [rdi+16],rax
  mov [rdi+24],rax
  lea rdi,[sl_info]
  mov rsi,rdx
  mov rcx,r9
  rep movsb
  mov byte [rdi],1
  lea rbx,[r9+1]
  pop rcx
  pop rsi
  lea r8,[sl_key]
  lea rdi,[sl_prk]
  call hmac
  lea r8,[sl_prk]
  lea rsi,[sl_info]
  mov rcx,rbx
  pop rdi
  call hmac
  call sl_wipesha
  pop rbx
  clc
  ret

; ---- PBKDF2-HMAC-SHA-256, 32 bytes ----
; rsi,rcx = passphrase (<= 256), rdx = 16-byte salt, eax = iterations, rdi = out. Every 1024 iterations it calls
; pb_poll, with [sl_n] = iterations still to do; CF from there stops the work. pb_poll may use crypto.inc, but
; nothing of this file. CF also for 0 iterations or a passphrase too long; then nothing is written.
pbkdf2:
  cmp rcx,256
  ja sl_no
  test eax,eax
  jz sl_no
  push rbx
  push rbp
  push r12
  push r13
  push r14
  push r15
  push rdi
  mov [sl_n],eax
  mov rax,[rdx]
  mov [sl_salt],rax
  mov rax,[rdx+8]
  mov [sl_salt+8],rax
  mov rdx,rcx
  lea rdi,[sl_kb]
  xor eax,eax
  mov ecx,8
  rep stosq
  lea rdi,[sl_kb]
  mov rcx,rdx
  cmp rcx,64
  ja .long
  rep movsb
  jmp .key
.long:
  call sha256
.key:
  mov edx,0x36363636            ; the state after the key's block, once for all iterations
  lea rdi,[sl_in]
  call .half
  mov edx,0x5C5C5C5C
  lea rdi,[sl_out]
  call .half
  lea rsi,[sl_salt]             ; first message: salt, block number 1
  lea rdi,[sl_w]
  mov ecx,4
.s:
  mov eax,[rsi]
  bswap eax
  mov [rdi],eax
  add rsi,4
  add rdi,4
  dec ecx
  jnz .s
  mov dword [rdi],1
  mov dword [rdi+4],0x80000000
  xor eax,eax
  mov [rdi+8],rax
  mov [rdi+16],rax
  mov [rdi+24],rax
  mov [rdi+32],rax
  mov dword [rdi+40],0
  mov dword [rdi+44],(64+20)*8
  call .two
  lea rsi,[sl_w]
  lea rdi,[sl_t]
  mov ecx,4
  rep movsq
.l:
  dec dword [sl_n]
  jz .done
  test dword [sl_n],1023
  jnz .go
  call pb_poll
  jc .stop
.go:
  call .pad
  call .two
  lea rsi,[sl_w]
  lea rdi,[sl_t]
%assign _o 0
%rep 4
  mov rax,[rsi+_o]
  xor [rdi+_o],rax
%assign _o _o+8
%endrep
  jmp .l
.done:
  pop rdi
  lea rsi,[sl_t]
  mov ecx,8
.o:
  mov eax,[rsi]
  bswap eax
  mov [rdi],eax
  add rsi,4
  add rdi,4
  dec ecx
  jnz .o
  call sl_wipesha
  clc
  jmp sl_pop
.stop:
  pop rdi
  call sl_wipesha
  stc
  jmp sl_pop
.half:                          ; rdi = SHA-256 state after sl_kb ^ edx
  lea rsi,[sl_kb]
  lea r8,[sl_w]
  mov ecx,16
.x:
  mov eax,[rsi]
  xor eax,edx
  bswap eax
  mov [r8],eax
  add rsi,4
  add r8,4
  dec ecx
  jnz .x
  lea rsi,[iv256]
  jmp sl_comp
.two:                           ; sl_w = HMAC of the block in sl_w: the digests stay words, no bytes to swap
  lea rsi,[sl_in]
  lea rdi,[sl_w]
  call sl_comp
  call .pad
  lea rsi,[sl_out]
  lea rdi,[sl_w]
  jmp sl_comp
.pad:                           ; behind 32 bytes in sl_w: the end of a message of 64+32
  lea rdi,[sl_w]
  mov eax,0x80000000
  mov [rdi+32],rax
  xor eax,eax
  mov [rdi+40],rax
  mov [rdi+48],rax
  mov dword [rdi+56],eax
  mov dword [rdi+60],(64+32)*8
  ret

; one round: a b c d e f g h, b^c, room for a^b, number, 1 = the word must be made from earlier ones
%macro sl_round 12
%assign _w ((%11) & 15)*4
%if %12
  %assign _w1 ((%11+1) & 15)*4
  %assign _w9 ((%11+9) & 15)*4
  %assign _w14 ((%11+14) & 15)*4
  mov esi,[r15+_w1]
  mov edi,esi
  shr esi,3
  ror edi,7
  xor esi,edi
  ror edi,11
  xor esi,edi
  add esi,[r15+_w]
  add esi,[r15+_w9]
  mov edi,[r15+_w14]
  mov %10,edi
  shr edi,10
  ror %10,17
  xor edi,%10
  ror %10,2
  xor edi,%10
  add esi,edi
  mov [r15+_w],esi
  add %8,esi
%else
  add %8,[r15+_w]
%endif
%assign _k (%11)*8+4
  add %8,[r14+_k]               ; the high half of the constant, as in sha256
  mov edi,%5
  ror edi,14
  xor edi,%5
  ror edi,5
  xor edi,%5
  ror edi,6
  add %8,edi
  mov esi,%6
  xor esi,%7
  and esi,%5
  xor esi,%7                    ; Ch
  add %8,esi
  add %4,%8
  mov edi,%1
  ror edi,9
  xor edi,%1
  ror edi,11
  xor edi,%1
  ror edi,2
  add %8,edi
  mov %10,%1
  xor %10,%2
  and %9,%10
  xor %9,%2                     ; Maj
  add %8,%9
%endmacro
%macro sl_8rounds 2             ; after eight the registers are back in their places
  sl_round eax,ebx,ecx,edx,r8d,r9d,r10d,r11d,ebp,r12d,%1+0,%2
  sl_round r11d,eax,ebx,ecx,edx,r8d,r9d,r10d,r12d,ebp,%1+1,%2
  sl_round r10d,r11d,eax,ebx,ecx,edx,r8d,r9d,ebp,r12d,%1+2,%2
  sl_round r9d,r10d,r11d,eax,ebx,ecx,edx,r8d,r12d,ebp,%1+3,%2
  sl_round r8d,r9d,r10d,r11d,eax,ebx,ecx,edx,ebp,r12d,%1+4,%2
  sl_round edx,r8d,r9d,r10d,r11d,eax,ebx,ecx,r12d,ebp,%1+5,%2
  sl_round ecx,edx,r8d,r9d,r10d,r11d,eax,ebx,ebp,r12d,%1+6,%2
  sl_round ebx,ecx,edx,r8d,r9d,r10d,r11d,eax,r12d,ebp,%1+7,%2
%endmacro
sl_comp:                        ; [rdi] = SHA-256 state [rsi] after the 16 words in sl_w, which are used up.
  push rdi                      ; rdi may be sl_w. Clobbers all but rsp
  push rsi
  lea r14,[sha_k]
  lea r15,[sl_w]
  mov eax,[rsi]
  mov ebx,[rsi+4]
  mov ecx,[rsi+8]
  mov edx,[rsi+12]
  mov r8d,[rsi+16]
  mov r9d,[rsi+20]
  mov r10d,[rsi+24]
  mov r11d,[rsi+28]
  mov ebp,ebx
  xor ebp,ecx
  sl_8rounds 0,0
  sl_8rounds 8,0
  mov r13d,3
.r:
  add r14,128
  sl_8rounds 0,1
  sl_8rounds 8,1
  dec r13d
  jnz .r
  pop rsi
  pop rdi
  add eax,[rsi]
  add ebx,[rsi+4]
  add ecx,[rsi+8]
  add edx,[rsi+12]
  add r8d,[rsi+16]
  add r9d,[rsi+20]
  add r10d,[rsi+24]
  add r11d,[rsi+28]
  mov [rdi],eax
  mov [rdi+4],ebx
  mov [rdi+8],ecx
  mov [rdi+12],edx
  mov [rdi+16],r8d
  mov [rdi+20],r9d
  mov [rdi+24],r10d
  mov [rdi+28],r11d
  ret

; ---- P-256 with a secret scalar ----
p256_ecdh:                      ; rsi = scalar, rdx = public key (04 x y), rdi = x of the product. CF = refused
  push rbx
  push r12
  push r13
  mov r12,rdi
  mov r13,rsi
  mov rbx,rdx
  call sl_field
  cmp byte [rbx],4
  jne .bad
  lea rsi,[rbx+1]
  lea rdi,[FR(6)]
  call .coord
  jnc .bad
  lea rsi,[rbx+33]
  lea rdi,[FR(7)]
  call .coord
  jnc .bad
  lea rsi,[sl_curve]            ; the point is public, so branches are fine
  call frun
  lea rsi,[fr]
  lea rdi,[FR(2)]
  mov ecx,4
  repe cmpsq
  jne .bad
  mov rsi,r13
  call sl_mul
  jc .bad
  lea rsi,[FR(21)]
  mov rdi,r12
  call sl_be
  call sl_wipefr
  clc
  jmp .out
.bad:
  call sl_wipefr
  stc
.out:
  pop r13
  pop r12
  pop rbx
  ret
.coord:                         ; 32 bytes at rsi -> Montgomery form at rdi. CF if below p, as it must be
  push rdi
  lea rdi,[FR(21)]
  mov ecx,32
  call beload
  lea rsi,[FR(21)]
  pop rdi
  call tomont
  lea rdx,[p256]
  jmp sl_below

p256_pub:                       ; rsi = scalar, rdi = 65 bytes: 04 x y. CF if the scalar is 0 or >= n
  push rbx
  push r12
  mov r12,rdi
  mov rbx,rsi
  call sl_field
  lea rsi,[p256+96]
  lea rdi,[FR(21)]
  mov ecx,4
  rep movsq
  lea rsi,[FR(21)]
  lea rdi,[FR(6)]
  call tomont
  lea rsi,[p256+128]
  lea rdi,[FR(21)]
  mov ecx,4
  rep movsq
  lea rsi,[FR(21)]
  lea rdi,[FR(7)]
  call tomont
  mov rsi,rbx
  call sl_mul
  jc .bad
  mov byte [r12],4
  lea rsi,[FR(21)]
  lea rdi,[r12+1]
  call sl_be
  lea rsi,[FR(22)]
  lea rdi,[r12+33]
  call sl_be
  call sl_wipefr
  clc
  jmp .out
.bad:
  call sl_wipefr
  stc
.out:
  pop r12
  pop rbx
  ret

sl_field:                       ; work modulo p, all registers 0, 9 = the curve's b
  lea rsi,[p256]
  mov ecx,4
  call fset
  lea rdi,[fr]
  xor eax,eax
  mov ecx,24*6
  rep stosq
  lea rsi,[p256+64]
  lea rdi,[FR(21)]
  mov ecx,4
  rep movsq
  lea rsi,[FR(21)]
  lea rdi,[FR(9)]
  jmp tomont

sl_below:                       ; CF if [rsi] < [rdx], four limbs each. Constant time. Clobbers rax
  mov rax,[rsi]
  cmp rax,[rdx]
  mov rax,[rsi+8]
  sbb rax,[rdx+8]
  mov rax,[rsi+16]
  sbb rax,[rdx+16]
  mov rax,[rsi+24]
  sbb rax,[rdx+24]
  ret

sl_be:                          ; four limbs at rsi -> 32 bytes at rdi, highest first
  mov ecx,4
.l:
  mov rax,[rsi+rcx*8-8]
  bswap rax
  mov [rdi],rax
  add rdi,8
  dec ecx
  jnz .l
  ret

sl_mul:                         ; rsi = scalar, registers 6 7 = a point of the curve -> 21 22 = x y of the
  push rbx                      ; product, plain. CF if the scalar is 0 or >= n: all that its bits decide
  push r12
  lea rdi,[sl_k]
  mov ecx,32
  call beload
  lea rsi,[sl_k]
  mov rax,[rsi]
  or rax,[rsi+8]
  or rax,[rsi+16]
  or rax,[rsi+24]
  jz .bad
  lea rdx,[p256+32]
  call sl_below
  jnc .bad
  lea rsi,[fone]
  lea rdi,[FR(4)]               ; 3 4 5 = infinity, 6 7 8 = the point: always the point apart
  call fcopy
  lea rdi,[FR(8)]
  call fcopy
  mov ebx,255
  xor r12d,r12d
.bit:
  mov ecx,ebx
  shr ecx,6
  lea rax,[sl_k]
  mov rax,[rax+rcx*8]
  mov ecx,ebx
  and ecx,63
  shr rax,cl
  and eax,1
  xor r12d,eax                  ; exchange the two if this bit differs from the last
  push rax
  call .swap
  pop r12
  lea rsi,[FR(3)]               ; the second = the sum of both
  lea rdi,[FR(10)]
  mov ecx,36
  rep movsq
  lea rsi,[p_add]
  call frun
  lea rsi,[fr]
  lea rdi,[FR(6)]
  mov ecx,18
  rep movsq
  lea rsi,[FR(3)]               ; the first = twice the first
  lea rdi,[FR(10)]
  mov ecx,18
  rep movsq
  lea rsi,[FR(3)]
  mov ecx,18
  rep movsq
  lea rsi,[p_add]
  call frun
  lea rsi,[fr]
  lea rdi,[FR(3)]
  mov ecx,18
  rep movsq
  dec ebx
  jns .bit
  call .swap
  lea rsi,[FR(5)]
  lea rdi,[FR(23)]
  call finv                     ; 1/z; never infinity, as the order is prime
  mov rdx,rdi
  lea rsi,[FR(3)]
  lea rdi,[FR(21)]
  call mmul
  lea rsi,[FR(4)]
  lea rdi,[FR(22)]
  call mmul
  mov rsi,rdi
  call unmont
  lea rsi,[FR(21)]
  mov rdi,rsi
  call unmont
  clc
  jmp .out
.bad:
  stc
.out:
  pop r12
  pop rbx
  ret
.swap:                          ; exchange 3 4 5 with 6 7 8 if r12 = 1
  mov r8,r12
  neg r8
  lea rsi,[FR(3)]
  mov ecx,18
.w:
  mov rax,[rsi]
  xor rax,[rsi+144]
  and rax,r8
  xor [rsi],rax
  xor [rsi+144],rax
  add rsi,8
  dec ecx
  jnz .w
  ret

sl_wipefr:                      ; after P-256. Clobbers rax rcx rdi
  call sl_wipe
  lea rdi,[fr]
  mov ecx,24*6
  rep stosq
  lea rdi,[ft]
  mov ecx,10
  rep stosq
  ret
sl_curve:                       ; for frun: 0 = y^2, 2 = x^3 - 3x + b
  db 1,0,7,7, 1,1,6,6, 1,2,1,6, 2,1,6,6, 2,1,1,6, 3,2,2,1, 2,2,2,9, 0
