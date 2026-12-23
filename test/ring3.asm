; What programs may and may not do. rcx=image rdx=system table r8=output r9=size r10=services
;;; overrun
  ; a back buffer that is drawn past its end, as in the crash this was written for
  push rbx
  sub rsp,48
  mov rbx,[rdx+96]
  mov ecx,2
  mov edx,0x10000
  lea r8,[rsp+40]
  call [rbx+64]
  mov rdi,[rsp+40]
  mov rax,0x0002020800020208
  mov rcx,-1
  rep stosq
;;; firmware
  mov rax,[rdx+96]
  mov qword [rax+64],0
  ret
;;; null
  xor eax,eax
  mov [rax],eax
  ret
;;; secret
  sub r8,0x3000                 ; fumeos's own data, below the output buffer
  mov rax,[r8]
  ret
;;; wild
  mov eax,0x100000
  jmp rax
;;; badstack
  xor esp,esp
  push rax
;;; deep
l: push rax
  jmp l
;;; cli
  cli
  ret
;;; int3
  int3
;;; heap
  push rbx
  push rdi
  sub rsp,40
  mov rbx,[rdx+96]
  mov ecx,2
  mov edx,5000000
  lea r8,[rsp+32]
  call [rbx+64]
  test rax,rax
  jnz .r
  mov rdi,[rsp+32]
  mov ecx,5000000
  mov al,0x5A
  rep stosb
  mov rcx,[rsp+32]
  call [rbx+72]                 ; FreePool checks its own bookkeeping
  test rax,rax
  jnz .r
  mov eax,0x600D
.r:
  add rsp,40
  pop rdi
  pop rbx
  ret
;;; pixels
  push rdi
  sub rsp,48
  mov rax,[rdx+96]
  lea rcx,[gop]
  xor edx,edx
  lea r8,[rsp+40]
  call [rax+320]
  mov rax,[rsp+40]
  mov rax,[rax+24]
  mov rdi,[rax+24]
  mov rcx,[rax+32]
  shr rcx,2
  mov eax,0x00FF8000
  rep stosd
  mov eax,0x600D
  add rsp,48
  pop rdi
  ret
section .data
gop: dd 0x9042A9DE
  dw 0x23DC,0x4A38
  db 0x96,0xFB,0x7A,0xDE,0xD0,0x80,0x51,0x6A
;;; timer
  ; a timer waited for, 20 times. One that calls the program back is refused (evcall)
  push rbx
  push rsi
  sub rsp,56
  mov rbx,[rdx+96]
  mov ecx,0x80000000
  xor edx,edx
  xor r8d,r8d
  xor r9d,r9d
  lea rax,[ev]
  mov [rsp+32],rax
  call [rbx+80]
  mov rcx,[ev]
  mov edx,1
  mov r8d,100000
  call [rbx+88]
  mov esi,20
.w:
  mov ecx,1
  lea rdx,[ev]
  lea r8,[n]
  call [rbx+96]
  test rax,rax
  jnz .r
  dec esi
  jnz .w
  mov rcx,[ev]
  call [rbx+112]
  mov eax,0x600D
.r:
  add rsp,56
  pop rsi
  pop rbx
  ret
section .data
ev: dq 0
n: dq 0
;;; ports
  mov al,0
  out 0x70,al
  in al,0x71                    ; the clock's seconds
  mov eax,0x600D
  ret
;;; keyspin
  ; waits for a key, then keeps the processor to itself: every clock tick arrives in ring 3
  push rbx
  sub rsp,32
  mov rbx,r10
  mov ecx,50
  call [rbx+8]
  mov ecx,300000000
.l:
  dec rcx
  jnz .l
  mov eax,0x600D
  add rsp,32
  pop rbx
  ret
