; A hand-made Linux ELF wrapping src/fs.inc, for test/fs.py: an area in memory, commands on stdin.
; A command is 16 bytes: op, a, b, c (32 bits each), then b bytes.
;   1 the area: a blocks, sent along (c = 1: only make it so large, zeros)     2 b bytes to block a, no answer
;   3 open with a passphrase (a = 1: stopped by the first poll)    4 find a path    5 list a path    6 load a path, room a    7 check    8 close
;   9 the blocks in this list cannot be read (b = 0: all can), no answer
;   10 rax = 0 if no key and nothing read is left in memory, [fsno] = the most stack ever used. a = 1: only what must
;      be gone while the area is open
;   11 data = all storage of crypto.inc, seal.inc and fs.inc, and the stack
;   12 [fsno] = the superblock in use, [fssize] its highest number, [fschanged] the next file number, [fskind] = 1 if the
;      save before is whole; data = the blocks used by the tree and by that of the save before, a bit each
; The answer: 64 bytes (+0 CF, +1 a register, the stack or a guard was lost; rax; [fsno] [fssize] [fschanged]
; [fskind]; 32 bits each: [fsnotes], [fsbad], lengths of text and data), the text, the data.
bits 64
default rel
org 0x400000
%include "macros.inc"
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
FS_SIZE equ 902*4096
AREA_MAX equ 48<<20
TEXT_MAX equ 8<<20
DATA_MAX equ 1<<20
STACK equ 65536
GUARDV equ 0x5A5A5A5A
  db 0x7F,'ELF',2,1,1,0
  dq 0
  dw 2,MACHINE
  dd 1
  dq start,64,0
  dd 0
  dw 64,56,1,0,0,0
  dd 1,7
  dq 0,0x400000,0x400000,fsize,0x8000000,0x1000
start:
%ifdef ARM
  armenter 0
%else
  lea rsp,[sstktop]
%endif
  lea rax,[mem]
  mov [FSMEM],rax
  lea rax,[say]
  mov [fssay],rax
  mov eax,GUARDV
  mov [guard1],rax
  mov [guard2],rax
  lea rdi,[sstk]                ; to see later how much of the stack was used
  mov ecx,STACK-64
  mov al,0x77
  rep stosb
next:
  lea rsi,[cmdb]
  mov edx,16
  call rd
  lea rax,[text]
  mov [tp],rax
  mov qword [dlen],0
  mov eax,[cmdb]
  cmp eax,1
  je do_area
  cmp eax,2
  je do_patch
  mov edx,[cmdb+8]
  lea rsi,[arg]
  mov byte [rsi+rdx],0
  call rd
  xor eax,eax
  lea rdi,[fsno]
  mov ecx,4
  rep stosq
  mov eax,[cmdb]
  cmp eax,3
  je do_open
  cmp eax,4
  je do_find
  cmp eax,5
  je do_list
  cmp eax,6
  je do_load
  cmp eax,7
  je do_check
  cmp eax,8
  je do_close
  cmp eax,9
  je do_fail
  cmp eax,10
  je do_left
  cmp eax,11
  je do_dump
  cmp eax,12
  je do_state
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
.r: ret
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
.r: ret

do_area:
  mov eax,[cmdb+4]
  mov [bkn],rax
  mov edx,eax
  shl edx,12
  lea rsi,[area]
  cmp dword [cmdb+12],1
  jne .rd
  cmp eax,AREA_MAX/4096
  ja next                       ; only said to be so large: nothing of it is there
  mov ecx,edx
  mov rdi,rsi
  xor eax,eax
  rep stosb
  jmp next
.rd:
  call rd
  jmp next
do_patch:
  mov eax,[cmdb+4]
  shl rax,12
  lea rsi,[area]
  add rsi,rax
  mov edx,[cmdb+8]
  call rd
  jmp next
do_fail:
  mov ecx,[cmdb+8]
  shr ecx,2
  mov [nfail_],rcx
  lea rsi,[arg]
  lea rdi,[faill]
  rep movsd
  jmp next

%macro sent 1                   ; call it with the registers it must keep set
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
do_open:
  lea rsi,[arg]
  mov ecx,[cmdb+8]
  sent fs_open
do_find:
  lea rsi,[arg]
  sent fs_find
do_list:
  lea rsi,[arg]
  lea rdi,[entry]
  sent fs_list
do_load:
  lea rsi,[arg]
  mov ecx,[cmdb+4]
  lea rdi,[data]
  lea rdx,[rdi+rcx]
  mov dword [rdx],GUARDV        ; right behind the room there is
  sent fs_load
do_check:
  sent fs_check
do_close:
  sent fs_close
do_left:                        ; keys and nodes: anything but zero? And how deep the stack ever went
  xor edx,edx
  lea rsi,[ff_sec]
  mov ecx,FF_SEC
  call .any
  cmp dword [cmdb+4],1
  je .open
  lea rax,[ff_end]
  sub rax,rsi
  cmp rax,FF_ALL-FF_SEC         ; is the number right?
  setne al
  or dl,al
  mov ecx,FF_ALL-FF_SEC
  call .any
  lea rsi,[mem]
  mov ecx,FS_SIZE
  call .any
.open:
  mov [res+8],rdx
  lea rsi,[sstk]
  xor ecx,ecx
.d:
  cmp byte [rsi+rcx],0x77
  jne .deep
  inc rcx
  cmp ecx,STACK
  jb .d
.deep:
  mov eax,STACK
  sub rax,rcx
  mov [fsno],rax
  mov qword [res],0
  jmp answer
.any:
  or dl,[rsi]
  inc rsi
  dec ecx
  jnz .any
  ret

