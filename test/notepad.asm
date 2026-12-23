; The kind of app a model would write for "I would like to write a letter", used to test the
; services and the keep flow.
bits 64
default rel
start:
  push rbx
  push rsi
  push rdi
  sub rsp,32
  mov rbx,r10
  lea rcx,[name]
  lea rdx,[text]
  mov r8d,4000
  call [rbx+0x10]               ; reopen the last letter
  test rax,rax
  jns .have
  xor eax,eax
.have:
  mov rdi,rax                   ; length
.draw:
  call [rbx+0x30]
  lea rcx,[title]
  call [rbx]
  lea rcx,[text]
  mov byte [rcx+rdi],0
  call [rbx]
.key:
  mov rcx,-1
  call [rbx+8]
  cmp eax,19                    ; Ctrl+S
  je .save
  cmp eax,24                    ; Ctrl+X
  je .quit
  cmp eax,8
  je .bs
  cmp eax,13
  jne .ch
  mov eax,10
.ch:
  cmp eax,10
  je .put
  cmp eax,' '
  jb .key
  cmp eax,126
  ja .key
.put:
  cmp edi,4000
  jae .key
  lea rcx,[text]
  mov [rcx+rdi],al
  inc rdi
  mov [one],al
  lea rcx,[one]
  call [rbx]
  jmp .key
.bs:
  test rdi,rdi
  jz .key
  dec rdi
  jmp .draw
.save:
  lea rcx,[name]
  lea rdx,[text]
  mov r8,rdi
  call [rbx+0x18]
  lea rcx,[saved]
  test rax,rax
  jz .msg
  lea rcx,[failed]
.msg:
  call [rbx]
  jmp .key
.quit:
  call [rbx+0x30]
  mov rax,rdi
  add rsp,32
  pop rdi
  pop rsi
  pop rbx
  ret
section .data
name: db 'letter.txt',0
title: db 'LETTER   Ctrl+S save   Ctrl+X quit',10,10,0
saved: db ' [saved]',0
failed: db ' [NOT SAVED]',0
one: db 0,0
text: times 4008 db 0