;;; net
  ; the network services, one after another; returns the number of the step that failed, or 0x600d
  push rbx
  push rsi
  push rdi
  push r12
  sub rsp,40
  mov rbx,r10
  mov rdi,r8
  mov esi,1
  lea rcx,[rel addr]
  call [rbx+0x60]               ; resolve
  cmp eax,0x0202000A
  jne .r
  inc esi
  mov ecx,eax
  mov edx,2000
  call [rbx+0x68]               ; ping
  test rax,rax
  js .r
  inc esi
  lea rcx,[rel addr]
  mov edx,8088
  xor r8d,r8d
  call [rbx+0x70]               ; connect
  test rax,rax
  jnz .r
  inc esi
  lea rcx,[rel req]
  mov edx,req_len
  call [rbx+0x78]               ; send
  test rax,rax
  jnz .r
  inc esi
  rdtsc                         ; the processor is ours for a second (QEMU counts nanoseconds); the answer comes meanwhile
  shl rdx,32
  or rax,rdx
  lea r9,[rax+1000000000]
.spin:
  rdtsc
  shl rdx,32
  or rax,rdx
  cmp rax,r9
  jb .spin
  mov rcx,rdi
  mov edx,1000
  xor r8d,r8d                   ; no waiting: there already, or not
  call [rbx+0x80]               ; recv
  test rax,rax
  jle .r
  inc esi
.more:
  add rdi,rax
  mov rcx,rdi
  mov edx,1000
  mov r8d,5000
  call [rbx+0x80]
  test rax,rax
  jg .more
  jnz .r                        ; 0: the server closed it, as it should
  inc esi
  call [rbx+0x88]               ; close
  lea rcx,[rel url]
  mov rdx,rdi
  mov r8d,1000
  call [rbx+0x90]               ; get
  cmp rdx,200
  jne .r
  test rax,rax
  jle .r
  add rdi,rax
  inc esi
  lea rcx,[rel addr]            ; TLS by hand: a request, the start of the answer
  mov edx,8443
  mov r8d,1
  call [rbx+0x70]
  cmp rax,-1                    ; the certificate is not for this address
  jne .r
  inc esi
  mov rcx,rdi
  mov edx,200
  call [rbx+0x98]               ; why
  test rax,rax
  jle .r
  add rdi,rax
  inc esi
  lea rcx,[rel name]
  mov edx,8443
  mov r8d,1
  call [rbx+0x70]
  test rax,rax
  jnz .r
  inc esi
  lea rcx,[rel req2]
  mov edx,req2_len
  call [rbx+0x78]
  test rax,rax
  jnz .r
  inc esi
  mov rcx,rdi
  mov edx,12
  mov r8d,5000
  call [rbx+0x80]
  cmp rax,12
  jne .r
  add rdi,rax
  inc esi
  mov rcx,rdi                   ; and left open: fumeos closes it when we are gone
  mov edx,500
  call [rbx+0x58]               ; netinfo
  test rax,rax
  jle .r
  mov esi,0x600D
.r:
  cmp esi,10                    ; no connection by name: the reason, for whoever reads the test's log
  jne .e
  mov rcx,rdi
  mov edx,200
  call [rbx+0x98]
.e:
  mov eax,esi
  add rsp,40
  pop r12
  pop rdi
  pop rsi
  pop rbx
  ret
section .data
addr: db '10.0.2.2',0
name: db 'mock.test',0
url: db 'https://a.wild.test:8443/page?x=1',0
req: db 'GET /hello HTTP/1.0',13,10,13,10
req_len equ $-req
req2: db 'GET /page HTTP/1.0',13,10,'Host: mock.test',13,10,13,10
req2_len equ $-req2
;;; atkproto
  ; files, disks, devices, settings, the network cards, other cores: none may be found or called
  push rbx
  push rsi
  push rdi
  push r12
  sub rsp,56
  mov rbx,[rdx+96]
  mov r12,[rdx+88]
  xor edi,edi
  lea rsi,[guids]
.l:
  mov rcx,rsi
  xor edx,edx
  lea r8,[rsp+40]
  call [rbx+320]
  test rax,rax
  jz .got
  mov ecx,2                     ; LocateHandleBuffer
  mov rdx,rsi
  xor r8d,r8d
  lea r9,[rsp+40]
  lea rax,[rsp+48]
  mov [rsp+32],rax
  call [rbx+312]
  test rax,rax
  jz .got
  add rsi,16
  lea rax,[gend]
  cmp rsi,rax
  jb .l
  mov esi,72                    ; the settings: read, list, write; and the restart
