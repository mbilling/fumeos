; ---- /wifi: what the firmware offers for the Wi-Fi card ----
; Every handle that is a network card, the PCI function of a Broadcom chip, or carries a
; Wi-Fi service (UEFI's connect or WPA supplicant protocols), with each protocol on it:
; named when known, its GUID otherwise. Tells whether fumeos could pick the network itself.
WG_SHOW equ 1                   ; a network card: show the handle
WG_PCI  equ 2                   ; PCI: show it when the chip is Broadcom's
WG_WIFI equ 4                   ; a Wi-Fi service
WG_NAME equ 8                   ; only a name

cmd_wifi:
  push rbx
  push r12
  push r13
  push r14
  push r15
  call wj_status
  call w_images
  bs LocateHandleBuffer,0,0,0,@wnh,@wbuf
  test rax,rax
  jnz .out
  mov qword [wfound],0
  xor ebx,ebx
.h:
  cmp rbx,[wnh]
  jae .end
  mov rax,[wbuf]
  mov r12,[rax+rbx*8]
  bs ProtocolsPerHandle,r12,@wpg,@wpn
  test rax,rax
  jnz .next
  xor r14d,r14d                 ; what is on it
  xor r13d,r13d
.scan:
  cmp r13,[wpn]
  jae .decide
  mov rax,[wpg]
  mov rsi,[rax+r13*8]
  call wname
  jc .s1
  movzx eax,al
  or r14d,eax
.s1:
  inc r13
  jmp .scan
.decide:
  test r14d,WG_SHOW|WG_WIFI
  jnz .show
  test r14d,WG_PCI
  jz .free
  bs HandleProtocol,r12,@w_pci,@wpci
  test rax,rax
  jnz .free
  mov qword [wvid],0
  proto 48,[wpci],2,0,1,@wvid   ; Pci.Read, one dword at 0: vendor and device
  cmp word [wvid],0x14E4
  jne .free
.show:
  test r14d,WG_WIFI
  jz .sh
  mov qword [wfound],1
.sh:
  cmp rbx,1024
  jae .sh1
  lea rax,[wshown]
  mov byte [rax+rbx],1
.sh1:
  print `  handle `
  mov eax,ebx
  call putdec
  test r14d,WG_PCI
  jz .colon
  print ` (PCI `
  movzx eax,word [wvid]
  call puthex16
  print `:`
  movzx eax,word [wvid+2]
  call puthex16
  print `)`
.colon:
  print `:\n`
  xor r13d,r13d
.list:
  cmp r13,[wpn]
  jae .free
  print `    `
  mov rax,[wpg]
  mov rsi,[rax+r13*8]
  call w_proto
  inc r13
  jmp .list
.free:
  bs FreePool,[wpg]
.next:
  inc rbx
  jmp .h
.end:
  bs FreePool,[wbuf]
  call w_scan
  cmp qword [wfound],0
  jne .imgs
  print `  no Wi-Fi connect or WPA supplicant service from the firmware\n`
.imgs:
  print `  drivers:\n`
  xor ebx,ebx                   ; the drivers named above
.il:
  cmp rbx,[wic]
  jae .out
  lea rax,[wused]
  cmp byte [rax+rbx],0
  je .in
  print `  image `
  mov eax,ebx
  call putdec
  print `: `
  mov rax,rbx
  shl rax,5
  lea r12,[wimg]
  add r12,rax
  mov rax,[r12]
  call puthex64
  print ` size `
  mov rax,[r12+8]
  sub rax,[r12]
  call puthex64
  print ` file `
  lea rsi,[r12+16]
  call putguid
  print `\n`
.in:
  inc rbx
  jmp .il
.out:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

w_proto:                        ; r12 = handle, rsi = a protocol on it: name or GUID, where it lives,
  push r15                      ; and for an unknown one the first entries of its table
  push rsi
  call wname
  pop rsi
  mov r15d,0
  jc .raw
  push rsi
  mov rsi,rdi
  call puts
  pop rsi
  jmp .at
.raw:
  call putguid
  mov r15d,1
.at:
  bs HandleProtocol,r12,rsi,@wif
  test rax,rax
  jnz .nl
  cmp qword [wif],0
  jne .there
  print `  (a marker, no table)`
  jmp .nl
.there:
  print `  at `
  mov rax,[wif]
  call puthex64
  mov rax,[wif]
  call w_place
  test r15d,r15d
  jz .nl
  xor r15d,r15d
.dq:
  print `\n      +`
  mov eax,r15d
  shl eax,3
  call puthexb
  print ` `
  mov rax,[wif]
  mov rax,[rax+r15*8]
  push rax
  call puthex64
  pop rax
  call w_place
  inc r15d
  cmp r15d,12
  jb .dq
.nl:
  print `\n`
  pop r15
  ret

w_scan:                         ; elsewhere: every interface whose table points into those drivers
  push rbx
  push r12
  push r13
  push r14
  lea rsi,[wused]               ; the drivers named so far
  lea rdi,[wint]
  mov ecx,256
  rep movsb
  print `  elsewhere, pointing into those drivers:\n`
  bs LocateHandleBuffer,0,0,0,@wnh,@wbuf
  test rax,rax
  jnz .out
  xor ebx,ebx
.h:
  cmp rbx,[wnh]
  jae .end
  cmp rbx,1024
  jae .h1
  lea rax,[wshown]
  cmp byte [rax+rbx],0
  jne .next                     ; listed already
.h1:
  mov rax,[wbuf]
  mov r12,[rax+rbx*8]
  bs ProtocolsPerHandle,r12,@wpg,@wpn
  test rax,rax
  jnz .next
  xor r13d,r13d
  xor r14d,r14d                 ; handle named yet?
.p:
  cmp r13,[wpn]
  jae .free
  mov rax,[wpg]
  mov rsi,[rax+r13*8]
  bs HandleProtocol,r12,rsi,@wif
  test rax,rax
  jnz .pn
  mov rax,[wif]
  test rax,rax
  jz .pn
  call w_in
  jnc .hit
  mov rdx,[wif]
  xor ecx,ecx
.q:
  mov rax,[rdx+rcx*8]
  call w_in
  jnc .hit
  inc ecx
  cmp ecx,4
  jb .q
  jmp .pn
.hit:
  test r14d,r14d
  jnz .named
  mov r14d,1
  print `  handle `
  mov eax,ebx
  call putdec
  print `:\n`
.named:
  print `    `
  mov rax,[wpg]
  mov rsi,[rax+r13*8]
  call w_proto
.pn:
  inc r13
  jmp .p
.free:
  bs FreePool,[wpg]
.next:
  inc rbx
  jmp .h
.end:
  bs FreePool,[wbuf]
.out:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

w_in:                           ; rax = address: CF clear if in one of the drivers named first
  push rbx
  push rcx
  push rdx
  lea rbx,[wimg]
  lea rdx,[wint]
  xor ecx,ecx
.l:
  cmp rcx,[wic]
  jae .no
  cmp byte [rdx+rcx],0
  je .n
  cmp rax,[rbx]
  jb .n
  cmp rax,[rbx+8]
  jae .n
  clc
  jmp .r
.n:
  add rbx,32
  inc ecx
  jmp .l
.no:
  stc
.r:
  pop rdx
  pop rcx
  pop rbx
  ret

w_images:                       ; every loaded program: where it sits, and its file's GUID
  push rbx
  push r12
  mov qword [wic],0
  lea rdi,[wused]
  mov ecx,256
  xor eax,eax
  rep stosb
  lea rdi,[wshown]
  mov ecx,1024
  rep stosb
  bs LocateHandleBuffer,2,@g_loaded,0,@wni,@wibuf
  test rax,rax
  jnz .r
  xor ebx,ebx
.l:
  cmp rbx,[wni]
  jae .done
  cmp qword [wic],256
  jae .done
  mov rax,[wibuf]
  mov rcx,[rax+rbx*8]
  bs HandleProtocol,rcx,@g_loaded,@wli
  test rax,rax
  jnz .n
  mov rax,[wic]
  shl rax,5
  lea r12,[wimg]
  add r12,rax
  mov rcx,[wli]
  mov rax,[rcx+64]              ; ImageBase
  mov [r12],rax
  add rax,[rcx+72]              ; ImageSize
  mov [r12+8],rax
  xor eax,eax
  mov [r12+16],rax
  mov [r12+24],rax
  mov rsi,[rcx+32]              ; FilePath: a firmware file node gives its GUID
  test rsi,rsi
  jz .k
.node:
  mov al,[rsi]
  cmp al,0x7F
  je .k
  cmp al,4
  jne .nx
  cmp byte [rsi+1],6
  jne .nx
  mov rax,[rsi+4]
  mov [r12+16],rax
  mov rax,[rsi+12]
  mov [r12+24],rax
  jmp .k
.nx:
  movzx eax,word [rsi+2]
  cmp eax,4
  jb .k
  add rsi,rax
  jmp .node
.k:
  inc qword [wic]
.n:
  inc rbx
  jmp .l
.done:
  bs FreePool,[wibuf]
.r:
  pop r12
  pop rbx
  ret

w_place:                        ; rax = address: " = image N+offset" if it is in a loaded program
  push rbx
  push rcx
  push rdx
  lea rbx,[wimg]
  xor ecx,ecx
.l:
  cmp rcx,[wic]
  jae .r
  mov rdx,rax
  sub rdx,[rbx]
  jb .n
  cmp rax,[rbx+8]
  jae .n
  lea rax,[wused]
  mov byte [rax+rcx],1
  push rdx
  print ` = image `
  mov eax,ecx
  call putdec
  print `+`
  pop rax
  call puthex32
  jmp .r
.n:
  add rbx,32
  inc ecx
  jmp .l
.r:
  pop rdx
  pop rcx
  pop rbx
  ret

puthex64:                       ; rax -> sixteen hex digits
  push rax
  shr rax,32
  call puthex32
  pop rax
puthex32:                       ; eax -> eight hex digits
  push rax
  shr eax,16
  call puthex16
  pop rax
  jmp puthex16

wname:                          ; rsi = GUID -> rdi = its name, al = its WG_ flags. CF if unknown
  lea rdi,[wtab]
.l:
  cmp byte [rdi+16],0
  je .no
  mov rax,[rsi]
  cmp rax,[rdi]
  jne .n
  mov rax,[rsi+8]
  cmp rax,[rdi+8]
  jne .n
  mov al,[rdi+16]
  add rdi,17
  clc
  ret
.n:
  add rdi,48
  jmp .l
.no:
  stc
  ret

putguid:                        ; rsi = GUID -> XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX
  push rbx
  push rdx
  lea rdx,[wgord]
.l:
  movzx ebx,byte [rdx]
  inc rdx
  cmp ebx,0xFE
  je .r
  cmp ebx,0xFF
  jne .b
  mov eax,'-'
  call outc
  jmp .l
.b:
  mov al,[rsi+rbx]
  call puthexb
  jmp .l
.r:
  pop rdx
  pop rbx
  ret

puthex16:                       ; ax -> four hex digits
  push rax
  shr eax,8
  call puthexb
  pop rax
  jmp puthexb

wgord: db 3,2,1,0,0xFF,5,4,0xFF,7,6,0xFF,8,9,0xFF,10,11,12,13,14,15,0xFE

%macro wg 6                     ; d32, d16, d16, b8 as a qword, flags, name
%%s:
  guid %1,%2,%3,%4
  db %5,%6,0
  times 48-($-%%s) db 0
%endmacro
align 8
wtab:
  wg 0x1B0FB9BF,0x699D,0x4FDD,0xA7C32546681BF63B,WG_WIFI,'Wi-Fi connect II'
  wg 0x0DA55BC9,0x45F8,0x4BB4,0x87195224F18A4D45,WG_WIFI,'Wi-Fi connect'
  wg 0x54FCC43E,0xAA89,0x4333,0x9A85CDEA24051E9E,WG_WIFI,'WPA supplicant'
  wg 0x45BCD98E,0x59AD,0x4174,0x9546344A07485898,WG_WIFI,'WPA supplicant SB'
  wg 0xE5B58DBB,0x7688,0x44B4,0x97BF5F1D4B7CC8DB,WG_WIFI,'EAP configuration'
  wg 0x5E93C847,0x456D,0x40B3,0xA6B478B0C9CF7F20,WG_WIFI,'EAP management 2'
  wg 0xA19832B9,0xAC25,0x11D3,0x9A2D0090273FC14D,WG_SHOW,'simple network (SNP)'
  wg 0x4CF5B200,0x68B8,0x4CA5,0x9EECB23E3F50029A,WG_PCI,'PCI I/O'
  wg 0x09576E91,0x6D3F,0x11D2,0x8E3900A0C969723B,WG_NAME,'device path'
  wg 0xE5DD1403,0xD622,0xC24E,0x8488C71B17F5E802,WG_NAME,'adapter information'
  wg 0x5B446ED1,0xE30B,0x4FAA,0x871A3654ECA36080,WG_NAME,'IPv4 config 2'
  wg 0xF36FF770,0xA7E1,0x42CF,0x9ED256F0F271F44C,WG_NAME,'managed network SB'
  wg 0xF44C00EE,0x1F2C,0x4A00,0xAA091C9F3E0800A3,WG_NAME,'ARP SB'
  wg 0xC51711E7,0xB4BF,0x404A,0xBFB80A048EF1FFE4,WG_NAME,'IPv4 SB'
  wg 0x00720665,0x67EB,0x4A99,0xBAF7D3C33A1C7CC9,WG_NAME,'TCPv4 SB'
  wg 0x83F01464,0x99BD,0x45E5,0xB383AF6305D8E9E6,WG_NAME,'UDPv4 SB'
  wg 0x9D9A39D8,0xBD42,0x4A73,0xA4D58EE94BE11380,WG_NAME,'DHCPv4 SB'
  wg 0x1ACED566,0x76ED,0x4218,0xBC81767F1F977A89,WG_NAME,'network interface id 3.1'
  wg 0x56EC3091,0x954C,0x11D2,0x8E3F00A0C969723B,WG_NAME,'load file'
  wg 0x18A031AB,0xB443,0x4D1A,0xA5C00C09261E9F71,WG_NAME,'driver binding'
  wg 0x6A7A5CFF,0xE8D9,0x4F70,0xBADA75AB3025CE14,WG_NAME,'component name 2'
  wg 0x330D4706,0xF2A0,0x4E4F,0xA369B66FA8D54385,WG_NAME,'HII config access'
  times 48 db 0
w_pci: guid 0x4CF5B200,0x68B8,0x4CA5,0x9EECB23E3F50029A