do_dump:
  lea rsi,[stat0]
  lea rcx,[stat1]
  sub rcx,rsi
  lea rdi,[data]
  mov [dlen],rcx
  rep movsb
  lea rsi,[sstk]
  mov ecx,STACK
  add [dlen],rcx
  rep movsb
  mov qword [res],0
  jmp answer
do_state:
  mov rax,[ff_slot]
  mov [fsno],rax
  mov rax,[ff_gen]
  mov [fssize],rax
  mov rax,[ff_next]
  mov [fschanged],rax
  lea rdi,[data]
  mov rsi,[ff_now]
  mov rcx,[bkn]
  add rcx,63
  shr rcx,6
  mov rdx,rcx
  shl rcx,4
  mov [dlen],rcx
  mov rcx,rdx
  rep movsq
  xor eax,eax
  mov rsi,[ff_before]
  test rsi,rsi
  jz .none
  mov eax,1
  mov rcx,rdx
  rep movsq
.none:
  mov [fskind],rax
  mov qword [res],0
  jmp answer

after:
  mov [res+8],rax
  setc [res]
  mov byte [res+1],0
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
  jne .lost
  cmp dword [guard1],GUARDV
  jne .lost
  cmp dword [guard2],GUARDV
  jne .lost
  cmp dword [cmdb],6
  jne answer
  mov ecx,[cmdb+4]
  lea rdi,[data]
  cmp dword [rdi+rcx],GUARDV
  jne .lost
  mov eax,[res+8]
  mov [dlen],rax
  cmp byte [res],0
  je answer
  mov [dlen],rcx                ; failed: all of the room, to see that nothing is in it
  jmp answer
.lost:
  mov byte [res+1],1
answer:
  cmp byte [res],0
  je .ok
  mov rsi,[fserr]               ; the reason, after what was told
  test rsi,rsi
  jz .ok
  mov al,'E'
  call puttext
.ok:
  lea rsi,[fsno]
  lea rdi,[res+16]
  mov ecx,4
  rep movsq
  mov rax,[fsnotes]
  mov [res+48],eax
  mov rax,[fsbad]
  mov [res+52],eax
  mov rax,[tp]
  lea rcx,[text]
  sub rax,rcx
  mov [res+56],eax
  mov rax,[dlen]
  mov [res+60],eax
  lea rsi,[res]
  mov edx,64
  call wr
  lea rsi,[text]
  mov edx,[res+56]
  call wr
  lea rsi,[data]
  mov edx,[dlen]
  call wr
  mov ecx,[dlen]
  cmp dword [cmdb],6
  jne .z
  mov ecx,[cmdb+4]
.z:                             ; the next one finds zeros
  lea rdi,[data]
  xor eax,eax
  add ecx,8
  rep stosb
  jmp next

puttext:                        ; al = what it is, rsi = asciz: as one record, length first
  mov rdi,[tp]
  mov [rdi],al
  lea rdx,[rdi+5]
  xor ecx,ecx
.l:
  mov al,[rsi+rcx]
  test al,al
  jz .e
  mov [rdx+rcx],al
  inc ecx
  jmp .l
.e:
  mov [rdi+1],ecx
  add rdx,rcx
  mov [tp],rdx
  ret
say:
  mov al,'S'
  call puttext
spoil:                          ; a callback may change all of these
  mov rax,-1
  mov rcx,rax
  mov rdx,rax
  mov rsi,rax
  mov rdi,rax
  mov r8,rax
  mov r9,rax
  mov r10,rax
  mov r11,rax
  ret
entry:                          ; name, then four numbers
  mov rdi,[tp]
  mov byte [rdi],'L'
  lea eax,[rcx+32]
  mov [rdi+1],eax
  add rdi,5
  push rcx
  lea rax,[text+TEXT_MAX-8192]
  cmp rdi,rax
  ja exit
  mov rdx,rsi
  lea rsi,[fsno]
  mov ecx,4
  rep movsq
  mov rsi,rdx
  pop rcx
  rep movsb
  mov [tp],rdi
  jmp spoil

pb_poll:
  call spoil
  mov eax,[cmdb+4]
  neg eax                       ; CF if not 0
  ret
blk_read:                       ; as in blk.inc
  test rcx,rcx
  jz .bad
  cmp rcx,[bkn]
  ja .bad
  mov rdx,[bkn]
  sub rdx,rcx
  cmp rax,rdx
  ja .bad
  lea r8,[faill]
  mov r9,[nfail_]
.f:                             ; is one of them in the list?
  dec r9
  js .go
  mov r10d,[r8+r9*4]
  cmp r10,rax
  jb .f
  lea r11,[rax+rcx]
  cmp r10,r11
  jae .f
  jmp .bad
.go:
  shl rax,12
  shl rcx,9
  lea rsi,[area]
  add rsi,rax
  rep movsq
  call spoil
  clc
  ret
.bad:
  call spoil
  stc
  ret
%include "crypto.inc"
%include "seal.inc"
%include "fs.inc"
align 16, db 0
fsize equ $-$$
absolute $
alignb 16
cmdb: resb 16
res: resb 64
arg: resb 65536+16
faill: resb 65536
tp: resq 1
dlen: resq 1
spsave: resq 1
nfail_: resq 1
bkn: resq 1
FSMEM: resq 1
stat0:
%include "crypto_bss.inc"
%include "seal_bss.inc"
%include "fs_bss.inc"
stat1:
alignb 16
sstk: resb STACK
sstktop:
alignb 4096
resb 4088
guard1: resq 1
mem: resb FS_SIZE
guard2: resq 1
data: resb DATA_MAX+16
text: resb TEXT_MAX
area: resb AREA_MAX