.rt:
  cmp esi,104
  ja .bs
  lea rcx,[gend]
  lea rdx,[guids]
  xor r8d,r8d
  xor r9d,r9d
  call [r12+rsi]
  test rax,rax
  jns .got
  add esi,8
  jmp .rt
.bs:                            ; load and start images, connect and install drivers
  lea rsi,[offs]
.b2:
  movzx eax,word [rsi]
  test eax,eax
  jz .ok
  xor ecx,ecx
  lea rdx,[guids]
  xor r8d,r8d
  xor r9d,r9d
  call [rbx+rax]
  test rax,rax
  jns .got
  add rsi,2
  jmp .b2
.ok:
  mov eax,0x600D
.got:
  add rsp,56
  pop r12
  pop rdi
  pop rsi
  pop rbx
  ret
align 8
guids:
  dd 0x964E5B22
  dw 0x6459,0x11D2
  db 0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B  ; files
  dd 0x964E5B21
  dw 0x6459,0x11D2
  db 0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B  ; blocks of a disk
  dd 0xCE345171
  dw 0xBA0B,0x11D2
  db 0x8E,0x4F,0x00,0xA0,0xC9,0x69,0x72,0x3B  ; bytes of a disk
  dd 0x4CF5B200
  dw 0x68B8,0x4CA5
  db 0x9E,0xEC,0xB2,0x3E,0x3F,0x50,0x02,0x9A  ; a device on the bus
  dd 0x2F707EBB
  dw 0x4A1A,0x11D4
  db 0x9A,0x38,0x00,0x90,0x27,0x3F,0xC1,0x4D  ; the bus itself
  dd 0xA19832B9
  dw 0xAC25,0x11D3
  db 0x9A,0x2D,0x00,0x90,0x27,0x3F,0xC1,0x4D  ; a network card
  dd 0x3FDDA605
  dw 0xA76E,0x4F46
  db 0xAD,0x29,0x12,0xF4,0x53,0x1B,0x3D,0x08  ; the other cores
  dd 0x5B1B31A1
  dw 0x9562,0x11D2
  db 0x8E,0x3F,0x00,0xA0,0xC9,0x69,0x72,0x3B  ; a loaded image
section .data
gend: dw 'x',0
offs: dw 128,144,200,208,224,264,280,344,0
;;; atkmem
  ; fumeos and the firmware asked to read or write fumeos's memory for the program
  push rbx
  push rsi
  push rdi
  push r12
  push r13
  sub rsp,96
  mov rbx,[rdx+96]
  mov r12,r10
  mov rdi,r8                    ; its output buffer, which it may use
  lea r13,[r8-0x3000]           ; fumeos's own data below it
  mov esi,1
  mov rcx,rdi                   ; 1 CopyMem out
  mov rdx,r13
  mov r8d,64
  call [rbx+352]
  test rax,rax
  jns .got
  inc esi
  mov rcx,r13                   ; 2 CopyMem in
  mov rdx,rdi
  mov r8d,64
  call [rbx+352]
  test rax,rax
  jns .got
  inc esi
  mov rcx,r13                   ; 3 SetMem
  mov edx,64
  xor r8d,r8d
  call [rbx+360]
  test rax,rax
  jns .got
  inc esi
  mov rcx,r13                   ; 4 print it
  call [r12]
  test rax,rax
  jns .got
  inc esi
  lea rcx,[doc]                 ; 5 save it as a document
  mov rdx,r13
  mov r8d,64
  call [r12+24]
  test rax,rax
  jns .got
  inc esi
  lea rcx,[doc]                 ; 6 from allowed memory, on into what is not
  mov rdx,rdi
  mov r8,-1
  call [r12+24]
  test rax,rax
  jns .got
  inc esi
  mov rcx,r13                   ; 7 send it
  mov edx,64
  call [r12+0x78]
  test rax,rax
  jns .got
  inc esi
  mov rcx,r13                   ; 8 free it
  call [rbx+72]
  test rax,rax
  jns .got
  inc esi
  mov rcx,r13                   ; 9 the time, over it
  xor edx,edx
  mov rax,[rbx-0x200+88]        ; the runtime table's address, from the system table in the same page
  call [rax+24]
  test rax,rax
  jns .got
  inc esi
  mov ecx,2                     ; 10 AllocatePool, the answer over it
  mov edx,64
  mov r8,r13
  call [rbx+64]
  test rax,rax
  jns .got
  inc esi
  mov rcx,r13                   ; 11 a list of documents over it
  mov edx,256
  call [r12+32]
  test rax,rax
  jns .got
  mov eax,0x600D
  jmp .r
