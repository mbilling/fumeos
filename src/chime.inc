; /sound on an Intel Mac, for as long as the T2 chip belongs to the firmware: its own sounds, and a look at
; the driver through which it talks to the T2. Nothing is taken over; the T2 itself is not touched here.
; Found on a MacBook Pro with a T2: the firmware's VoiceOver protocol has at +8 play(this, number), with the
; numbers 1 to 62, and 3Eh is a short tone. The channel protocol has five functions, at +10h to +30h.

CH_BEEP equ 0x3E
CH_MAX  equ 0x400000                ; no driver is as large as this: something was misread

cmd_chime:                      ; rsi = what follows /sound
  cmp byte [rsi],0
  je .help
  cmp dword [rsi],' bee'
  jne .notbeep
  cmp word [rsi+4],'p'          ; and the zero
  je chime_beep
.notbeep:
  cmp dword [rsi],' loo'
  jne .help
  cmp word [rsi+4],'k'
  je chime_look
.help:
  print `/sound beep   a tone from the Mac's own firmware\n/sound look   find the driver of the T2 chip's channel; a copy goes to the dev link or the stick\n`
  ret

chime_beep:
  mov qword [chvo],0
  bs LocateProtocol,@g_chvo,0,@chvo
  test rax,rax
  jnz .none
  cmp qword [chvo],0
  je .none
  proto 8,[chvo],CH_BEEP
  test rax,rax
  jnz .bad
  print `the firmware took it: you should hear a tone\n`
  ret
.bad:
  push rax
  print `the firmware refused, status `
  pop rax
  call puthex64
  print `\n`
  ret
.none:
  print `this machine's firmware offers no sounds\n`
  ret

chime_look:
  push rbx
  push r12
  push r13
  mov qword [chif],0
  bs LocateProtocol,@g_chan,0,@chif
  test rax,rax
  jnz .none
  mov rbx,[chif]
  test rbx,rbx
  jz .none
  mov rax,[rbx+0x10]            ; its first function: the driver around it is the one we want
  call chime_mod
  jc .lost
  print `the channel's driver: `
  mov rax,[chsize]
  call putdec
  print ` bytes at `
  mov rax,[chbase]
  call puthex64
  print `\n`
  xor r12d,r12d                 ; the interface: seven words, as offsets into the driver where they point there
.w:
  print `  +`
  lea eax,[r12*8]
  call puthexb
  print `  `
  mov rax,[rbx+r12*8]
  mov rcx,rax
  sub rcx,[chbase]
  jb .raw
  cmp rcx,[chsize]
  jae .raw
  push rcx
  print `driver+`
  pop rax
  call puthex32
  jmp .wn
.raw:
  call puthex64
.wn:
  print `\n`
  inc r12d
  cmp r12d,7
  jb .w
  lea rsi,[p_chan]
  mov rdi,[chbase]
  mov rcx,[chsize]
  call chime_put
  call chime_users
  print `the T2 chip was not touched\n`
  jmp .r
.none:
  print `this machine's firmware has no such channel\n`
  jmp .r
.lost:
  print `the channel is there, but not the driver it belongs to\n`
.r:
  pop r13
  pop r12
  pop rbx
  ret

chime_put:                      ; rsi = path in \fumeos\, rdi, rcx: a loaded driver, to the dev link; without one, or if it is away, to the stick
  push rbx
  push r12
  push r13
  mov rbx,rsi
  mov r12,rdi
  mov r13,rcx
  cmp byte [devon],0
  je .stick
  lea rsi,[rbx+8]               ; its name alone
  lea rdi,[dname]
.c:
  mov al,[rsi]
  mov [rdi],al
  inc rsi
  inc rdi
  test al,al
  jnz .c
  mov rsi,r12
  mov rcx,r13
  call dev_image
  jnc .r
.stick:
  mov rsi,rbx
  mov rdi,r12
  mov rcx,r13
  call fwrite
  jc .bad
  print `saved as `
  mov rsi,rbx
  call puts
  print `\n`
  jmp .r
.bad:
  print `it could not be saved on the stick\n`
.r:
  pop r13
  pop r12
  pop rbx
  ret

