; ---- the core: programs run in ring 3 under their own page tables ----
; Two address spaces, both identity mapped:
;   kroot  the firmware's own map, except that the arena cannot be executed
;   uroot  what a program sees: its arena, stack, output buffer and the screen are writable, other
;          RAM is read-only, fumeos itself and device registers are out of reach; only the arena runs
; Calling the firmware, or returning from it, therefore faults on the instruction fetch, and the
; page fault handler is the gate: it checks the target, swaps the map and the privilege level.
; Nothing needs wrapping, and firmware callbacks into a program come out right as well.
ADDRM equ 0x000FFFFFFFFFF000
NX    equ 1<<63
U_RO  equ NX|5
U_ROUC equ NX|5|0x18            ; read-only and uncached (PAT entry 3)
U_RW  equ NX|7
U_RWX equ 7
U_RX  equ 5
WCF   equ 1<<9                  ; map_range: write-combining (PAT entry 4); the CPU ignores bit 9
K_RWX equ 3

talloc:                         ; -> rax = zeroed page table, CF when out of them
  push rdi
  push rcx
  mov rdi,[ptnext]
  cmp rdi,[ptend]
  jae .no
  add qword [ptnext],4096
  push rdi
  xor eax,eax
  mov ecx,512
  rep stosq
  pop rax
  clc
  jmp .r
.no:
  mov byte [pgfail],1
  stc
.r:
  pop rcx
  pop rdi
  ret

pte_for:                        ; rsi = address, rdx = root, ecx = 30, 21 or 12 -> rax = entry, CF
  push rcx
  push r8
  push r9
  push r10
  push r11
  push r12
  mov r11d,ecx
  mov r8,rdx
  mov r9d,39
.l:
  mov r10,rsi
  mov ecx,r9d
  shr r10,cl
  and r10d,511
  lea r12,[r8+r10*8]
  cmp r9d,r11d
  je .ok
  mov r10,[r12]
  test r10b,1
  jz .new
  cmp r9d,39
  je .ptr
  test r10b,0x80
  jnz .split
.ptr:
  mov r8,ADDRM
  and r8,r10
  cmp r8,[ptpool]
  jb .clone
  cmp r8,[ptend]
  jb .down
.clone:                         ; the firmware's table: work on a copy
  call talloc
  jc .r
  push rsi
  push rdi
  mov rsi,r8
  mov rdi,rax
  mov ecx,512
  rep movsq
  pop rdi
  pop rsi
  mov r8,rax
  mov rax,~ADDRM
  and r10,rax
  or r10,r8
  mov [r12],r10
  jmp .down
.new:
  call talloc
  jc .r
  mov r8,rax
  or rax,7
  mov [r12],rax
  jmp .down
.split:                         ; one large page into 512 smaller ones
  call talloc
  jc .r
  mov r8,rax
  or rax,7
  mov [r12],rax
  lea ecx,[r9-9]
  mov eax,1
  shl rax,cl                    ; the smaller size
  cmp ecx,12
  jne .s2
  btr r10,7                     ; in a 4K entry bit 7 is the PAT bit, which large pages keep in bit 12
  btr r10,12
  jnc .s2
  bts r10,7
.s2:
  xor ecx,ecx
.s3:
  mov [r8+rcx*8],r10
  add r10,rax
  inc ecx
  cmp ecx,512
  jb .s3
.down:
  sub r9d,9
  jmp .l
.ok:
  mov rax,r12
  clc
.r:
  pop r12
  pop r11
  pop r10
  pop r9
  pop r8
  pop rcx
  ret

map_range:                      ; [rsi, rdi) into uroot with flags rdx, replacing what was there
  push rbx
  push r12
  mov r12,rdx
  mov rdx,[uroot]
  and rsi,-4096
  add rdi,4095
  and rdi,-4096
.l:
  cmp rsi,rdi
  jae .r
  mov ecx,30
  cmp byte [has1g],0
  jne .try
.two:
  mov ecx,21
.try:
  mov ebx,1
  shl rbx,cl
  lea rax,[rbx-1]
  test rsi,rax
  jnz .less
  lea rax,[rsi+rbx]
  cmp rax,rdi
  ja .less
  call pte_for
  jc .r
  mov r8,[rax]
  and r8d,0x81
  cmp r8d,1                     ; already split finer
  je .less
  mov r8,rsi
  or r8,r12
  or r8,0x80
  test r12d,WCF
  jz .set
  bts r8,12                     ; PAT bit of a large page
  jmp .set