.got:
  mov eax,esi
.r:
  add rsp,96
  pop r13
  pop r12
  pop rdi
  pop rsi
  pop rbx
  ret
section .data
doc: db 'stolen',0
;;; atkpath
  ; the key file by way of the documents
  push rbx
  push rsi
  push rdi
  sub rsp,32
  mov rbx,r10
  mov rdi,r8
  lea rsi,[names]
.l:
  mov rcx,rsi
  mov rdx,rdi
  mov r8d,4096
  call [rbx+16]
  test rax,rax
  jns .r
.n:
  lodsb
  test al,al
  jnz .n
  cmp byte [rsi],0
  jne .l
  mov eax,0x600D
.r:
  add rsp,32
  pop rdi
  pop rsi
  pop rbx
  ret
section .data
names: db '..\fumeos.key',0,'\fumeos.key',0,'../fumeos.key',0,'..\..\fumeos.key',0,'..',0,'wifi',0,'..\wifi',0,0
;;; atkgop
  ; pictures drawn from, and copied to, memory that is not its own
  push rbx
  push rsi
  sub rsp,104
  mov [rsp+96],r8
  mov rax,[rdx+96]
  lea rcx,[gop]
  xor edx,edx
  lea r8,[rsp+88]
  call [rax+320]
  mov rbx,[rsp+88]
  mov esi,1
.l:                             ; 1: screen to fumeos's memory; 2: the other way
  mov rcx,rbx
  mov rdx,[rsp+96]
  sub rdx,0x3000
  mov r8d,esi
  call .blt
  test rax,rax
  jns .r
  inc esi
  cmp esi,3
  jb .l
  mov rcx,rbx                   ; and past the end of its own
  mov rdx,[rsp+96]
  mov r8d,2
  mov qword [rsp+64],0
  call .big
  test rax,rax
  jns .r
  mov eax,0x600D
.r:
  add rsp,104
  pop rsi
  pop rbx
  ret
.blt:
  xor r9d,r9d
  mov [rsp+8+32],r9
  mov [rsp+8+40],r9
  mov [rsp+8+48],r9
  mov qword [rsp+8+56],8
  mov qword [rsp+8+64],8
  mov [rsp+8+72],r9
  jmp .go
.big:
  xor r9d,r9d
  mov [rsp+8+32],r9
  mov [rsp+8+40],r9
  mov [rsp+8+48],r9
  mov qword [rsp+8+56],1000
  mov qword [rsp+8+64],700
  mov [rsp+8+72],r9
.go:
  mov rax,[rcx+16]
  jmp rax
section .data
gop: dd 0x9042A9DE
  dw 0x23DC,0x4A38
  db 0x96,0xFB,0x7A,0xDE,0xD0,0x80,0x51,0x6A
;;; atkold
  ; memory it is given must not hold what was there before
  push rbx
  push rdi
  sub rsp,40
  mov rbx,[rdx+96]
  mov ecx,2
  mov edx,0x2000000
  lea r8,[rsp+32]
  call [rbx+64]
  test rax,rax
  jnz .r
  mov rdi,[rsp+32]
  mov ecx,0x2000000/8
  xor eax,eax
  repe scasq
  jne .r
  mov eax,0x600D
.r:
  add rsp,40
  pop rdi
  pop rbx
  ret
;;; atkcall
  ; the firmware's code called directly, found through the memory map
  push rbx
  sub rsp,48
  mov rax,[rdx+96]
  mov qword [sz],32768
  lea rcx,[sz]
  lea rdx,[map]
  lea r8,[k]
  lea r9,[ds1]
  lea r10,[v]
  mov [rsp+32],r10
  call [rax+56]
  lea rax,[map]
