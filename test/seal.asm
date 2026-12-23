; A hand-made Linux ELF wrapping src/seal.inc, for test/seal.py.
; stdin: 1024 bytes (op, n, m, offset, then fields from +16 on), then n bytes of data.
; stdout: 128 bytes (+0 CF, +1 a register was lost, +8 polls, +16 result), then n bytes: the data afterwards.
; Op 9 answers with the 128 bytes (+16 = is SL_SEC right) and DUMP bytes: the storage and the stack.
bits 64
default rel
org 0x400000
%ifdef ARM
  %define SYS_READ 63
  %define SYS_WRITE 64
  %define SYS_EXIT 93
  %define MACHINE 183
%else
  %define SYS_READ 0
  %define SYS_WRITE 1
  %define SYS_EXIT 60
  %define MACHINE 62
%endif
DUMP equ 32768
  db 0x7F,'ELF',2,1,1,0
  dq 0
  dw 2,MACHINE
  dd 1
  dq start,64,0
  dd 0
  dw 64,56,1,0,0,0
  dd 1,7
  dq 0,0x400000,0x400000,fsize,0x80000,0x1000
%macro sent 1                   ; the registers a routine must keep
  mov rbx,0x1111111111111111
  mov rbp,0x2222222222222222
  mov r12,0x3333333333333333
  mov r13,0x4444444444444444
  mov r14,0x5555555555555555
  mov r15,0x6666666666666666
  mov [spsave],rsp
  call %1
  jmp after
%endmacro
start:
%ifdef ARM
  armenter 0
%endif
next:
  lea rsi,[in]
  mov edx,1024
  call rd
  mov ecx,[in+12]
  lea rsi,[buf]
  add rsi,rcx
  mov [data],rsi
  mov edx,[in+4]
  call rd
  lea rdi,[out]
  xor eax,eax
  mov ecx,16
  rep stosq
  mov [polls],rax
  mov eax,[in]
  mov rsi,[data]
  mov ecx,[in+4]
  cmp eax,1
  je do_seal
  cmp eax,2
  je do_unseal
  cmp eax,3
  je do_hkdf
  cmp eax,4
  je do_pbkdf2
  cmp eax,5
  je do_ecdh
  cmp eax,6
  je do_pub
  cmp eax,7
  je do_poly
  cmp eax,8
  je do_start
  cmp eax,9
  je do_dump
exit:
  mov eax,SYS_EXIT
  xor edi,edi
  syscall
rd:                             ; edx bytes to rsi
  test edx,edx
  jz .r
  mov eax,SYS_READ
  xor edi,edi
  syscall
  test eax,eax
  jz exit
  js exit
  add rsi,rax
  sub edx,eax
  jmp rd
.r:
  ret
wr:                             ; edx bytes from rsi
  test edx,edx
  jz .r
  mov eax,SYS_WRITE
  mov edi,1
  syscall
  test eax,eax
  js exit
  add rsi,rax
  sub edx,eax
  jmp wr
.r:
  ret
do_seal:                        ; +16 key, +48 nonce, +72 tag, +96 associated data (m bytes)
  call regs
  lea rax,[out+16]
  sent xseal
do_unseal:
  call regs
  lea rax,[in+72]
  sent xunseal
regs:
  lea r8,[in+16]
  lea r9,[in+48]
  lea rdi,[in+96]
  mov edx,[in+8]
  ret
do_hkdf:                        ; data = secret, +16 salt, +96 info (m bytes)
  lea r8,[in+16]
  lea rdx,[in+96]
  mov r9d,[in+8]
  lea rdi,[out+16]
  sent hkdf32
do_pbkdf2:                      ; data = passphrase, +16 salt, +32 poll that says stop, m = iterations
  lea rdx,[in+16]
  mov eax,[in+8]
  lea rdi,[out+16]
  sent pbkdf2
do_ecdh:                        ; +16 scalar, +48 public key
  lea rsi,[in+16]
  lea rdx,[in+48]
  lea rdi,[out+16]
  sent p256_ecdh
do_pub:
  lea rsi,[in+16]
  lea rdi,[out+16]
  sent p256_pub
do_poly:                        ; the tag alone, with r (clamped) and s given: +16 r s, +96 associated data
  lea r8,[in+16]
  mov rax,[r8]
  mov [sl_r],rax
  mov rax,[r8+8]
  mov [sl_r+8],rax
  mov rax,[r8+16]
  mov [sl_s],rax
  mov rax,[r8+24]
  mov [sl_s+8],rax
  lea rdi,[in+96]
  mov edx,[in+8]
  call sl_mac
  lea rsi,[sl_tag]
  lea rdi,[out+16]
  mov ecx,2
  rep movsq
  jmp answer
do_start:                       ; the HChaCha20 key
  call regs
  call sl_start
  lea rsi,[sl_key]
  lea rdi,[out+16]
  mov ecx,4
  rep movsq
  jmp answer
do_dump:
  lea rax,[sl_end]
  lea rcx,[sl_sec]
  sub rax,rcx
  cmp rax,SL_SEC
  sete [out+16]
  lea rsi,[out]
  mov edx,128
  call wr
  lea rsi,[secret]
  mov edx,DUMP
  call wr
  jmp next
after:
  setc [out]
  cmp rsp,[spsave]
  jne .lost
  mov rax,0x1111111111111111
  cmp rbx,rax
  jne .lost
  mov rax,0x2222222222222222
  cmp rbp,rax
  jne .lost
  mov rax,0x3333333333333333
  cmp r12,rax
  jne .lost
  mov rax,0x4444444444444444
  cmp r13,rax
  jne .lost
  mov rax,0x5555555555555555
  cmp r14,rax
  jne .lost
  mov rax,0x6666666666666666
  cmp r15,rax
  je answer
.lost:
  mov byte [out+1],1
answer:
  mov rax,[polls]
  mov [out+8],rax
  lea rsi,[out]
  mov edx,128
  call wr
  mov rsi,[data]
  mov edx,[in+4]
  call wr
  jmp next
pb_poll:                        ; spoils all it may, crypto.inc's storage too; CF at the poll asked for
  lea rsi,[in]
  mov ecx,100
  lea rdi,[junk]
  call sha256
  lea r8,[in]
  lea rsi,[in]
  mov ecx,100
  lea rdi,[junk]
  call hmac
  inc qword [polls]
  mov rax,-1
  mov rcx,rax
  mov rdx,rax
  mov rsi,rax
  mov rdi,rax
  mov r8,rax
  mov r9,rax
  mov r10,rax
  mov r11,rax
  mov eax,[in+32]
  cmp rax,[polls]
  je .stop
  clc
  ret
.stop:
  stc
  ret
%include "crypto.inc"
%include "seal.inc"
align 16, db 0
fsize equ $-$$
absolute $
alignb 16
in: resb 1024
out: resb 128
data: resq 1
polls: resq 1
spsave: resq 1
junk: resb 32
buf: resb 65536+4096
alignb 16
secret:
%include "crypto_bss.inc"
%include "seal_bss.inc"
alignb 16
sstk: resb 16384
sstktop:
resb DUMP
