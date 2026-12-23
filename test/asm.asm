; A hand-made Linux ELF around src/asm.inc, as test/crypto.asm is around the cryptography.
; stdin: length, base, check, 0 (8 bytes each), then the source. stdout: status (0 good, 1 error), length, then the program or the message
; and where. Files for incbin are read from the current directory.
bits 64
default rel
org 0x400000
  db 0x7F,'ELF',2,1,1,0
  dq 0
  dw 2,62
  dd 1
  dq start,64,0
  dd 0
  dw 64,56,1,0,0,0
  dd 1,7
  dq 0,0x400000,0x400000,fsize,(bss-$$)+BSS,0x1000
start:
  lea rsi,[head]
  mov edx,32
  call rd
  jc exit
  lea rsi,[text]
  mov rdx,[head]
  mov byte [rsi+rdx],0
  call rd
  lea rax,[text]
  mov [as_src],rax
  lea rax,[prog]
  mov [as_out],rax
  mov qword [as_room],4<<20
  mov rax,[head+8]
  mov [as_base],rax
  mov al,[head+16]
  mov [as_chk],al
  lea rax,[work]
  mov [as_mem],rax
  lea rax,[file]
  mov [as_inc],rax
  call as_run
  jc .err
  mov qword [head],0
  mov [head+8],rax
  lea rsi,[prog]
  jmp .wr
.err:
  lea rax,[text]
  sub rsi,rax
  mov [head+16],rsi
  mov qword [head],1
  mov rsi,[as_msg]
  xor eax,eax
.n:
  inc eax
  cmp byte [rsi+rax],0
  jne .n
  mov [head+8],rax
.wr:
  push rsi
  lea rsi,[head]
  mov edx,32
  call wr
  pop rsi
  mov rdx,[head+8]
  call wr
  lea rdi,[prog]                ; clean for the next, as fumeos's memory is
  mov rcx,[head+8]
  xor eax,eax
  rep stosb
  jmp start
exit:
  mov eax,60
  xor edi,edi
  syscall
rd:                             ; rdx bytes to rsi. CF at the end of the input
  test rdx,rdx
  jz .ok
  xor eax,eax
  xor edi,edi
  syscall
  test rax,rax
  jle .no
  add rsi,rax
  sub rdx,rax
  jmp rd
.ok:
  clc
  ret
.no:
  stc
  ret
wr:
  test rdx,rdx
  jz .r
  mov eax,1
  mov edi,1
  syscall
  add rsi,rax
  sub rdx,rax
  jmp wr
.r: ret
file:                           ; rdi = name, ecx = length -> rsi, rcx
  lea rsi,[name]
  xor edx,edx
.c:
  mov al,[rdi+rdx]
  mov [rsi+rdx],al
  inc edx
  cmp edx,ecx
  jb .c
  mov byte [rsi+rdx],0
  mov eax,2
  lea rdi,[name]
  xor esi,esi
  xor edx,edx
  syscall
  test eax,eax
  js rd.no
  push r14
  push r15
  mov r15d,eax
  xor r14d,r14d
.r:
  lea rsi,[incl]
  add rsi,r14
  mov edx,1<<20
  xor eax,eax
  mov edi,r15d
  syscall
  add r14,rax
  test rax,rax
  jnz .r
  mov eax,3
  mov edi,r15d
  syscall
  lea rsi,[incl]
  mov rcx,r14
  pop r15
  pop r14
  clc
  ret
%include "asm.inc"
fsize equ $-$$
absolute 0x800000
bss:
%include "asm_bss.inc"
head: resq 4
name: resb 256
work: resb AS_MEM
prog: resb 4<<20
incl: resb 4<<20
text: resb 8<<20
BSS equ $-bss