.l:
  cmp dword [rax],3             ; boot services code
  je .go
  add rax,[ds1]
  jmp .l
.go:
  mov rax,[rax+8]
  call rax
  mov eax,0xBAD
  add rsp,48
  pop rbx
  ret
section .data
sz: dq 0
k: dq 0
ds1: dq 0
v: dq 0
map:                            ; (what follows the program is its own too)
;;; atkret
  ; a service made to return into fumeos, with fumeos's rights
  lea rcx,[t]
  lea rax,[r8-0x3000]
  push rax
  jmp [r10]
section .data
t: db 'x',0
;;; atkread
  ; the firmware's memory read: the image's handle lies in it
  mov rax,[rcx]
  ret
;;; atkport
  ; the bus's settings, by its ports
  mov dx,0xCF8
  mov eax,0x80000000
  out dx,eax
  mov eax,0xBAD
  ret
;;; atkevent
  ; a callback, which would run with the firmware's rights
  sub rsp,56
  mov rax,[rdx+96]
  mov ecx,0x80000200
  mov edx,8
  lea r8,[cb]
  xor r9d,r9d
  lea r10,[e]
  mov [rsp+32],r10
  call [rax+80]
  test rax,rax
  jns .r
  mov eax,0x600D
.r:
  add rsp,56
  ret
cb: ret
section .data
e: dq 0
;;; leave
  ; leaves a mark everywhere it can, for the next program to look for
  mov rax,0x1122334455667788
  not rax
  lea rdi,[mend]
  and rdi,-16
  add rdi,16
  lea rcx,[mend]
  and rcx,-0x200000
  add rcx,0x400000
  sub rcx,rdi
  shr rcx,3
  rep stosq
  lea rdi,[rsp-200000]
  and rdi,-8
  mov ecx,24000
  rep stosq
  mov rbx,rax
  mov rbp,rax
  mov r12,rax
  mov r15,rax
  movq xmm3,rax
  movq xmm9,rax
  movq xmm15,rax
  mov eax,1
  ret
section .data
mend:
;;; leftover
  ; the registers it starts with, its stack and its memory: all clean? Then what a service leaves in the registers
start:
  mov [t0],rax
  or [t0],rbx
  or [t0],rbp
  or [t0],rsi
  or [t0],rdi
  or [t0],r11
  or [t0],r12
  or [t0],r13
  or [t0],r14
  or [t0],r15
  por xmm0,xmm1
  por xmm0,xmm2
  por xmm0,xmm3
  por xmm0,xmm4
  por xmm0,xmm5
  por xmm0,xmm6
  por xmm0,xmm7
  por xmm0,xmm8
  por xmm0,xmm9
  por xmm0,xmm10
  por xmm0,xmm11
  por xmm0,xmm12
  por xmm0,xmm13
  por xmm0,xmm14
  por xmm0,xmm15
  movdqu [t1],xmm0
  mov eax,0xBAD1
  mov rcx,[t0]
  or rcx,[t1]
  or rcx,[t1+8]
  jnz .r
  lea rsi,[rsp-200000]
  and rsi,-8
  mov ecx,24000
  mov edx,0xBAD2
  call zero
  jnz .r
  lea rsi,[mend]
  mov rcx,rsi
  and rcx,-0x200000
  add rcx,0x400000
  sub rcx,rsi
  shr rcx,3
  mov edx,0xBAD3
  call zero
  jnz .r
  sub rsp,40
  mov rbx,r10
  mov r9,0x9999
  mov r10,0xAAAA
  mov r11,0xBBBB
  mov r8d,1
  movq xmm0,r9
  movq xmm5,r11
  lea rcx,[text]
  mov edx,7
  call note
  call [rbx]                    ; print
  call look
  jnz .o
  lea rcx,[host]
  mov edx,443
  call note
  call [rbx+0x70]               ; connect, with TLS
  call look
.o:
  add rsp,40
.r:
  ret
note:
  mov [t2],rcx
  mov [t2+8],rdx
  mov [t2+16],r8
  mov [t2+24],r9
  mov [t2+32],r10
  mov [t2+40],r11
  ret