chime_users:                    ; the drivers that know the channel by its GUID, and the one behind the tone
  push rbx
  push r12
  push r13
  push r14
  mov r14,[chbase]              ; not this one again
  lea rsi,[p_use]
  lea rdi,[chuse]
  mov ecx,18
  rep movsb
  mov qword [chvo],0
  bs LocateProtocol,@g_chvo,0,@chvo
  test rax,rax
  jnz .scan
  mov rax,[chvo]
  test rax,rax
  jz .scan
  mov rax,[rax+8]
  call chime_mod
  jc .scan
  print `the driver behind the tone:\n`
  lea rsi,[p_tone]
  mov rdi,[chbase]
  mov rcx,[chsize]
  call chime_put
.scan:
  bs LocateHandleBuffer,2,@g_loaded,0,@wni,@wibuf
  test rax,rax
  jnz .r
  xor ebx,ebx
.l:
  cmp rbx,[wni]
  jae .done
  mov rax,[wibuf]
  mov rcx,[rax+rbx*8]
  cmp rcx,[IMG]                 ; fumeos has the GUID too
  je .n
  bs HandleProtocol,rcx,@g_loaded,@wli
  test rax,rax
  jnz .n
  mov rcx,[wli]
  mov r12,[rcx+64]              ; ImageBase
  mov r13,[rcx+72]              ; ImageSize
  test r12,r12
  jz .n
  cmp r12,r14
  je .n
  cmp r13,CH_MAX
  ja .n
  cmp r13,16
  jb .n
  mov rax,[g_chan]
  mov rdx,[g_chan+8]
  mov rsi,r12
  lea rcx,[r12+r13-16]
.s:
  cmp rsi,rcx
  ja .n
  cmp [rsi],rax
  jne .sn
  cmp [rsi+8],rdx
  je .hit
.sn:
  add rsi,4
  jmp .s
.hit:
  print `a driver that knows the channel, at `
  mov rax,r12
  call puthex64
  print `:\n`
  lea rsi,[chuse]
  mov rdi,r12
  mov rcx,r13
  call chime_put
  inc byte [chuse+12]
  cmp byte [chuse+12],'9'
  ja .done
.n:
  inc rbx
  jmp .l
.done:
  bs FreePool,[wibuf]
.r:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

chime_mod:                      ; rax = address -> [chbase], [chsize] of the loaded program around it. CF: none
  push rbx
  push r12
  push r13
  mov r12,rax
  bs LocateHandleBuffer,2,@g_loaded,0,@wni,@wibuf
  test rax,rax
  jnz .no
  xor ebx,ebx
  xor r13d,r13d                 ; found?
.l:
  cmp rbx,[wni]
  jae .done
  mov rax,[wibuf]
  mov rcx,[rax+rbx*8]
  bs HandleProtocol,rcx,@g_loaded,@wli
  test rax,rax
  jnz .n
  mov rcx,[wli]
  mov rdx,[rcx+72]              ; ImageSize
  mov rcx,[rcx+64]              ; ImageBase
  cmp rdx,CH_MAX
  ja .n
  mov rax,r12
  sub rax,rcx
  jb .n
  cmp rax,rdx
  jae .n
  mov [chbase],rcx
  mov [chsize],rdx
  inc r13d
  jmp .done
.n:
  inc rbx
  jmp .l
.done:
  bs FreePool,[wibuf]
  test r13d,r13d
  jz .no
  clc
  jmp .r
.no:
  stc
.r:
  pop r13
  pop r12
  pop rbx
  ret

g_chvo: guid 0xF4CB0B78,0x243B,0x11E7,0xA524B8E8562CBAFA
%ifdef CHIMETEST                ; a protocol of the emulator's firmware in its place, to try the look there
g_chan: guid 0xA4C751FC,0x23AE,0x4C3E,0x92E94964CF63F349
%else
g_chan: guid 0x8990535E,0xA196,0x4911,0x83A0045DAB9F8976
%endif
p_chan: db '\fumeos\t2chan.bin',0
p_tone: db '\fumeos\t2tone.bin',0
p_use:  db '\fumeos\t2us0.bin',0        ; in chuse, where the digit counts