.less:
  cmp ecx,30
  je .two
  mov ecx,12
  mov ebx,4096
  call pte_for
  jc .r
  mov r8,rsi
  or r8,r12
  test r12d,WCF
  jz .set
  or r8,0x80                    ; PAT bit of a 4K page
.set:
  mov [rax],r8
  add rsi,rbx
  jmp .l
.r:
  pop r12
  pop rbx
  ret

mm_get:                         ; refresh the memory map; CF on failure
  mov qword [mmsz],MM_SIZE
  bs GetMemoryMap,@mmsz,@mmap,@mmkey,@mmds,@mmver
  neg rax
  ret

fb_flags:                       ; rdx = flags for the framebuffer: write-combining once PAT is set up
%ifndef ARM
  cmp byte [gt_wc],0
  je .r
  or rdx,WCF
%endif
.r: ret

fb_get:                         ; -> rsi, rdi = the framebuffer's range, empty if there is none
  bs LocateProtocol,@g_gop,0,@gop
  xor esi,esi
  xor edi,edi
  test rax,rax
  jnz .r
  mov rax,[gop]
  mov rax,[rax+24]
  mov rsi,[rax+24]
  mov rdi,[rax+32]
  add rdi,rsi
.r: ret

prot_build:                     ; build both maps. Leaves [xprot] 0 if this machine cannot do it.
  push rbx
  push r12
  mov byte [xprot],0
  mov byte [pgfail],0
  mov rax,cr4
  bt eax,12                     ; five-level paging: not handled
  jc .r
  mov eax,0x80000001
  cpuid
  bt edx,20                     ; no-execute
  jnc .r
  bt edx,26
  setc [has1g]
  mov rax,[ptpool]
  mov [ptnext],rax
  call talloc
  mov [uroot],rax
  ; The firmware keeps its own map while a program runs: it may change it then (a driver making
  ; a buffer uncached, a page read-only), and on a copy those changes would be lost. Only the
  ; arena's 2 MB entries get the no-execute bit, so a jump into the program faults and switches
  ; maps. On a machine that maps it with 1 GB pages, fall back to a private copy.
  mov qword [knxn],0
  mov rax,cr3
  mov rdx,ADDRM
  and rax,rdx
  mov [kroot],rax
  mov rsi,[ARENA]
.f:
  mov rax,[kroot]
  mov rcx,rsi
  shr rcx,39
  and ecx,511
  mov rax,[rax+rcx*8]
  test al,1
  jz .copy
  and rax,rdx
  mov rcx,rsi
  shr rcx,30
  and ecx,511
  mov rax,[rax+rcx*8]
  test al,1
  jz .copy
  test al,0x80
  jnz .copy
  and rax,rdx
  mov rcx,rsi
  shr rcx,21
  and ecx,511
  lea rax,[rax+rcx*8]
  mov rcx,[rax]
  test cl,1
  jz .copy
  bt rcx,63
  jc .fn                        ; not executable already
  mov rcx,[knxn]
  cmp ecx,KNX_MAX
  jae .copy
  lea r8,[knxp]
  mov [r8+rcx*8],rax
  inc qword [knxn]
.fn:
  add rsi,M2
  cmp rsi,[aend]
  jb .f
  jmp .mapped
.copy:
  mov qword [knxn],0
  call talloc
  mov [kroot],rax
  mov rdi,rax
  mov rsi,cr3
  and rsi,-4096
  mov ecx,512
  rep movsq
  mov byte [kcopy],1
  jmp .mm
.mapped:
  mov byte [kcopy],0
.mm:
  call mm_get
  jc .r
  lea rbx,[mmap]
  mov r12,rbx
  add r12,[mmsz]
.d:
  cmp rbx,r12
  jae .dd
  mov eax,[rbx]                 ; what describes the machine (ACPI). Not the rest: files, keys and passwords
  sub eax,9                     ; pass through the firmware's memory
  cmp eax,1
  ja .dn
  mov rsi,[rbx+8]
  mov rdi,[rbx+24]
  shl rdi,12
  add rdi,rsi
  test rsi,rsi
  jnz .dm
  mov esi,4096                  ; leave page 0 out, to catch null pointers