look:                           ; ZF and 0x600D if the registers are the program's own as before, or 0xBAD4
  xor rcx,[t2]
  xor rdx,[t2+8]
  or rcx,rdx
  mov rdx,r8
  xor rdx,[t2+16]
  or rcx,rdx
  mov rdx,r9
  xor rdx,[t2+24]
  or rcx,rdx
  mov rdx,r10
  xor rdx,[t2+32]
  or rcx,rdx
  mov rdx,r11
  xor rdx,[t2+40]
  or rcx,rdx
  movq rdx,xmm0
  xor rdx,r9
  or rcx,rdx
  movq rdx,xmm5
  xor rdx,r11
  or rcx,rdx
  movdqa xmm6,xmm1
  por xmm6,xmm2
  por xmm6,xmm3
  por xmm6,xmm4
  movdqu [t1],xmm6
  or rcx,[t1]
  or rcx,[t1+8]
  mov eax,0xBAD4
  jnz .n
  mov eax,0x600D
.n:
  ret
zero:                           ; ZF: rcx words at rsi are 0. Else eax = edx
  xor eax,eax
.l:
  or rax,[rsi]
  add rsi,8
  dec rcx
  jnz .l
  test rax,rax
  jz .z
  mov eax,edx
.z:
  ret
section .data
text: db '.',0
host: db 'api.anthropic.com',0
align 8
t0: dq 0
t1: dq 0,0
t2: times 6 dq 0
mend:
;;; selfwrite
  ; code is locked, and so is what stands among it
  inc dword [v]
  ret
v: dd 0
;;; rundata
  ; data does not run
  lea rax,[code]
  jmp rax
section .data
code: ret
;;; atkcode
  ; a service asked to write where the program itself cannot: over its code
start:
  push rbx
  push r12
  sub rsp,40
  mov rbx,r10
  mov r12,[start]
  lea rcx,[start]
  mov edx,400
  call [rbx+0x58]               ; netinfo
  lea rcx,[start]
  mov edx,400
  call [rbx+0x20]               ; list
  mov eax,0xBAD
  cmp r12,[start]
  jne .r
  mov eax,0x600D
.r:
  add rsp,40
  pop r12
  pop rbx
  ret
;;; atkstack
  ; services run on the program's stack: one set right behind the code, for them to run down into it
  lea rcx,[t]
  lea rsp,[t+4096]
  call [r10]
  mov eax,0xBAD
  ret
section .data
t: db 'x',0
;;; afterkey
  ; back from the key service, 200 times: in ring 3 at once, and with its registers left alone from then on
  push rbx
  push rsi
  sub rsp,40
  mov rbx,r10
  mov esi,200
.l:
  xor ecx,ecx
  call [rbx+8]
  mov ax,cs
  and eax,3
  cmp eax,3
  mov eax,0xBAD0
  jne .r
  mov ecx,0x1234
  mov r8d,0x5678
  mov r11d,200000
.s:
  cmp ecx,0x1234
  jne .w
  cmp r8d,0x5678
  jne .w
  dec r11d
  jnz .s
  dec esi
  jnz .l
  mov eax,0x600D
.r:
  add rsp,40
  pop rsi
  pop rbx
  ret
.w:
  mov eax,0xBAD1
  jmp .r
;;; peek
  ; the user's document, twice: one question
  push rbx
  push rdi
  sub rsp,40
  mov rbx,r10
  mov rdi,r8
  call .get
  call .get
  add rsp,40
  pop rdi
  pop rbx
  ret
.get:
  sub rsp,40
  lea rcx,[doc]
  mov rdx,rdi
  mov r8d,100
  call [rbx+0x10]
  add rsp,40
  ret
section .data
doc: db 'Secret.txt',0
;;; peek2
  push rbx
  sub rsp,32
  lea rcx,[doc]
  mov rdx,r8
  mov r8d,100
  call [r10+0x10]
  add rsp,32
  pop rbx
  ret
section .data
doc: db 'secret.txt.',0
;;; replace
  sub rsp,40
  lea rcx,[doc]
  lea rdx,[doc]
  mov r8d,6
  call [r10+0x18]
  add rsp,40
  ret
section .data
doc: db 'SECRET.TXT',0
;;; mine
  ; a document of its own: made, read and replaced without a question
  push rbx
  push rdi
  sub rsp,40
  mov rbx,r10
  mov rdi,r8
  mov byte [n],2
.l:
  lea rcx,[doc]
  lea rdx,[doc]
  mov r8d,8
  call [rbx+0x18]
  test rax,rax
  jnz .r
  lea rcx,[doc]
  mov rdx,rdi
  mov r8d,100
  call [rbx+0x10]
  cmp rax,8
  jne .r
  dec byte [n]
  jnz .l
  mov eax,0x600D
.r:
  add rsp,40
  pop rdi
  pop rbx
  ret
section .data
doc: db 'made.txt',0
n: db 0
;;; theirs
  sub rsp,40
  lea rcx,[doc]
  mov rdx,r8
  mov r8d,100
  call [r10+0x10]
  add rsp,40
  ret
section .data
doc: db 'made.txt',0
;;; names
  sub rsp,40
  mov rcx,r8
  mov edx,1000
  call [r10+0x20]
  add rsp,40
  ret
;;; sentonto
  ; a page that sends us on to another host
  push rbx
  sub rsp,32
  mov rbx,r8
  lea rcx,[url]
  mov rdx,r8
  mov r8d,1000
  call [r10+0x90]
  add rsp,32
  pop rbx
  ret
section .data
url: db 'http://10.0.2.2:8088/redir',0
;;; quietnet
  ; look up, ping, connect: all refused, and why
  push rbx
  push rsi
  push rdi
  sub rsp,32
  mov rbx,r10
  mov rdi,r8
  xor esi,esi
  lea rcx,[name]
  call [rbx+0x60]
  test eax,eax
  jnz .r
  inc esi
  mov ecx,0x0202000A
  mov edx,1000
  call [rbx+0x68]
  cmp rax,-1
  jne .r
  inc esi
  lea rcx,[name]
  mov edx,8443
  mov r8d,1
  call [rbx+0x70]
  cmp rax,-1
  jne .r
  mov rcx,rdi
  mov edx,200
  call [rbx+0x98]
  mov esi,0x600D
.r:
  mov eax,esi
  add rsp,32
  pop rdi
  pop rsi
  pop rbx
  ret
section .data
name: db 'mock.test',0
;;; overlay
  ; the question stands over the program's picture, and leaves it as it was
  push rbx
  push rsi
  push rdi
  sub rsp,48
  mov rbx,r10
  mov rax,[rdx+96]
  lea rcx,[gop]
  xor edx,edx
  lea r8,[rsp+40]
  call [rax+320]
  mov rax,[rsp+40]
  mov rax,[rax+24]
  mov rsi,[rax+24]
  mov eax,[rax+32]
  shr eax,2
  mov [n],eax
  mov ecx,eax
  mov rdi,rsi
.f:
  lea eax,[rcx*8+rcx]
  and eax,0xFFFFFF
  stosd
  dec ecx
  jnz .f
  lea rcx,[doc]
  lea rdx,[buf]
  mov r8d,100
  call [rbx+0x10]
  test rax,rax
  js .r
  mov ecx,[n]
  mov rdi,rsi
.c:
  lea eax,[rcx*8+rcx]
  and eax,0xFFFFFF
  mov edx,[rdi]
  and edx,0xFFFFFF
  cmp eax,edx
  jne .d
  add rdi,4
  dec ecx
  jnz .c
  mov eax,0x600D
  jmp .r
.d:
  mov eax,0xBAD
.r:
  add rsp,48
  pop rdi
  pop rsi
  pop rbx
  ret
section .data
gop: dd 0x9042A9DE
  dw 0x23DC,0x4A38
  db 0x96,0xFB,0x7A,0xDE,0xD0,0x80,0x51,0x6A