.dm:
  ; Uncached: through a cached view the processor reads ahead into drivers' DMA buffers on its
  ; own, and the driver then sees stale copies of what its card wrote (Apple's Wi-Fi gives up)
  mov rdx,U_ROUC
  call map_range
.dn:
  add rbx,[mmds]
  jmp .d
.dd:
  call wt_ftss                  ; the firmware's task segment holds the stacks we lend it: for the processor
  test rsi,rsi                  ; to find, not for the program
  jz .nots
  lea rdi,[rsi+8192]
  mov edx,K_RWX
  call map_range
.nots:
  call fb_get
  mov rdx,U_RW
  call fb_flags
  call map_range
  lea rsi,[image]
  lea rdi,[rsi+image_size]
  mov edx,K_RWX
  call map_range
  mov rsi,[REQ]
  lea rdi,[rsi+BIG_SIZE]
  mov edx,K_RWX
  call map_range
  mov rsi,[pstk]
  lea rdi,[rsi+PSTK_SIZE]
  mov rdx,U_RW
  call map_range
  lea rsi,[outbuf]
  lea rdi,[rsi+OUT_SIZE]
  mov rdx,U_RW
  call map_range
  lea rsi,[svct]
  lea rdi,[rsi+8192]            ; and the tables behind it
  mov rdx,U_RO
  call map_range
  mov rsi,[ARENA]
  mov rdi,[xcend]
  mov edx,U_RX
  call map_range
  mov rsi,[xcend]
  mov rdi,[aend]
  mov rdx,U_RW                  ; what is not code does not run
  cmp rsi,[ARENA]
  jne .rw
  mov edx,U_RWX                 ; hex, and apps from before: one region for all
.rw:
  call map_range
  cmp byte [kcopy],0
  je .kd
  mov rsi,[ARENA]
.k:
  mov rdx,[kroot]
  mov ecx,21
  call pte_for
  jc .r
  mov rdx,NX|0x83
  or rdx,rsi
  mov [rax],rdx
  add rsi,M2
  cmp rsi,[aend]
  jb .k
.kd:
  cmp byte [pgfail],0
  jne .r
  mov byte [xprot],1
.r:
  pop r12
  pop rbx
  ret

prot_enter:                     ; interrupts off. Own GDT and TSS; the private map if there is one
  mov rax,cr4                   ; rdtsc for everyone: Apple's firmware sets CR4.TSD, and its own
  mov [ocr4],rax                ; timer code (the Wi-Fi driver's poll) then faults when it runs
  btr rax,2                     ; on the program's behalf. SMEP and SMAP off too: firmware code
  btr rax,20                    ; may run on, or touch, pages the program owns
  btr rax,21
%ifdef STALE                    ; tests: no global pages, as on the Mac it seems
  btr rax,7
%endif
  mov cr4,rax
  sgdt [ogdt]
  str [otr]
  mov [kcs],cs
  mov [kss],ss
  mov [kds],ds
  mov [kes],es
  mov [kfs],fs
  mov [kgs],gs
  lea rdi,[gdt]
  mov rsi,[ogdt+2]
  movzx ecx,word [ogdt]
  inc ecx
  mov eax,1024
  cmp ecx,eax
  cmova ecx,eax
  rep movsb
  lea rax,[gdt]
  sub rdi,rax
  add edi,7
  and edi,-8                    ; our descriptors follow the firmware's
  lea ecx,[rdi+3]
  mov [ucs],ecx
  add ecx,8
  mov [uss],ecx
  add rax,rdi
  mov rdx,0x00AFFB000000FFFF
  mov [rax],rdx
  mov rdx,0x00CFF3000000FFFF
  mov [rax+8],rdx
  lea rcx,[tss]
  mov rdx,rcx
  shr rdx,32
  mov [rax+24],rdx
  mov word [rax+16],TSS_SIZE-1
  mov [rax+18],cx
  shr ecx,16
  mov [rax+20],cl
  mov word [rax+21],0x0089
  mov [rax+23],ch
  lea ecx,[rdi+31]
  mov [ngdt],cx
  lea rax,[gdt]
  mov [ngdt+2],rax
  mov rax,[irqtop]
  mov [tss+4],rax               ; stack for interrupts out of ring 3
  mov rax,[isttop]
  mov [tss+36],rax              ; stack for exceptions, good even when the program's is not
  mov word [tss+102],TSS_SIZE   ; no port bitmap: in and out fault, and xtrap does them for the program
  mov byte [tss+TSS_SIZE-1],0xFF
  lgdt [ngdt]
  ; The task register stays the firmware's where it has one: Apple's Wi-Fi driver leaves the network
  ; within a minute when ours is loaded, and is fine with its own given our stacks. So its task segment
  ; lends the program our two stacks, and gets its own fields back in prot_leave
  mov qword [ltss],0
%ifdef OWNTSS                   ; tests: as with our own Wi-Fi driver
  jmp .own
%endif
  cmp byte [bcmon],0            ; with our own Wi-Fi driver that reason is gone, and Apple's segment has
  jne .own                      ; been seen to lose our stack: the next clock tick then had none
  movzx ecx,word [otr]
  and ecx,-8
  jz .own
  cmp cx,[ogdt]
  ja .own
  cmp ecx,1024-16
  ja .own
  lea rsi,[gdt]
  add rsi,rcx
  movzx eax,word [rsi+2]
  movzx edx,byte [rsi+4]
  shl edx,16
  or eax,edx
  movzx edx,byte [rsi+7]
  shl edx,24
  or eax,edx
  mov edx,[rsi+8]
  shl rdx,32
  or rax,rdx
  jz .own
  mov [ltss],rax
  mov rsi,rax
  mov rax,[rsi+4]
  mov [ltsav],rax
  mov rax,[rsi+36]
  mov [ltsav+8],rax
  mov rax,cr0
  mov rdx,rax
  btr rax,16                    ; it may sit in read-only memory
  mov cr0,rax
  mov rax,[irqtop]
  mov [rsi+4],rax
  mov rax,[isttop]
  mov [rsi+36],rax
%ifdef NOSTACK                  ; tests: as if it had lost it
  mov qword [rsi+4],0
%endif
  mov cr0,rdx
  jmp .tr
.own:
  lea eax,[rdi+16]
  ltr ax
.tr:
  lea rdi,[idt]
  xor ecx,ecx
.g:
  mov al,1
  cmp ecx,2
  je .g0
  cmp ecx,32
  jb .g1
.g0:
  xor eax,eax
.g1:
  mov [rdi+4],al
  add rdi,16
  inc ecx
  cmp ecx,256
  jb .g
  or byte [idt+3*16+5],0x60     ; int3 is allowed from ring 3
  mov byte [umode],0
  cmp byte [xprot],0
  je .r
  mov ecx,0xC0000080
  rdmsr
  bts eax,11
  wrmsr
  mov rax,cr3
  mov [ocr3],rax
  mov rax,[kroot]
  mov cr3,rax
  mov edx,1
  call knx
.r: ret

knx:                            ; edx = 1: the arena's entries in the firmware's map not executable; 0: back
  mov rcx,[knxn]
  test rcx,rcx
  jz .r
  mov rax,cr0
  push rax
  btr rax,16                    ; its tables may be read-only
  mov cr0,rax
  lea r9,[knxp]
%ifdef STALE                    ; and the processor has looked at the program ahead of time
  mov r8,[xbase]
  mov r8b,[r8]
%endif
.l:
  mov rax,[r9+rcx*8-8]
  mov r8,[rax]
  btr r8,63
  test edx,edx
  jz .w
  bts r8,63
.w:
  mov [rax],r8
  loop .l
  pop rax
%ifndef STALE                   ; the emulator would forget the entries here, a processor does not
  mov cr0,rax
%endif
  mov rax,cr4                   ; and forget what was cached, global pages too
  mov rcx,rax
  btr rax,7
  mov cr4,rax
  mov cr4,rcx
  mov rax,cr3                   ; without global pages that forgets nothing, but this does
  mov cr3,rax
.r: ret

prot_leave:                     ; interrupts off, on our own stack: the firmware's world again
  cmp byte [xprot],0
  je .g
  xor edx,edx
  call knx
  mov rax,[ocr3]
  mov cr3,rax
.g:
  mov rdx,[ltss]                ; its own task segment was kept: its two fields back
  test rdx,rdx
  jz .ours
  mov rax,cr0
  push rax
  btr rax,16
  mov cr0,rax
  mov rax,[ltsav]
  mov [rdx+4],rax
  mov rax,[ltsav+8]
  mov [rdx+36],rax
  pop rax
  mov cr0,rax
  mov qword [ltss],0
  jmp .nt
.ours:
  ; The firmware's task register back, loaded from our copy of its table: the firmware's own
  ; table may not be writable (Apple's is not), and ltr refuses a descriptor marked busy.
  movzx eax,word [otr]
  mov ecx,eax
  and ecx,-8                    ; where it sits: the low bits are flags (Apple's is 0x5B)
  jz .nt
  cmp cx,[ogdt]                 ; not in the firmware's table: it is ours, from an earlier run
  ja .nt
  cmp ecx,1024-16               ; beyond what we copied
  ja .nt
  lea rdx,[gdt]
  and byte [rdx+rcx+5],0xFD     ; not busy, in our copy
  ltr ax
.nt:
  mov rax,[ocr4]
  mov cr4,rax
  lgdt [ogdt]
  mov ss,[kss]
  mov ds,[kds]
  mov es,[kes]
  mov fs,[kfs]
  mov gs,[kgs]
  ret

rsp_ok:                         ; CF unless rax is a usable stack pointer
  cmp rax,[pstk]
  jb .a
  cmp rax,[pstktop]
  jbe .ok
.a:
  push rdx
  mov rdx,[xcend]               ; what it calls runs on this stack too, with all rights: far enough from its
  add rdx,65536                 ; locked code and from what lies before the arena
  cmp rax,rdx
  pop rdx
  jb .r                         ; CF
  cmp [aend],rax                ; CF if above
.r: ret
.ok:
  clc
  ret

gate_ok:                        ; CF unless rax is somewhere a program may call or return to
  push rcx
  push rdx
  push rsi
  lea rdx,[xreturn]
  cmp rax,rdx
  je .yes
  lea rdx,[svct]
  mov ecx,SVC_COUNT
.s:
  cmp rax,[rdx+rcx*8-8]
  je .yes
  loop .s
  lea rdx,[pfns]                ; the functions in the program's own tables, and nothing else
  mov ecx,[pfnn]
.c:
  dec ecx
  js .no
  cmp rax,[rdx+rcx*8]
  jne .c
  jmp .yes
.no:
  stc
  jmp .r
.yes:
  clc
.r:
  pop rsi
  pop rdx
  pop rcx
  ret

mm_find:                        ; rax = address -> rdx = its descriptor, CF if none. Clobbers rcx rsi
  lea rdx,[mmap]
  mov rsi,rdx
  add rsi,[mmsz]
.l:
  cmp rdx,rsi
  jae .no
  mov rcx,rax
  sub rcx,[rdx+8]
  jb .n
  shr rcx,12
  cmp rcx,[rdx+24]
  jb .yes
.n:
  add rdx,[mmds]
  jmp .l
.no:
  stc
  ret
.yes:
  clc
  ret

grant:                          ; may the program have the page at [xcr2] after all? CF if not
  call fb_get                   ; the screen may have moved with its mode
  mov rax,[xcr2]
  cmp rax,rsi
  jb .mem
  cmp rax,rdi
  jae .mem
  mov rdx,U_RW
  call fb_flags
  call map_range
  clc
  ret
.mem:                           ; memory it asks for is its own from the start (limit.inc)
  stc
  ret

grant_thunk:                    ; entered from a fault as if the program had called it, in ring 0
  pushfq
  push rax
  push rcx
  push rdx
  push rbx
  push rbp
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
  push r12
  mov rbp,rsp
  sub rsp,512
  and rsp,-16
  fxsave [rsp]
  cld
  call grant
  jc .deny
  fxrstor [rsp]
  mov rsp,rbp
  pop r12
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rbp
  pop rbx
  pop rdx
  pop rcx
  pop rax
  popfq
  ret                           ; try that instruction again
.deny:
  mov byte [xhow],1
  jmp xabort

xtramp:                         ; ring 0, interrupts off, rsp at the program's frame: back to it, after a
%ifndef TICKSNP                 ; turn for fumeos itself. The program was interrupted in ring 3, so none of
  cmp byte [ownbcm],0           ; our own code is half way through anything
  jne .turn
  cmp byte [sndstm],0
  je .go
.turn:
%endif
  cmp byte [insvc],0
  jne .go
  push rax
  push rcx
  push rdx
  push rbx
  push rbp
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
  push r12
  push r13
  push r14
  push r15
  mov rbx,rsp
  lea rsp,[ostop]
  cld
  fxsave [ostk]
  call os_tick
  cli
  fxrstor [ostk]
  mov rsp,rbx
  pop r15
  pop r14
  pop r13
  pop r12
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rbp
  pop rbx
  pop rdx
  pop rcx
  pop rax
.go:
  iretq

os_tick:                        ; fumeos's turn while a program runs: the network. Short, and calls that wait
  inc dword [osticks]           ; for the firmware's clock would wait for ever
  cmp byte [sndstm],0
  je .net
  call stm_turn                 ; a program's sound
.net:
%ifdef TICKSNP                  ; tests: with a card of the firmware's
  call own_poll
  ret
%else
%ifndef T2SIM
  cmp byte [ownbcm],0
  je .r
%endif
  cmp byte [t2way],2            ; the T2 through the firmware's channel: RestoreTPL would run the firmware's events
  je bcm_turn                   ; here, on this small stack. In a turn of ours nothing of it is due (17.2)
  jmp bcm_idle
.r: ret
%endif

; Exceptions and interrupts. On the stack: vector, [error code], rip, cs, rflags, rsp, ss
xtrap:
  cmp dword [rsp],32
  jae .irq
  cmp dword [rsp],2             ; NMI belongs to the firmware
  je .irq
%ifdef MARKS
  push rax
  push rdx
  inc qword [mkfault]
  mov rax,[mkfault]
  imul edx,eax,0x00070301       ; square 6 changes colour on every fault (page faults included)
  or edx,0x00800000
  mov eax,5
  call mark
  mov eax,[rsp+16]              ; remember the vector and where it hit
  mov [mkvec],rax
  mov edx,0x60227D00
  bt edx,eax
  mov rax,[rsp+24]
  jnc .mke
  mov rax,[rsp+32]
.mke:
  mov [mkrip],rax
  pop rdx
  pop rax
%endif
  cmp dword [rsp],13             ; in or out from the program: no port bitmap, so done here
  jne .np
  test byte [rsp+24],3
  jz .np
  push rax
  push rcx
  push rdx
  push rsi
  push r8                       ; +8 rsi +16 rdx +24 rcx +32 rax +40 vector +48 error +56 rip +64 cs
  mov rsi,[rsp+56]
  xor r8d,r8d
  movzx eax,byte [rsi]
  cmp al,0x66
  jne .p1
  mov r8d,1
  inc rsi
  movzx eax,byte [rsi]
.p1:
  movzx edx,word [rsp+16]       ; port in dx
  lea rcx,[rsi+1]
  cmp al,0xEC
  jae .p2
  cmp al,0xE4
  jb .pno
  cmp al,0xE7
  ja .pno
  movzx edx,byte [rsi+1]        ; port in the instruction
  lea rcx,[rsi+2]
  add al,8                      ; E4-E7 as EC-EF
.p2:
  cmp al,0xEF
  ja .pno
  push rax                      ; most ports lead to devices, and a device can write anywhere
  mov rax,[rsp+40]
  mov [prax],rax
  pop rax
  push rcx
  call port_ok
  pop rcx
  jc .pno
  mov [rsp+56],rcx              ; on past it
  mov ecx,eax
  test cl,2
  jnz .pout
  test cl,1
  jnz .pinw
  in al,dx
  mov [rsp+32],al
  jmp .pdone
.pinw:
  test r8d,r8d
  jnz .pin16
  in eax,dx
  mov [rsp+32],rax
  jmp .pdone
.pin16:
  in ax,dx
  mov [rsp+32],ax
  jmp .pdone
.pout:
  mov rax,[rsp+32]
  test cl,1
  jnz .poutw
  out dx,al
  jmp .pdone
.poutw:
  test r8d,r8d
  jnz .pout16
  out dx,eax
  jmp .pdone
.pout16:
  out dx,ax
.pdone:
  pop r8
  pop rsi
  pop rdx
  pop rcx
  pop rax
  add rsp,16                    ; vector and error code
  iretq
.pno:
  pop r8
  pop rsi
  pop rdx
  pop rcx
  pop rax
.np:
  cmp dword [rsp],14
  jne .fatal
  cmp byte [xprot],0
  je .fatal
  push rax
  push rcx
  push rdx                      ; [rsp+32] error, +40 rip, +48 cs, +56 rflags, +64 rsp, +72 ss
  test byte [rsp+32],16
  jz .data
  mov rax,[rsp+40]
  cmp rax,[ARENA]
  jb .out
  cmp rax,[aend]
  jae .out
  cmp byte [umode],0            ; into the program
  jne .bad
  cmp byte [xstop],0            ; back from a call after its time ran out: stop here, cleanly
  jne .stop
  mov byte [umode],1
  cmp byte [xcalled],0          ; not at the start, nor after the clock or a fault: then they are its own
  je .kept
  mov rax,[xown6]               ; back from a call: the registers the calling convention leaves undefined get
  mov [rsp+8],rax               ; the program's own values again. So they say nothing of what fumeos or the
  mov rax,[xrdx]                ; firmware did, and programs that count on them keep working
  cmp rax,-1                    ; the one service with a second result puts it here
  jne .two
  mov rax,[xown6+8]
.two:
  mov [rsp],rax
  mov r8,[xown6+16]
  mov r9,[xown6+24]
  mov r10,[xown6+32]
  mov r11,[xown6+40]
  movdqu xmm0,[xown6+48]
  movdqu xmm1,[xown6+64]
  movdqu xmm2,[xown6+80]
  movdqu xmm3,[xown6+96]
  movdqu xmm4,[xown6+112]
  movdqu xmm5,[xown6+128]
.kept:
  mov byte [xcalled],0
  mov ecx,[ucs]
  mov [rsp+48],rcx
  mov ecx,[uss]
  mov [rsp+72],rcx
  mov rax,[uroot]
  jmp .swap
.stop:
  mov byte [xhow],2
  cmp byte [xkill],0
  je .st2
  mov byte [xhow],3
.st2:
  mov [xrip],rax
  mov byte [xactive],0
  lea rax,[xabort]
  mov [rsp+40],rax
  movzx eax,word [kcs]
  mov [rsp+48],rax
  btr dword [rsp+56],9
  mov rax,[xrsp2]
  mov [rsp+64],rax
  movzx eax,word [kss]
  mov [rsp+72],rax
  pop rdx
  pop rcx
  pop rax
  add rsp,16
  iretq
.out:                           ; out of it: a call, or a return to a caller
  test byte [rsp+48],3
  jz .bad
  call gate_ok
  jc .bad
  mov rcx,rax
  mov rax,[rsp+64]
  call rsp_ok
  jc .bad
  lea rdx,[xreturn]
  cmp rcx,rdx
  je .home
  mov rax,[rax]                 ; we go back to where the program says, with all rights: so only into it
  cmp rax,rdx
  je .home
  cmp rax,[ARENA]
  jb .bad
  cmp rax,[aend]
  jae .bad
  mov byte [xcalled],1
  mov [xown6+16],r8             ; given back when it returns, above
  mov [xown6+24],r9
  mov [xown6+32],r10
  mov [xown6+40],r11
  movdqu [xown6+48],xmm0
  movdqu [xown6+64],xmm1
  movdqu [xown6+80],xmm2
  movdqu [xown6+96],xmm3
  movdqu [xown6+112],xmm4
  movdqu [xown6+128],xmm5
  mov rax,[rsp+8]
  mov [xown6],rax
  mov rax,[rsp]
  mov [xown6+8],rax
  or rax,-1
  mov [xrdx],rax
.home:
  and dword [rsp+56],~0x4500    ; no single steps, no strings backwards
  mov byte [umode],0
  movzx ecx,word [kcs]
  mov [rsp+48],rcx
  movzx ecx,word [kss]
  mov [rsp+72],rcx
  mov rax,[kroot]
.swap:
  mov cr3,rax
  pop rdx
  pop rcx
  pop rax
  add rsp,16
  iretq
.data:                          ; a program touched something: perhaps memory it has just allocated
  test byte [rsp+48],3
  jz .bad
  mov rax,[rsp+64]
  call rsp_ok
  jc .bad
  mov byte [xown],1
.bad:
  pop rdx
  pop rcx
  pop rax
.fatal:
  mov [xregs],rax
  lea rax,[xregs]
  mov [rax+8],rcx
  mov [rax+16],rdx
  mov [rax+24],rbx
  mov [rax+40],rbp
  mov [rax+48],rsi
  mov [rax+56],rdi
  mov [rax+64],r8
  mov [rax+72],r9
  mov [rax+80],r10
  mov [rax+88],r11
  mov [rax+96],r12
  mov [rax+104],r13
  mov [rax+112],r14
  mov [rax+120],r15
  pop rcx
  mov [xvec],rcx
  xor edx,edx
  mov eax,0x60227D00            ; vectors that push an error code: 8 10-14 17 21 29 30
  bt eax,ecx
  jnc .noerr
  pop rdx
.noerr:
  mov [xerr],rdx
  mov rax,[rsp]
  mov [xrip],rax
  mov rax,[rsp+24]
  mov [xregs+32],rax
  mov rax,cr2
  mov [xcr2],rax
  mov rax,[tss+4]               ; the stacks for interrupts, as they are now
  mov [xtss],rax
  mov rax,[ltss]
  mov [xtss+8],rax
  test rax,rax
  jz .nolt
  mov rax,[rax+4]
.nolt:
  mov [xtss+16],rax
  cmp byte [xown],0
  jne .ask
  mov byte [xhow],1
  jmp xabort
.ask:
  mov byte [xown],0
  mov byte [umode],0
  mov rax,[kroot]
  mov cr3,rax
  mov rdx,[rsp+24]
  sub rdx,8
  mov rax,[rsp]
  mov [rdx],rax
  mov [rsp+24],rdx
  lea rax,[grant_thunk]
  mov [rsp],rax
  movzx eax,word [kcs]
  mov [rsp+8],rax
  movzx eax,word [kss]
  mov [rsp+32],rax
  mov rax,[xregs]
  mov rcx,[xregs+8]
  mov rdx,[xregs+16]
  iretq

.irq:
  push rax
  push rdx                      ; [rsp+16] vector, +24 rip, +32 cs, +40 rflags, +48 rsp, +56 ss
  cmp byte [xactive],0
  je .no
%ifdef MARKS
  push rax
  push rdx
  inc qword [mkcnt]
  mov rax,[mkcnt]
  imul edx,eax,0x00030507       ; square 3 changes colour on every timer tick
  or edx,0x00404040
  mov eax,2
  call mark
  pop rdx
  pop rax
%endif
  cmp byte [xkill],0
  jne .over
  rdtsc
  shl rdx,32
  or rax,rdx
  cmp rax,[xdeadline]
  jb .no
.over:                          ; time is up and we are inside model code: return to xabort instead
  mov rax,[rsp+24]
  cmp rax,[ARENA]
  jb .fw
  cmp rax,[aend]
  jae .fw
.kill:
%ifdef MARKS
  push rax
  push rdx
  mov eax,3
  mov edx,0x00FFFF00            ; square 4 yellow: time is up, stopping it
  call mark
  pop rdx
  pop rax
%endif
  mov [xrip],rax
  mov byte [xhow],2
  cmp byte [xkill],0
  je .late
  mov byte [xhow],3
.late:
  mov byte [xactive],0
  lea rax,[xabort]
  mov [rsp+24],rax
  movzx eax,word [kcs]
  mov [rsp+32],rax
  movzx eax,word [kss]
  mov [rsp+56],rax
  btr dword [rsp+40],9
  mov rax,[xrsp2]
  mov [rsp+48],rax
  jmp .kmap
.fw:                            ; past the limit but in firmware or a service. Stopping it there would
  mov byte [xstop],1            ; leave a driver half-way (Apple's Wi-Fi then stays down): stop when it
  rdtsc                         ; comes back. Only a call that never returns is cut off, later
  shl rdx,32
  or rax,rdx
  cmp rax,[xdead2]
  jb .no
  mov rax,[rsp+24]
  jmp .kill
.no:
  test byte [rsp+32],3
  jz .chain
  ; Out of ring 3 we arrive on the interrupt stack. Carry on below the program's own, as if it had
  ; been in ring 0: the firmware may run event callbacks from here, even ones in the program.
  ; And so that the firmware sees code of its own interrupted, not ring 3: Apple's then holds back
  ; its deferred work (its Wi-Fi driver's included) until the program ends, and the card's
  ; chip gives up on it. The program's frame waits on its stack; the firmware's handler returns to
  ; xtramp in ring 0, which goes on to the program with that frame.
  mov rax,[rsp+48]
  call rsp_ok
  jc .kmap
  mov rdx,[kroot]
  mov cr3,rdx
  mov byte [umode],0
  and rax,-16
  sub rax,48                    ; the program's frame: rip cs rflags rsp ss
%assign i 0
%rep 5
  mov rdx,[rsp+24+i]
  mov [rax+i],rdx
  %assign i i+8
%endrep
  mov rdx,rax                   ; below it, a ring 0 frame for the firmware, and our two registers
  sub rax,64
  mov [rax+48],rdx              ; rsp: the program's frame, for xtramp
  mov rdx,[rsp]
  mov [rax],rdx
  mov rdx,[rsp+8]
  mov [rax+8],rdx
  mov rdx,[rsp+16]
  mov [rax+16],rdx              ; the vector
  lea rdx,[xtramp]
  mov [rax+24],rdx
  movzx edx,word [kcs]
  mov [rax+32],rdx
  mov rdx,[rsp+40]
  and edx,~0x4300               ; no interrupts, no trap, no nesting until the program's own flags
  mov [rax+40],rdx
  movzx edx,word [kss]
  mov [rax+56],rdx
  mov rsp,rax
  jmp .chain
.kmap:
  cmp byte [xprot],0
  je .chain
  mov byte [umode],0
  mov rax,[kroot]
  mov cr3,rax
.chain:                         ; on to the firmware's handler, stack and registers intact
  pop rdx
  mov eax,[rsp+8]
  push rcx
  lea rcx,[origs]
  mov rax,[rcx+rax*8]
  pop rcx
  mov [rsp+8],rax
  pop rax
  ret