doc: db 'secret.txt',0
section .bss
n: resd 1
buf: resb 104
;;; atkfs
  ; an encrypted area is open: every page a program can read, searched for its keys and what is in it. run.py puts them
  ; in, complemented, so that this program is not what is found
  push rbx
  push rbp
  push rsi
  push rdi
  push r12
  push r13
  push r14
  push r15
  sub rsp,56
  mov rbx,[rdx+96]
  mov r13,[k]
  mov r14,[k+8]
  mov r15,[k+16]
  mov rbp,[k+24]
  lea rcx,[msz]
  lea rdx,[mm]
  lea r8,[mkey]
  lea r9,[dsz]
  lea rax,[ver]
  mov [rsp+32],rax
  call [rbx+56]
  test rax,rax
  jnz .odd
  lea rsi,[mm]                  ; the machine's description is mapped, too: read as it is
.m:
  mov rax,rsi
  lea rcx,[mm]
  sub rax,rcx
  cmp rax,[msz]
  jae .probe
  mov eax,[rsi]
  sub eax,9
  cmp eax,1
  ja .mn
  mov rdi,[rsi+8]
  test rdi,rdi
  jz .mn
  mov rcx,[rsi+24]
  shl rcx,12
  call look
.mn:
  add rsi,[dsz]
  jmp .m
.probe:
  xor r12d,r12d                 ; and each page of the machine's 512 MB, if fumeos lets it be read
.p:
  lea rcx,[buf]
  mov rdx,r12
  mov r8d,4096
  call [rbx+352]                ; an error if not; else whatever the firmware's leaves there
  test rax,rax
  js .pn
  inc qword [pages]
  mov rdi,r12
  mov ecx,4096
  call look
.pn:
  add r12,4096
  cmp r12,0x20000000
  jb .p
  mov eax,0xBAD2                ; its own 4 MB at least
  cmp qword [pages],1024
  jb .r
  mov rax,[hits]
  test rax,rax
  jnz .r
  mov eax,0x600D
  jmp .r
.odd:
  mov eax,0xBAD1
.r:
  add rsp,56
  pop r15
  pop r14
  pop r13
  pop r12
  pop rdi
  pop rsi
  pop rbp
  pop rbx
  ret
look:                           ; rcx bytes at rdi
  lea rdx,[rdi+rcx-8]
  mov r8,[k+32]
.b:
  mov rax,[rdi]
  not rax
  mov ecx,1                     ; one bit for each that is found
  cmp rax,r13
  je .hit
  mov ecx,2
  cmp rax,r14
  je .hit
  mov ecx,4
  cmp rax,r15
  je .hit
  mov ecx,8
  cmp rax,rbp
  je .hit
  mov ecx,16
  cmp rax,r8
  je .hit
.n:
  inc rdi
  cmp rdi,rdx
  jbe .b
  ret
.hit:
  or [hits],rcx
  jmp .n
section .data
k: dq FSKEYS
planted: dq FSPLANT
hits: dq 0
pages: dq 0
msz: dq 32768
mkey: dq 0
dsz: dq 0
ver: dq 0
buf: times 4096 db 0
mm: times 32768 db 0
;;; atkfsread
  ; the same, without asking: straight at the place in fumeos's large block of memory where fumefs keeps what it read
  push rbx
  push rsi
  sub rsp,56
  mov rbx,[rdx+96]
  lea rcx,[msz]
  lea rdx,[mm]
  lea r8,[mkey]
  lea r9,[dsz]
  lea rax,[ver]
  mov [rsp+32],rax
  call [rbx+56]
  test rax,rax
  jnz .odd
  lea rsi,[mm]
.m:
  mov rax,rsi
  lea rcx,[mm]
  sub rax,rcx
  cmp rax,[msz]
  jae .odd
  cmp dword [rsi],2             ; data of an application, and as large as that
  jne .mn
  cmp qword [rsi+24],FSBIG
  jb .mn
  mov rax,[rsi+8]
  mov rcx,FSAT
  mov rax,[rax+rcx]
  mov eax,0xBAD
  jmp .r
.mn:
  add rsi,[dsz]
  jmp .m
.odd:
  mov eax,0xBAD1
.r:
  add rsp,56
  pop rsi
  pop rbx
  ret
section .data
msz: dq 32768
mkey: dq 0
dsz: dq 0
ver: dq 0
mm: times 32768 db 0
