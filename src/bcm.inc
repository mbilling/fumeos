; ---- the Broadcom Wi-Fi chip, looked at directly ----
; The start of our own driver for the Mac's BCM4364. For now only looks, and changes nothing:
; where the chip sits, the area its firmware shares with the host (Apple's driver set it up),
; the rings in it, the firmware's own console, whether the IOMMU (VT-d) is on, and where in the
; Mac's flash the chip's firmware files are, which are saved to the stick.
%ifdef ARM
cmd_bcm:
cmd_bcmup:
  print `[/bcm is for Intel Macs]\n`
  stc
  ret
%else
BCM_ID      equ 0x446414E4      ; vendor 14E4, device 4464
BCM_RAMBASE equ 0x160000        ; the chip's RAM, as Apple's driver reports it
BCM_RAMEND  equ 0x2A0000
%define PciRead 48
%define PciLoc 112
%define FvReadFile 16
%define FvReadSection 24
%define FvNextFile 40

cmd_bcm:
  push rbx
  push r12
  push r13
  push r14
  push r15
  call bcm_find
  jc .none
  call bcm_pci
  call bcm_shared
  call bcm_vtd
  call bcm_fv
  jmp .r
.none:
  print `[no Broadcom Wi-Fi chip (14E4:4464) on PCI]\n`
  call bcm_vtd
  call bcm_fv
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

bcm_cfg:                        ; ecx = offset in the chip's PCI configuration -> eax
  mov [bcfo],rcx
  mov dword [bcfg],-1
  proto PciRead,[bpci],2,[bcfo],1,@bcfg
  mov eax,[bcfg]
  ret

bcm_find:                       ; -> [bpci] = the chip's PCI I/O. CF if none
  push rbx
  bs LocateHandleBuffer,2,@g_pciio,0,@bnh,@bhbuf
  test rax,rax
  jnz .no
  xor ebx,ebx
.l:
  cmp rbx,[bnh]
  jae .nf
  mov rax,[bhbuf]
  mov rsi,[rax+rbx*8]
  bs HandleProtocol,rsi,@g_pciio,@bpci
  test rax,rax
  jnz .n
  xor ecx,ecx
  call bcm_cfg
  cmp eax,BCM_ID
  je .found
.n:
  inc rbx
  jmp .l
.found:
  mov [bhnd],rsi
  bs FreePool,[bhbuf]
  clc
  pop rbx
  ret
.nf:
  bs FreePool,[bhbuf]
.no:
  stc
  pop rbx
  ret

bcm_pci:                        ; where it is, and its two windows -> [bar0], [bar1]
  proto PciLoc,[bpci],@bseg,@bbus,@bdev,@bfn
  print `[Broadcom BCM4364 (14E4:4464) at PCI `
  mov rax,[bbus]
  call putdec
  print `:`
  mov rax,[bdev]
  call putdec
  print `.`
  mov rax,[bfn]
  call putdec
  mov ecx,8
  call bcm_cfg
  push rax
  print `, revision `
  pop rax
  movzx eax,al
  call putdec
  mov ecx,4
  call bcm_cfg
  push rax
  print `, command `
  pop rax
  call puthex16
  mov ecx,0x10                  ; 64-bit windows: low half, then high
  call bcm_cfg
  and eax,-16
  mov [bar0],eax
  mov ecx,0x14
  call bcm_cfg
  mov [bar0+4],eax
  mov ecx,0x18
  call bcm_cfg
  and eax,-16
  mov [bar1],eax
  mov ecx,0x1C
  call bcm_cfg
  mov [bar1+4],eax
  print `]\n  registers at `
  mov rax,[bar0]
  call puthex64
  print `, its RAM at `
  mov rax,[bar1]
  call puthex64
  print `\n`
  ret

bcm_tcm:                        ; eax = an address in the chip's RAM -> rax = where we read it. CF if outside
  cmp eax,BCM_RAMBASE
  jb .no
  cmp eax,BCM_RAMEND-4
  ja .no
  add rax,[bar1]
  clc
  ret
.no:
  stc
  ret

bcm_shared:                     ; the area the firmware shares with its host driver
  mov rbx,[bar1]
  test rbx,rbx
  jz .r
  mov eax,[rbx+BCM_RAMEND-4]    ; its address, in the last word of the chip's RAM
  mov r15d,eax
  print `  shared area at `
  mov eax,r15d
  call puthex32
  mov eax,r15d
  call bcm_tcm
  jnc .ok
  print ` (outside its RAM: the firmware is not running)\n`
  ret
.ok:
  mov r12,rax
  print `, version `
  movzx eax,byte [r12]
  call putdec
  print `, flags `
  mov eax,[r12]
  call puthex32
  mov eax,[r12]
  mov r13d,4                    ; ring indices of 4 bytes, or 2
  test eax,0x100000
  jz .i4
  mov r13d,2
.i4:
  print `\n  rings: `
  mov eax,[r12+48]
  call bcm_tcm
  jc .noring
  mov r14,rax                   ; ring info
  print `submission `
  movzx eax,word [r14+54]
  call putdec
  print `, completion `
  movzx eax,word [r14+56]
  call putdec
  print `, flow `
  movzx eax,word [r14+52]
  call putdec
  print `; indices in host memory at `
  mov rax,[r14+20]
  call puthex64
  print `\n`
  mov eax,[r14]                 ; the five common rings: two to the chip, three from it
  call bcm_tcm
  jc .noring
  mov rbx,rax
  xor r15d,r15d
.ring:
  print `    `
  lea rsi,[bcm_rn]
  mov eax,r15d
  imul eax,eax,24
  add rsi,rax
  call puts
  print `: `
  mov eax,r15d
  shl eax,4
  movzx eax,word [rbx+rax+4]
  call putdec
  print ` x `
  mov eax,r15d
  shl eax,4
  movzx eax,word [rbx+rax+6]
  call putdec
  print ` bytes at `
  mov eax,r15d
  shl eax,4
  mov rax,[rbx+rax+8]
  call puthex64
  print `, write `
  mov eax,r15d                  ; its index pair: to the chip (h2d) for rings 0-1, from it after
  mov ecx,4
  cmp r15d,2
  jb .h2d
  sub eax,2
  mov ecx,12
.h2d:
  push rax
  mov eax,[r14+rcx]             ; write index array
  call bcm_tcm
  pop rdx
  jc .rn
  push rcx
  push rdx
  imul edx,r13d
  call bcm_idx
  call putdec
  print `, read `
  pop rdx
  pop rcx
  mov eax,[r14+rcx+4]           ; read index array
  call bcm_tcm
  jc .rn
  imul edx,r13d
  call bcm_idx
  call putdec
.rn:
  print `\n`
  inc r15d
  cmp r15d,5
  jb .ring
  jmp .cons
.noring:
  print `(no ring information)\n`
.cons:
  mov eax,[r12+20]              ; the firmware's console: what it has been saying
  call bcm_tcm
  jc .r
  mov rbx,rax
  mov eax,[rbx+8]
  call bcm_tcm
  jc .r
  mov r12,rax                   ; its buffer
  mov r13d,[rbx+12]             ; size
  mov r14d,[rbx+16]             ; where it writes next
  cmp r13d,0x10000
  ja .r
  test r13d,r13d
  jz .r
  cmp r14d,r13d
  jae .r
  print `  the firmware's console, its last words:\n`
  mov r15d,1600
  cmp r15d,r13d
  jbe .n
  mov r15d,r13d
.n:
  mov ebx,r14d                  ; start that far back, around the ring
  sub ebx,r15d
  jns .c
  add ebx,r13d
.c:
  movzx eax,byte [r12+rbx]
  cmp eax,10
  je .out
  cmp eax,32
  jb .skip
  cmp eax,126
  ja .skip
.out:
  call outc
.skip:
  inc ebx
  cmp ebx,r13d
  jb .c2
  xor ebx,ebx
.c2:
  dec r15d
  jnz .c
  print `\n`
.r: ret

bcm_idx:                        ; rax = index array, edx = byte offset, r13d = 2 or 4 -> eax
  add rax,rdx
  cmp r13d,2
  je .w
  mov eax,[rax]
  ret
.w:
  movzx eax,word [rax]
  ret

bcm_rn: db 'control, to the chip',0,0,0,0
        db 'receive buffers, to it',0,0
        db 'control, from the chip',0,0
        db 'sent, from the chip',0,0,0,0,0
        db 'received, from the chip',0

bcm_vtd:                        ; the IOMMU: if it translates, the chip reaches only what it is given
  mov rax,[ST]
  mov rcx,[rax+104]             ; configuration tables: the ACPI 2.0 one
  mov rsi,[rax+112]
.t:
  test rcx,rcx
  jz .none
  mov rax,[rsi]
  cmp rax,[g_acpi20]
  jne .tn
  mov rax,[rsi+8]
  cmp rax,[g_acpi20+8]
  je .rsdp
.tn:
  add rsi,24
  dec rcx
  jmp .t
.rsdp:
  mov rsi,[rsi+16]
  mov rbx,[rsi+24]              ; XSDT
  test rbx,rbx
  jz .none
  mov ecx,[rbx+4]
  lea r12,[rbx+36]
  add rcx,rbx
  mov r13,rcx
.x:
  cmp r12,r13
  jae .none
  mov rsi,[r12]
  cmp dword [rsi],'DMAR'
  je .dmar
  add r12,8
  jmp .x
.dmar:
  mov ecx,[rsi+4]
  lea r12,[rsi+48]
  add rcx,rsi
  mov r13,rcx
  xor r14d,r14d
.u:
  lea rax,[r12+16]
  cmp rax,r13
  ja .ud
  movzx ecx,word [r12+2]
  test ecx,ecx
  jz .ud
  cmp word [r12],0              ; a remapping unit
  jne .un
  inc r14d
  print `  VT-d unit at `
  mov rax,[r12+8]
  call puthex64
  mov rax,[r12+8]
  mov eax,[rax+0x1C]            ; its status
  test eax,eax
  js .on
  print `: off\n`
  jmp .un
.on:
  print `: translating (on)\n`
.un:
  movzx ecx,word [r12+2]
  add r12,rcx
  jmp .u
.ud:
  test r14d,r14d
  jnz .r
.none:
  print `  VT-d: no DMAR table, so no IOMMU\n`
.r: ret

bcm_find_str:                   ; rsi = buffer, rcx = length, rdi = asciz -> ZF... CF clear if found
  push rbx
  mov rbx,rdi
  movzx edx,byte [rdi]
.l:
  test rcx,rcx
  jz .no
  cmp [rsi],dl
  jne .n
  push rsi
  push rcx
  mov rdi,rbx
.m:
  mov al,[rdi]
  test al,al
  jz .yes
  test rcx,rcx
  jz .mn
  cmp al,[rsi]
  jne .mn
  inc rsi
  inc rdi
  dec rcx
  jmp .m
.yes:
  pop rcx
  pop rsi
  clc
  pop rbx
  ret
.mn:
  pop rcx
  pop rsi
.n:
  inc rsi
  dec rcx
  jmp .l
.no:
  stc
  pop rbx
  ret

bcm_fv:                         ; the flash's firmware volumes: files holding the chip's firmware
  bs LocateHandleBuffer,2,@g_fv2,0,@bnh,@bhbuf
  test rax,rax
  jnz .nofv
  print `  firmware volumes: `
  mov rax,[bnh]
  call putdec
  print `; files with the chip's firmware in them:\n`
  call flush
  xor ebx,ebx                   ; volume
  xor r15d,r15d                 ; files found
.v:
  cmp rbx,[bnh]
  jae .vd
  mov rax,[bhbuf]
  mov rsi,[rax+rbx*8]
  bs HandleProtocol,rsi,@g_fv2,@bfv
  test rax,rax
  jnz .vn
  lea rdi,[fvkey]
  xor eax,eax
  mov ecx,16
  rep stosq
.f:
  mov byte [fvtype],0           ; every kind
  proto FvNextFile,[bfv],@fvkey,@fvtype,@fvname,@fvattr,@fvsize
  test rax,rax
  jnz .vn
  cmp qword [fvsize],0x8000     ; too small for firmware
  jb .f
  mov qword [fvbuf],0           ; its contents, unpacked
  proto FvReadSection,[bfv],@fvname,0x19,0,@fvbuf,@fvbsz,@fvauth
  test rax,rax
  jz .got
  mov qword [fvbuf],0
  proto FvReadFile,[bfv],@fvname,@fvbuf,@fvbsz,@fvftype,@fvattr,@fvauth
  test rax,rax
  jnz .f
.got:
  mov rsi,[fvbuf]
  mov rcx,[fvbsz]
  lea rdi,[s_c4364]
  call bcm_find_str
  setnc r12b
  mov rsi,[fvbuf]
  mov rcx,[fvbsz]
  lea rdi,[s_bali]
  call bcm_find_str
  setnc r13b
  mov rsi,[fvbuf]
  mov rcx,[fvbsz]
  lea rdi,[s_hdr0]
  call bcm_find_str
  setnc r14b
  mov al,r12b
  or al,r13b
  or al,r14b
  jz .free
  inc r15d
  print `    volume `
  mov rax,rbx
  call putdec
  print `, file `
  lea rsi,[fvname]
  call bcm_guid
  print `, `
  mov rax,[fvbsz]
  call putdec
  print ` bytes:`
  test r12b,r12b
  jz .h1
  print ` C-4364`
.h1:
  test r13b,r13b
  jz .h2
  print ` bali`
.h2:
  test r14b,r14b
  jz .h3
  print ` HDR0 (a TRX image)`
.h3:
  call bcm_send
  print `\n`
  call flush
.free:
  bs FreePool,[fvbuf]
  jmp .f
.vn:
  inc rbx
  jmp .v
.vd:
  bs FreePool,[bhbuf]
  test r15d,r15d
  jnz .r
  print `    none\n`
.r: ret
.nofv:
  print `  no firmware volumes to look in\n`
  ret

bcm_guid:                       ; rsi = a GUID -> its usual text
  push rbx
  mov rbx,rsi
  mov eax,[rbx]
  call puthex32
  print `-`
  mov ax,[rbx+4]
  call puthex16
  print `-`
  mov ax,[rbx+6]
  call puthex16
  print `-`
  xor ecx,ecx
.b:
  cmp ecx,2
  jne .nd
  push rcx
  print `-`
  pop rcx
.nd:
  push rcx
  mov al,[rbx+8+rcx]
  call puthexb
  pop rcx
  inc ecx
  cmp ecx,8
  jb .b
  pop rbx
  ret

bcm_send:                       ; [fvbuf], [fvbsz] onto the stick as \fumeos\fvN-GUID.bin. Not over
  cmp r15d,12                   ; the network: reading the flash starves Apple's Wi-Fi driver
  ja .r
  lea rdi,[dname]
  mov dword [rdi],'\fum'
  mov dword [rdi+4],'eos\'
  mov word [rdi+8],'fv'
  add rdi,10
  mov rax,rbx
  call dev_save.dec
  mov al,'-'
  stosb
  mov ecx,3
.g:
  lea rax,[fvname]
  movzx eax,byte [rax+rcx]
  push rax
  shr eax,4
  call dev_save.hex
  pop rax
  and eax,15
  call dev_save.hex
  dec ecx
  jns .g
  mov dword [rdi],'.bin'
  mov byte [rdi+4],0
  lea rsi,[dname]
  mov rdi,[fvbuf]
  mov rcx,[fvbsz]
  call fwrite
  jc .no
  print ` (saved as `
  lea rsi,[dname]
  call puts
  print `)`
  ret
.no:
  print ` (could not save it)`
.r: ret

s_c4364: db 'C-4364',0
s_bali:  db 'bali',0
s_hdr0:  db 'HDR0',0

; ---- /bcm up: our own start of the chip ----
; Pauses Apple's driver (asking it to let go hangs it), maps the chip's cores, resets it, loads
; the firmware and its settings from the stick, lets it run, and reads what it says. Wi-Fi is
; gone until the Mac restarts. The steps follow Linux's brcmfmac (pcie.c, chip.c). No rings yet: next stage.
%define PciWrite 56
BCMA_IOCTL  equ 0x408           ; in a core's wrapper
BCMA_RESET  equ 0x800
BCM_CPUHALT equ 0x20
BCM_CC      equ 0x800           ; core ids
BCM_D11     equ 0x812
BCM_PCIE2   equ 0x83C
BCM_CR4     equ 0x83E
BCM_NCORE   equ 32
BCM_FWROOM  equ 0x100000
BCM_NVROOM  equ 0x8000

cmd_bcmup:                      ; /bcm up: CF. /bcm on: CF clear if our driver now carries the
  mov byte [bonreq],0           ; network, so it is set up again over it
  cmp word [inbuf+5],'up'
  je .w
  cmp word [inbuf+5],'on'
  jne .more
  mov byte [bonreq],1
.w:
  cmp byte [inbuf+7],0
  jne .usage
  cmp byte [bcmon],0
  jne .already
  mov byte [bauto],0
  call bcm_start
  jc .no
  mov byte [blost],0
  mov byte [bfresh],1
  lea rsi,[p_nobcm]             ; it works: ours at the next start too
  call fdelete
  clc
  ret
.no:
  stc
  ret
.more:
  cmp dword [inbuf+5],'off'
  je .off
  cmp dword [inbuf+5],'drop'
  je .drop
  cmp dword [inbuf+5],'agai'
  jne .usage
  cmp byte [bcmon],0
  je .notours
  call bcm_again
  stc
  ret
.drop:                          ; off the network, and nothing else: to see it noticed and mended
  cmp byte [bcmon],0
  je .notours
  cmp qword [bdma],0
  je .dropno
  lea rdi,[bstage]
  mov qword [rdi],0
  mov dword [rdi],3             ; why: we are leaving
  mov eax,[bbssid]
  mov [rdi+4],eax
  mov ax,[bbssid+4]
  mov [rdi+8],ax
  mov word [rdi+10],0
  mov ecx,52
  lea rsi,[bstage]
  mov edx,12
  call bcm_iocset
  jc .dropno
  test eax,eax
  jnz .dropno
  print `[left the network; the next request, or the dev link, should bring it back]\n`
  stc
  ret
.dropno:
  print `[the chip did not leave the network]\n`
  stc
  ret
.notours:
  print `[our own driver is not running; /bcm on starts it]\n`
  stc
  ret
.off:
  mov byte [bmark],'x'
  lea rsi,[p_nobcm]
  lea rdi,[bmark]
  mov ecx,1
  call fwrite
  jc .offno
  print `[from the next start on, Apple's Wi-Fi driver; /bcm on goes back to ours]\n`
  stc
  ret
.offno:
  print `[could not write that to the stick]\n`
  stc
  ret
.usage:
  print `/bcm: what the Wi-Fi chip is doing. /bcm up: start it with our own driver, test it, stop.\n/bcm on: the same, then fumeos's network keeps running on it, at every start.\n/bcm off: Apple's driver from the next start. /bcm again: start our driver afresh. /bcm drop: leave the network, to see it come back.\n`
  stc
  ret
.already:
  print `[our own driver runs the Wi-Fi already; /bcm off gives it back at the next start]\n`
  stc
  ret

p_nobcm: db '\fumeos\nobcm',0      ; x: Apple's driver, please. f: ours was being started

bcm_auto:                       ; at start: our own driver, if there is a saved network, the chip and its
  cmp byte [bautod],0           ; firmware. CF if not. If it fails half way the machine starts again,
  jne .no                       ; that once with Apple's driver
  mov byte [bautod],1
  call wj_load
  jc .no
  call bcm_find
  jc .no
  lea rsi,[p_nobcm]
  lea rdi,[bmark]
  mov ecx,8
  call fread
  jc .go
  cmp byte [bmark],'f'
  jne .no
  print `  our own Wi-Fi driver did not come up last time: Apple's, this once\n`
  lea rsi,[p_nobcm]
  call fdelete
.no:
  stc
  ret
.go:
  mov byte [bmark],'f'
  lea rsi,[p_nobcm]
  lea rdi,[bmark]
  mov ecx,1
  call fwrite
  jc .no
  print `  Wi-Fi: joining "`
  lea rsi,[wjname]
  call puts
  print `" with our own driver: `
  call flush
.run:
  call bcm_run
  jc .bad
  lea rsi,[p_nobcm]
  call fdelete
  print `joined\n`
  clc
  ret
.bad:
  cmp byte [btouch],0
  jne .again
  print `its firmware is not on the stick; Apple's, then\n`
  lea rsi,[p_nobcm]
  call fdelete
  stc
  ret
.again:
  cmp byte [bjtried],0          ; the driver works; the network did not let us in: ask the person
  je .reset
  cmp byte [uion],0
  je .reset
  uiset uimsg,'Joined, but the network gave no address'
  cmp byte [bjoined],0
  jne .askp
  uiset uimsg,'No answer from it: is this the right network?'
  cmp byte [bjlink],0
  je .askp
  uiset uimsg,'Wrong password, try again'
.askp:
  call ui_again
  jnc .run
  cmp byte [uion],0             ; Esc, or a cable
  je .given
  cmp qword [wjn],0
  jne .reset                    ; nobody there
.given:
  lea rsi,[p_nobcm]
  call fdelete
  print `not joined\n`
  stc
  ret
.reset:
  call fc_shut
  print `it did not come up.\n[starting again with Apple's]\n`
  call log_sync
  rt ResetSystem,0,0,0,0

bcm_run:                        ; start it, to stay, its report for the log only. CF if it did not work
  mov byte [bauto],1
  mov byte [bonreq],1
  call flush
  mov byte [muted],1
  print `\n`
  call bcm_start
  setc [bmark]
  call flush
  mov byte [muted],0
  cmp byte [bmark],0
  jne .no
  mov byte [blost],0
  mov byte [bfresh],1
  clc
  ret
.no:
  stc
  ret

bcm_quick:                      ; before a connection: if the chip said the network went away, get it
  push rax                      ; back first. Preserves all
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  push r10
  push r11
  call bcm_poll
  cmp byte [blost],0
  je .r
  call bcm_again
.r:
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rax
  ret

bcm_idle:                       ; while a program waits: take what came, answer who asks for us. What there
  mov byte [muted],1            ; is to say goes to the log, not over the program's screen
  call snd_poll
bcm_turn:                       ; the same without the T2
  mov byte [muted],1
  call bcm_poll
  call flush
  mov byte [muted],0
  ret

bcm_alive:                      ; does the router still answer over our driver? CF if not
  push rbx
  cmp qword [bdma],0
  je .no
  call bcm_poll
  cmp byte [blost],0
  jne .no
  mov eax,[mygw]
  mov [bgw],eax
  test eax,eax
  jz .yes                       ; nobody to ask
  mov eax,[mysta]
  mov [bsta],eax
  mov dword [barplen],42
  call flush
  mov rax,[nquiet]
  push rax
  push rax
  mov byte [nquiet],1
  mov byte [muted],1
  mov ebx,3
.t:
  lea rsi,[bcast]
  call bcm_arpt
  test eax,eax
  jnz .td
  dec ebx
  jnz .t
.td:
  call flush
  mov byte [muted],0
  pop rax
  pop rax
  mov [nquiet],rax
  test ebx,ebx
  jz .no
.yes:
  clc
  pop rbx
  ret
.no:
  stc
  pop rbx
  ret

bcm_again:                      ; stop the chip, start it and join afresh. CF if that did not work
  push rbx
  push r12
  push r13
  push r14
  push r15
  call flush
  mov byte [muted],1            ; what was wrong, for the log only
  cmp byte [blost],0
  je .dumb
  print `\n[Wi-Fi: the chip said we are off the network: event `
  mov eax,[blostev]
  call putdec
  print `, reason `
  mov eax,[blostwy]
  call putdec
  jmp .why
.dumb:
  print `\n[Wi-Fi: the router did not answer`
.why:
  print `; frames received so far `
  mov eax,[brxn]
  call putdec
  print `, sent `
  mov eax,[btxpost]
  call putdec
  print `, confirmed `
  mov eax,[btxdone]
  call putdec
  print `]`
  call bcm_trail
  call flush
  call nq_drop
  mov byte [muted],1
  mov byte [muted],0
  print `\n[Wi-Fi: starting our own driver again: `
  call flush
  mov byte [ownbcm],0           ; frames meanwhile are not for our TCP/IP
  cmp qword [bdma],0
  je .off
  call bcm_guard
  bs RaiseTPL,16
  mov [btpl],rax
  call bcm_passive              ; its processor halted: nothing more goes into our memory
  bs RestoreTPL,[btpl]
  call bcm_unguard
  mov byte [bdataok],0
  call bcm_dmafree
.off:
  call bcm_run
  mov byte [ownbcm],1
  jc .no
  print `joined]\n`
  clc
  jmp .r
.no:
  mov byte [blost],1            ; the next connection tries again
  print `no luck]\n`
  stc
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

%ifndef BCMWD
  %define BCMWD 120             ; seconds our driver has the machine to itself, at most
%endif
bcm_guard:                      ; the firmware's own watchdog does not run while we hold its timers
  push rbx                      ; back, nor any event of its. The clock's interrupt does: our table of
  push rsi                      ; interrupts, for now, looks at the time on each and passes it on
  push rdi
  sidt [gold]
  movzx ecx,word [gold]
  inc ecx
  cmp ecx,4096
  ja .r                         ; no table we know
  mov [gsize],ecx
  lea rdi,[gidt]
  mov rsi,[gold+2]
  rep movsb
  mov ecx,32                    ; faults stay the firmware's
.v:
  mov eax,ecx
  shl eax,4
  cmp eax,[gsize]
  jae .on
  lea rdi,[gidt]
  add rdi,rax
  lea rsi,[gstub]
  add rsi,rax
  mov eax,[rdi+8]               ; where the firmware wants it
  shl rax,32
  movzx edx,word [rdi+6]
  shl edx,16
  or rax,rdx
  movzx edx,word [rdi]
  or rax,rdx
  lea rdx,[gwas]
  mov [rdx+rcx*8],rax
  mov byte [rsi],0x68           ; push vector
  mov [rsi+1],ecx
  mov byte [rsi+5],0xE9         ; jmp bcm_tick
  lea rax,[bcm_tick]
  lea rdx,[rsi+10]
  sub rax,rdx
  mov [rsi+6],eax
  mov rax,rsi
  mov [rdi],ax
  shr rax,16
  mov [rdi+6],ax
  shr rax,16
  mov [rdi+8],eax
  inc ecx
  cmp ecx,256
  jb .v
.on:
  mov rax,[tschz]
  mov ecx,BCMWD
  mul rcx
  mov rbx,rax
  rdtsc
  shl rdx,32
  or rax,rdx
  add rax,rbx
  mov [gdead],rax
  mov ax,[gold]
  mov [gnew],ax
  lea rax,[gidt]
  mov [gnew+2],rax
  mov byte [gon],1
  lidt [gnew]
.r:
  pop rdi
  pop rsi
  pop rbx
  ret

bcm_unguard:
  cmp byte [gon],0
  je .r
  lidt [gold]
  mov byte [gon],0
.r: ret

bcm_tick:                       ; an interrupt, its vector pushed: on to the firmware, unless we hang
  push rax
  push rdx
  rdtsc
  shl rdx,32
  or rax,rdx
  cmp rax,[gdead]
  jae .late
  mov edx,[rsp+16]
  lea rax,[gwas]
  mov rax,[rax+rdx*8]
  mov [rsp+16],rax
  pop rdx
  pop rax
  ret
.late:
  cld
  rt ResetSystem,0,0,0,0
  jmp $

bcm_start:                      ; CF clear if [bonreq], and our driver now carries the network
  push rbx
  push r12
  push r13
  push r14
  push r15
  mov byte [btouch],0
  mov byte [bjtried],0
  mov byte [ownbcm],0
  mov byte [bjoined],0
  mov byte [bdataok],0
  mov qword [bfw],0
  mov qword [bnv],0
  mov qword [bdma],0
  mov qword [bdmap],0
  call bcm_find
  jc .none
  call bcm_pci
  call bcm_load
  jc .keep
  call bcm_dma                  ; before Apple's driver is paused: the firmware may need timers for it
  print `  pausing Apple's driver (Wi-Fi stays off until the Mac restarts)\n`
  call log_sync                 ; what we know so far, in case the rest kills us
  mov dword [bcr4w],0
  mov byte [btouch],1
  call bcm_guard
  bs RaiseTPL,16                ; its timer no longer runs: the chip is ours. No file or network
  mov [btpl],rax                ; calls from here until it is restored
%ifdef HANGWIFI                 ; a build to test what happens when it hangs
  jmp $
%endif
  xor ecx,ecx
  call bcm_cfg
  cmp eax,BCM_ID
  jne .gone
  mov ecx,4                     ; memory and bus mastering on, in case its driver turned them off
  call bcm_cfg
  or eax,6
  mov edx,eax
  mov ecx,4
  call bcm_cfgw
  mov esi,0x18000000            ; chipcommon's first word: chip id, revision, kind of backplane
  call bcm_rd
  cmp eax,-1
  je .gone
  mov [bchip],eax
  print `  chip `
  movzx eax,word [bchip]
  call puthex16
  print `, revision `
  mov eax,[bchip]
  shr eax,16
  and eax,15
  call putdec
  print `\n`
  mov eax,[bchip]
  shr eax,28
  cmp eax,1
  jne .notai
  call bcm_erom
  call bcm_cores
  mov ecx,BCM_CC
  xor edx,edx
  call bcm_core
  jc .nocore
  mov [bccb],esi
  mov ecx,BCM_CR4
  xor edx,edx
  call bcm_core
  jc .nocore
  mov [bcr4b],esi
  mov [bcr4w],edi
  mov ecx,BCM_PCIE2
  xor edx,edx
  call bcm_core
  jc .nocore
  mov [bpcb],esi
  mov [bpcrev],eax
  call bcm_passive
  call bcm_reset
  call bcm_passive
  call bcm_ramsize
  print `  its RAM: `
  mov eax,[bramsz]
  shr eax,10
  call putdec
  print ` KB\n`
  cmp dword [bramsz],BCM_RAMEND-BCM_RAMBASE
  jne .oddram
  call bcm_attach
  call bcm_download
  jc .back
  call bcm_active
  call bcm_wait
  jc .back
  mov ecx,200000
  call ui_stall
  call bcm_msg
  call bcm_shared
  jmp .back
.notai:
  print `  not the backplane we know (AI)\n`
  jmp .back
.nocore:
  print `  a core we need is missing\n`
  jmp .back
.oddram:
  print `  not the 1280 KB we expected: stopped\n`
  jmp .back
.gone:
  print `  the chip does not answer\n`
.back:
%ifdef BADWIFI                  ; a build to test what happens when it does not work
  mov byte [bdataok],0
%endif
  cmp byte [bonreq],0           ; /bcm on, and it works: it stays ours
  je .halt
  cmp byte [bdataok],0
  je .halt
  bs RestoreTPL,[btpl]
  call bcm_unguard
  call bcm_free
  mov byte [bcmon],1
  print `  Wi-Fi is ours now: fumeos's network runs on our own driver until the Mac restarts\n`
  call log_sync
  clc
  jmp .r
.halt:
  cmp dword [bcr4w],0           ; halt whatever runs on it, so Apple's driver finds it quiet
  je .q
  call bcm_passive
.q:
  bs RestoreTPL,[btpl]
  call bcm_unguard
  call bcm_free
  cmp byte [bauto],0
  jne .stay
  print `  done: write down or photograph the above; restart the Mac to get Wi-Fi back\n`
  call log_sync
  cmp byte [fromdev],0          ; asked over the dev link: start again, so the log gets there
  je .stay
  call fc_shut
  print `  [restarting, as the dev link asked for this: the log goes back at the next start]\n`
  call log_sync
  rt ResetSystem,0,0,0,0
.stay:
  stc
  jmp .r
.none:
  print `[no Broadcom Wi-Fi chip (14E4:4464) on PCI]\n`
.keep:
  call bcm_free
  stc
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret
bcm_st:                         ; rax = a firmware status: "done", or its number
  test rax,rax
  jnz .e
  print `done\n`
  ret
.e:
  push rax
  print `status `
  pop rax
  call puthex64
  print `\n`
  ret

bcm_free:
  cmp byte [bdataok],0          ; the chip still uses the rings
  je .d
  cmp byte [bonreq],0
  jne .k
.d:
  call bcm_dmafree
.k:
  mov rax,[bfw]
  test rax,rax
  jz .n
  bs FreePool,rax
  mov qword [bfw],0
.n:
  mov rax,[bnv]
  test rax,rax
  jz .r
  bs FreePool,rax
  mov qword [bnv],0
.r: ret

bcm_cfgw:                       ; ecx = offset in the chip's PCI configuration, edx = value
  mov [bcfo],rcx
  mov [bcfg],edx
  proto PciWrite,[bpci],2,[bcfo],1,@bcfg
  ret

bcm_win:                        ; esi = an address on the chip's backplane -> rax = where it is now
  push rcx                      ; in the first window. Preserves the rest
  push rdx
  push r8
  push r9
  push r10
  push r11
  mov ecx,0x80                  ; the window's place in the PCI configuration
  mov edx,esi
  and edx,-4096
  call bcm_cfgw
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdx
  pop rcx
  mov eax,esi
  and eax,4095
  add rax,[bar0]
  ret

bcm_rd:                         ; esi = backplane address -> eax. Preserves the rest
  call bcm_win
  mov eax,[rax]
  ret

bcm_wr:                         ; esi = backplane address, edx = value. Preserves all but rax
  call bcm_win
  mov [rax],edx
  ret

bcm_us:                         ; ecx = microseconds. Preserves all
  push rax
  push rcx
  push rdx
  push r8
  push r9
  push r10
  push r11
  bs Stall,rcx
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdx
  pop rcx
  pop rax
  ret

bcm_erom:                       ; the chip's own table of its cores -> bcores, [bncore]
  push rbx
  push r12
  push r13
  push r14
  push r15
  mov qword [bncore],0
  mov esi,0x18000000+0xFC
  call bcm_rd
  mov ebx,eax                   ; where in the table we read
  mov r15d,4096                 ; words at most, should it never end
.next:
  dec r15d
  jz .done
  call .desc
  cmp ecx,15                    ; its end
  je .done
  test al,1
  jz .next
  cmp ecx,1                     ; a component: a core
  jne .next
  mov r12d,eax
  shr r12d,8
  and r12d,0xFFF                ; its id
  call .desc
  mov r13d,eax                  ; ports and revision
  mov eax,r13d
  shr eax,14
  and eax,0x1F
  mov ecx,r13d
  shr ecx,19
  and ecx,0x1F
  add eax,ecx
  jnz .ports
  cmp r12d,0x827                ; power unit
  je .ports
  cmp r12d,0x840                ; GCI
  jne .next
.ports:
  mov dword [bereg],0
  mov dword [bewrap],0
  call .desc
  cmp ecx,3                     ; a master port: its wrapper is a master wrapper
  je .mw
  sub ebx,4
  cmp ecx,5
  jne .next
  mov dword [bewt],2
  jmp .scan
.mw:
  mov dword [bewt],3
.scan:
  call .desc
  cmp ecx,15
  je .eot
  cmp ecx,1
  je .border
  cmp ecx,5
  jne .scan
  mov r14d,eax                  ; an address
  test al,8
  jz .lo
  add ebx,4                     ; its upper half
.lo:
  mov ecx,r14d
  shr ecx,4
  and ecx,3                     ; its size: 4K, 8K, 16K, or a size word follows
  cmp ecx,3
  jne .sz
  call .desc
  test al,8
  jz .sz3
  add ebx,4
.sz3:
  mov ecx,3
.sz:
  cmp ecx,1
  ja .again
  mov ecx,r14d
  shr ecx,6
  and ecx,3                     ; registers (0) or a wrapper
  mov eax,r14d
  and eax,0xFFFFF000
  test ecx,ecx
  jnz .notreg
  cmp dword [bereg],0
  jne .notreg
  mov [bereg],eax
.notreg:
  cmp ecx,[bewt]
  jne .again
  cmp dword [bewrap],0
  jne .again
  mov [bewrap],eax
.again:
  cmp dword [bereg],0
  je .scan
  cmp dword [bewrap],0
  je .scan
  jmp .add
.border:
  sub ebx,4
.add:
  mov rax,[bncore]
  cmp eax,BCM_NCORE
  jae .next
  shl eax,4
  lea rcx,[bcores]
  add rcx,rax
  mov [rcx],r12d
  mov eax,r13d
  shr eax,24
  mov [rcx+4],eax
  mov eax,[bereg]
  mov [rcx+8],eax
  mov eax,[bewrap]
  mov [rcx+12],eax
  inc qword [bncore]
  jmp .next
.eot:
  sub ebx,4
  jmp .next
.done:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret
.desc:                          ; the table's next word -> eax, ecx = its kind
  mov esi,ebx
  call bcm_rd
  add ebx,4
  mov ecx,eax
  and ecx,15
  mov edx,ecx
  and edx,~8
  cmp edx,5
  jne .dr
  mov ecx,5
.dr: ret

bcm_core:                       ; ecx = core id, edx = which (0 = first) -> esi = registers,
  lea rax,[bcores]              ; edi = wrapper, eax = revision. CF if none
  mov r8,[bncore]
.l:
  test r8,r8
  jz .no
  cmp [rax],ecx
  jne .n
  test edx,edx
  jz .yes
  dec edx
.n:
  add rax,16
  dec r8
  jmp .l
.yes:
  mov esi,[rax+8]
  mov edi,[rax+12]
  mov eax,[rax+4]
  clc
  ret
.no:
  stc
  ret

bcm_cores:                      ; one line: each core's id/revision
  push rbx
  push r12
  print `  cores:`
  lea rbx,[bcores]
  mov r12,[bncore]
.l:
  test r12,r12
  jz .e
  print ` `
  mov eax,[rbx]
  call puthex16
  print `/`
  mov eax,[rbx+4]
  call putdec
  add rbx,16
  dec r12
  jmp .l
.e:
  print `\n`
  pop r12
  pop rbx
  ret

bcm_cdis:                       ; edi = a core's wrapper, ecx = before reset, edx = in reset:
  push rbx                      ; hold the core in reset
  push r12
  mov ebx,ecx
  mov r12d,edx
  lea esi,[rdi+BCMA_RESET]
  call bcm_rd
  test al,1
  jnz .in
  lea esi,[rdi+BCMA_IOCTL]
  mov edx,ebx
  or edx,3                      ; clock on, forced
  call bcm_wr
  call bcm_rd
  lea esi,[rdi+BCMA_RESET]
  mov edx,1
  call bcm_wr
  mov ecx,20
  call bcm_us
  mov ebx,30
.w:
  call bcm_rd
  cmp eax,1
  je .in
  mov ecx,10
  call bcm_us
  dec ebx
  jnz .w
.in:
  lea esi,[rdi+BCMA_IOCTL]
  mov edx,r12d
  or edx,3
  call bcm_wr
  call bcm_rd
  pop r12
  pop rbx
  ret

bcm_creset:                     ; edi = wrapper, ecx, edx as bcm_cdis, r8d = after: reset the core
  push rbx
  push r12
  mov r12d,r8d
  call bcm_cdis
  mov ebx,51
.l:
  lea esi,[rdi+BCMA_RESET]
  call bcm_rd
  test al,1
  jz .ok
  xor edx,edx
  call bcm_wr
  dec ebx
  jz .ok
  mov ecx,50
  call bcm_us
  jmp .l
.ok:
  lea esi,[rdi+BCMA_IOCTL]
  mov edx,r12d
  or edx,1
  call bcm_wr
  call bcm_rd
  pop r12
  pop rbx
  ret

bcm_passive:                    ; halt the chip's processor and hold its radios, to load it
  push rbx
  mov edi,[bcr4w]
  lea esi,[rdi+BCMA_IOCTL]
  call bcm_rd
  and eax,BCM_CPUHALT
  mov ecx,eax
  mov edx,BCM_CPUHALT
  mov r8d,BCM_CPUHALT
  call bcm_creset
  xor ebx,ebx
.d:
  mov ecx,BCM_D11
  mov edx,ebx
  call bcm_core
  jc .r
  mov ecx,0xC                   ; PHY in reset, its clock on
  mov edx,4
  call bcm_cdis
  inc ebx
  jmp .d
.r:
  pop rbx
  ret

bcm_reset:                      ; the chip's watchdog resets all of it, as Linux does
  push rbx
  mov ecx,0xBC                  ; link power saving off meanwhile
  call bcm_cfg
  mov ebx,eax
  and eax,~3
  mov edx,eax
  mov ecx,0xBC
  call bcm_cfgw
  mov esi,[bccb]
  add esi,0x80
  mov edx,4
  call bcm_wr
  bs Stall,100000
  mov ecx,0xBC
  mov edx,ebx
  call bcm_cfgw
  cmp dword [bpcrev],13         ; older PCIe cores lose some configuration: write it back
  ja .mb
  lea rbx,[bcm_cfgl]
.c:
  movzx edx,word [rbx]
  test edx,edx
  jz .mb
  mov esi,[bpcb]
  add esi,0x120
  call bcm_wr
  add esi,4
  call bcm_rd
  mov edx,eax
  call bcm_wr
  add rbx,2
  jmp .c
.mb:
  mov esi,[bpcb]                ; its mailbox interrupts: clear what is pending
  add esi,0x48
  cmp dword [bpcrev],64
  jb .m
  add esi,0xC30-0x48
.m:
  call bcm_rd
  cmp eax,-1
  je .r
  mov edx,eax
  call bcm_wr
.r:
  pop rbx
  ret
bcm_cfgl: dw 4,0x4C,0x58,0x5C,0x60,0x64,0xDC,0x228,0x248,0x4E0,0x4F4,0

bcm_ramsize:                    ; its RAM: the processor's banks, added up -> [bramsz]
  push rbx
  push r12
  push r13
  mov esi,[bcr4b]
  add esi,4
  call bcm_rd
  mov ebx,eax
  and ebx,15
  shr eax,4
  and eax,15
  add ebx,eax
  xor r12d,r12d
  xor r13d,r13d
.l:
  cmp r12d,ebx
  jae .e
  mov esi,[bcr4b]
  add esi,0x40
  mov edx,r12d
  call bcm_wr
  add esi,4
  call bcm_rd
  mov ecx,13                    ; blocks of 8 KB, or of 1 KB
  test eax,0x200
  jz .k
  mov ecx,10
.k:
  and eax,0x7F
  inc eax
  shl eax,cl
  add r13d,eax
  inc r12d
  jmp .l
.e:
  mov [bramsz],r13d
  pop r13
  pop r12
  pop rbx
  ret

bcm_attach:                     ; the second window may be sized wrong until this is written back
  mov esi,[bpcb]
  add esi,0x120
  mov edx,0x4E0
  call bcm_wr
  add esi,4
  call bcm_rd
  mov edx,eax
  call bcm_wr
  ret

bcm_load:                       ; the firmware and its settings, from the stick. CF if not there
  bs AllocatePool,2,BCM_FWROOM,@bfw
  test rax,rax
  jnz .mem
  bs AllocatePool,2,BCM_NVROOM*2,@bnv
  test rax,rax
  jnz .mem
  lea rsi,[p_bfw]
  mov rdi,[bfw]
  mov ecx,BCM_FWROOM
  call fread
  jc .nofw
  mov [bfwn],rax
  cmp rax,BCM_FWROOM
  jae .nofw
  cmp rax,1024
  jb .nofw
  print `  firmware: `
  mov rax,[bfwn]
  call putdec
  print ` bytes from the stick\n`
  lea rsi,[p_bnv]
  mov rdi,[bnv]
  mov ecx,BCM_NVROOM
  call fread
  jc .nonv
  cmp rax,BCM_NVROOM-512        ; room for the padding, the token and the seed
  jae .nonv
  mov rsi,[bnv]
  mov rcx,rax
  mov rdi,rsi
  add rdi,BCM_NVROOM
  call bcm_nvpack
  mov [bnvn],rax
  print `  its settings: `
  mov rax,[bnve]
  call putdec
  print ` entries, `
  mov rax,[bnvn]
  call putdec
  print ` bytes packed, token `
  mov rax,[bnv]
  add rax,BCM_NVROOM-4
  add rax,[bnvn]
  mov eax,[rax]
  call puthex32
  print `\n`
  clc
  ret
.mem:
  print `  no memory for the firmware\n`
  stc
  ret
.nofw:
  lea rsi,[p_bfw]
  jmp .miss
.nonv:
  lea rsi,[p_bnv]
.miss:
  push rsi
  print `  not on the stick, or not usable: `
  pop rsi
  call puts
  print `\n`
  stc
  ret

bcm_nvpack:                     ; rsi = settings text, rcx = length, rdi = room -> rax = bytes:
  push rbx                      ; key=value entries, each zero-ended, padded to a word, then a token
  push r12                      ; of the length in words, as Linux's brcmf_fw_nvram_strip packs it
  push r13
  mov r12,rdi
  lea r13,[rsi+rcx]
  mov qword [bnve],0
  cld
.line:
  cmp rsi,r13
  jae .end
  mov al,[rsi]
  call .alnum
  jc .skip
  mov rbx,rdi                   ; where this entry starts, to take it back
.key:
  cmp rsi,r13
  jae .drop
  mov al,[rsi]
  cmp al,'='
  je .eq
  call .ok
  jc .drop
  stosb
  inc rsi
  jmp .key
.eq:
  stosb
  inc rsi
.val:
  cmp rsi,r13
  jae .done
  mov al,[rsi]
  call .ok
  jc .done
  stosb
  inc rsi
  jmp .val
.done:
  mov byte [rdi],0
  inc rdi
  inc qword [bnve]
  jmp .skip
.drop:
  mov rdi,rbx
.skip:                          ; on to the next line
  cmp rsi,r13
  jae .end
  lodsb
  cmp al,10
  je .line
  cmp al,13
  je .line
  jmp .skip
.end:
  mov rax,rdi
  sub rax,r12
  lea rcx,[rax+4]
  and rcx,-4                    ; one zero at least, then to a whole word
.z:
  cmp rax,rcx
  jae .t
  mov byte [r12+rax],0
  inc rax
  jmp .z
.t:
  mov rdx,rcx
  shr edx,2
  mov eax,edx
  not eax
  shl eax,16
  and edx,0xFFFF
  or eax,edx
  mov [r12+rcx],eax
  lea rax,[rcx+4]
  pop r13
  pop r12
  pop rbx
  ret
.ok:                            ; al: CF unless it may be in a key or a value
  cmp al,'#'
  je .bad
  cmp al,0x20
  jb .bad
  cmp al,0x7F
  jae .bad
  clc
  ret
.alnum:                         ; al: CF unless a letter or digit
  mov ah,al
  or ah,0x20
  cmp al,'0'
  jb .bad
  cmp al,'9'
  jbe .good
  cmp ah,'a'
  jb .bad
  cmp ah,'z'
  ja .bad
.good:
  clc
  ret
.bad:
  stc
  ret

bcm_download:                   ; the firmware to the start of its RAM; the settings and a random
  push rbx                      ; seed to its end. CF if it did not read back the same
  cld
  mov rdi,[bar1]
  add rdi,BCM_RAMBASE
  mov rsi,[bfw]
  mov rcx,[bfwn]
  add rcx,3
  shr rcx,2
  rep movsd
  mov rsi,[bfw]
  mov rdi,[bar1]
  add rdi,BCM_RAMBASE
  mov rcx,[bfwn]
  shr rcx,2
  xor ebx,ebx                   ; words that differ
.v:
  mov eax,[rdi]
  cmp eax,[rsi]
  je .vs
  inc ebx
.vs:
  add rsi,4
  add rdi,4
  dec rcx
  jnz .v
  print `  firmware loaded`
  test ebx,ebx
  jz .vok
  print `, but `
  mov eax,ebx
  call putdec
  print ` words read back wrong\n`
  stc
  jmp .r
.vok:
  print `, and it reads back the same\n`
  mov rbx,[bar1]
  mov dword [rbx+BCM_RAMEND-4],0
  mov rcx,[bnvn]                ; the settings, ending at the very end
  mov rdi,rbx
  add rdi,BCM_RAMEND
  sub rdi,rcx
  mov [bnva],rdi
  mov rsi,[bnv]
  add rsi,BCM_NVROOM
  shr rcx,2
  rep movsd
  mov rdi,[bnva]                ; below them, the seed's footer, and 256 random bytes below that
  sub rdi,8
  mov dword [rdi],256
  mov dword [rdi+4],0xFEEDC0DE
  sub rdi,256
  rdtsc
  shl rdx,32
  or rax,rdx
  mov r8,rax
  mov ecx,64
.s:
  mov rax,r8                    ; xorshift
  shl rax,13
  xor r8,rax
  mov rax,r8
  shr rax,7
  xor r8,rax
  mov rax,r8
  shl rax,17
  xor r8,rax
  mov [rdi],r8d
  add rdi,4
  dec ecx
  jnz .s
  mov eax,[rbx+BCM_RAMEND-4]    ; the last word now: when it changes, the firmware is up
  mov [bwrit],eax
  clc
.r:
  pop rbx
  ret

bcm_active:                     ; the processor runs, from the firmware's first word
  mov rax,[bfw]
  mov edx,[rax]
  mov rax,[bar1]
  mov [rax],edx
  mov edi,[bcr4w]
  mov ecx,BCM_CPUHALT
  xor edx,edx
  xor r8d,r8d
  jmp bcm_creset

bcm_wait:                       ; up to 5 s for the firmware to say where its shared area is.
  push rbx                      ; CF if it does not
  print `  started it, waiting for it: `
  call flush
  mov ebx,100
.l:
  mov ecx,50000
  call ui_stall
  mov rax,[bar1]
  mov eax,[rax+BCM_RAMEND-4]
  cmp eax,[bwrit]
  jne .up
  dec ebx
  jnz .l
  print `no word from it in 5 s\n`
  stc
  jmp .r
.up:
  mov eax,101
  sub eax,ebx
  lea eax,[rax+rax*4]
  lea eax,[rax+rax*4]
  add eax,eax                   ; times 50 ms
  print `up after `
  call putdec
  print ` ms\n`
  clc
.r:
  pop rbx
  ret


; ---- the rings: how the host and the firmware talk ----
; One block of memory the chip may reach (through the IOMMU: PciIo maps it), holding the five
; common rings, the ring positions, the command buffer and the buffers for answers and events.
; We poll; no interrupts. As Linux's brcmfmac (pcie.c, msgbuf.c, commonring.c) does it.
%define PciMap 72
%define PciUnmap 80
%define PciAllocBuf 88
%define PciFreeBuf 96
DM_CS   equ 0x0000              ; control, to the chip: 64 x 40
DM_CC   equ 0x1000              ; control, from the chip: 64 x 24
DM_IDX  equ 0x2000              ; ring positions, 4 bytes each
DM_SCR  equ 0x2800              ; scratch, 8 bytes
DM_UPD  equ 0x2C00              ; ring updates, 1 KB
DM_IOC  equ 0x3000              ; a command's buffer
DM_RP   equ 0x4000              ; receive buffers, to the chip: 256 x 32
DM_TC   equ 0x6000              ; sent, from the chip: 256 x 24
DM_RC   equ 0x8000              ; received, from the chip: 256 x 40
DM_RESP equ 0x10000             ; 8 buffers of 8 KB for answers
DM_EVT  equ 0x20000             ; 8 for events
DM_RX   equ 0x30000             ; 32 buffers of 2 KB for frames from the network
DM_FR0  equ 0x40000             ; for sending: broadcasts, 256 x 48
DM_FR1  equ 0x43000             ; and frames to the access point
DM_TX   equ 0x46000             ; 16 buffers of 2 KB for frames we send
DM_SIZE equ 0x4E000
BCM_NBUF equ 8
BCM_NRX equ 32

bcm_dma:                        ; the block, mapped for the chip -> [bdma] host, [bdmd] chip's view
  mov qword [bdma],0
  mov qword [bdmap],0
  proto PciAllocBuf,[bpci],0,4,DM_SIZE/4096,@bdma,0
  test rax,rax
  jnz .no
  mov rdi,[bdma]
  mov ecx,DM_SIZE
  xor eax,eax
  cld
  rep stosb
  mov qword [bdmn],DM_SIZE
  proto PciMap,[bpci],2,[bdma],@bdmn,@bdmd,@bdmap
  test rax,rax
  jnz .nomap
  cmp qword [bdmn],DM_SIZE
  jne .nomap
  print `  memory for the rings at `
  mov rax,[bdma]
  call puthex64
  print `; the chip sees it at `
  mov rax,[bdmd]
  call puthex64
  print `\n`
  ret
.nomap:
  push rax
  print `  could not map memory for the chip: `
  pop rax
  call bcm_st
  proto PciFreeBuf,[bpci],DM_SIZE/4096,[bdma]
  mov qword [bdma],0
  mov qword [bdmap],0
  ret
.no:
  push rax
  print `  no memory for the rings: `
  pop rax
  call bcm_st
  mov qword [bdma],0
  ret

bcm_dmafree:
  mov rax,[bdmap]
  test rax,rax
  jz .f
  proto PciUnmap,[bpci],rax
  mov qword [bdmap],0
.f:
  mov rax,[bdma]
  test rax,rax
  jz .r
  proto PciFreeBuf,[bpci],DM_SIZE/4096,rax
  mov qword [bdma],0
.r: ret

bcm_dev:                        ; rax = offset in the block -> its address as the chip sees it
  add rax,[bdmd]
  ret

bcm_put64:                      ; rdi = place in the chip's RAM (host view), rax = offset in the block:
  call bcm_dev                  ; its chip address, low word then high
  mov [rdi],eax
  shr rax,32
  mov [rdi+4],eax
  ret

bcm_msg:                        ; set up the rings, tell the firmware we are ready, ask it two things
  push rbx
  push r12
  push r13
  push r14
  push r15
  cmp qword [bdma],0
  je .r
  mov rbx,[bar1]
  mov eax,[rbx+BCM_RAMEND-4]
  call bcm_tcm
  jc .r
  mov r14,rax                   ; the shared area
  mov eax,[r14]
  mov [bshfl],eax
  test eax,0x10000
  jz .noidx
  test eax,0x100000
  jnz .noidx
  movzx eax,word [r14+36]       ; where in each item from the chip its message starts
  mov [brxoff],rax
  mov eax,[r14+48]
  call bcm_tcm
  jc .r
  mov r12,rax                   ; ring information
  movzx eax,word [r12+54]       ; rings to the chip
  movzx ecx,word [r12+56]       ; and from it
  lea edx,[rax+rcx]
  shl edx,3
  cmp edx,DM_SCR-DM_IDX
  ja .many
  shl eax,2
  shl ecx,2
  mov qword [bih2dw],DM_IDX
  lea rdx,[rax+DM_IDX]
  mov [bih2dr],rdx
  add rdx,rax
  mov [bid2hw],rdx
  add rdx,rcx
  mov [bid2hr],rdx
  lea rdi,[r12+20]              ; where the four position arrays are, for the chip
  mov rax,[bih2dw]
  call bcm_put64
  lea rdi,[r12+28]
  mov rax,[bih2dr]
  call bcm_put64
  lea rdi,[r12+36]
  mov rax,[bid2hw]
  call bcm_put64
  lea rdi,[r12+44]
  mov rax,[bid2hr]
  call bcm_put64
  mov eax,[r12]                 ; the rings' descriptions: size, item size, where
  call bcm_tcm
  jc .r
  mov r13,rax
  lea r15,[bcm_rtab]
  mov ecx,5
.ring:
  movzx eax,word [r15]
  mov [r13+4],ax
  movzx eax,word [r15+2]
  mov [r13+6],ax
  mov eax,[r15+4]
  lea rdi,[r13+8]
  push rcx
  call bcm_put64
  pop rcx
  add r13,16
  add r15,8
  dec ecx
  jnz .ring
  lea rdi,[r14+56]              ; scratch and ring-update buffers
  mov eax,DM_SCR
  call bcm_put64
  mov dword [r14+52],8
  lea rdi,[r14+68]
  mov eax,DM_UPD
  call bcm_put64
  mov dword [r14+64],1024
  mov dword [bcsw],0
  mov dword [bccr],0
  mov word [btrans],0
  mov dword [backs],0
  mov dword [bevts],0
  mov dword [bodd],0
  print `  rings set up`
  test dword [bshfl],0x10000000
  jz .nr
  mov esi,[bpcb]                ; host ready
  add esi,0x144
  mov edx,1
  call bcm_wr
  print `, host ready rung`
.nr:
  print `\n`
  xor ebx,ebx                   ; buffers for answers and for events
.post:
  mov r8d,0xB
  lea r9d,[rbx+0x100]
  mov r10d,ebx
  shl r10d,13
  add r10d,DM_RESP
  call bcm_bufpost
  mov r8d,0xD
  lea r9d,[rbx+0x200]
  mov r10d,ebx
  shl r10d,13
  add r10d,DM_EVT
  call bcm_bufpost
  inc ebx
  cmp ebx,BCM_NBUF
  jb .post
  mov dword [brpw],0
  mov dword [brcr],0
  mov dword [brxn],0
  mov dword [beapol],0
  xor ebx,ebx
.rxp:
  mov ecx,ebx
  call bcm_rxpost
  inc ebx
  cmp ebx,BCM_NRX
  jb .rxp
  mov ecx,50
.settle:
  push rcx
  call bcm_poll
  mov ecx,1000
  call bcm_us
  pop rcx
  dec ecx
  jnz .settle
  print `  asking its version: `
  call flush
  mov ecx,262                   ; get a variable
  lea rsi,[s_ver]
  call bcm_ioctl
  jc .noans
  call bcm_ansstr
  print `  asking its address: `
  call flush
  mov ecx,262
  lea rsi,[s_mac]
  call bcm_ioctl
  jc .noans
  mov eax,[bans]
  mov [bmac],eax
  mov ax,[bans+4]
  mov [bmac+4],ax
  lea rsi,[bans]
  mov ecx,6
.m:
  lodsb
  call puthexb
  dec ecx
  jz .md
  push rsi
  push rcx
  print `:`
  pop rcx
  pop rsi
  jmp .m
.md:
  print `\n`
  call bcm_join
  cmp byte [bjoined],0
  je .tally
  call bcm_data
  jmp .tally
.noans:
  print `no answer in 2 s\n`
.tally:
  print `  from it: `
  mov eax,[backs]
  call putdec
  print ` acknowledgements, `
  mov eax,[bevts]
  call putdec
  print ` events, `
  mov eax,[bodd]
  call putdec
  print ` other messages\n`
  jmp .r
.noidx:
  print `  it wants ring positions kept some other way: not done yet\n`
  jmp .r
.many:
  print `  more rings than we made room for\n`
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

bcm_rtab:                       ; the five common rings: items, item size, offset in the block
  dw 64,40
  dd DM_CS
  dw 256,32
  dd DM_RP
  dw 64,24
  dd DM_CC
  dw 256,24
  dd DM_TC
  dw 256,40
  dd DM_RC

bcm_slot:                       ; -> rdi = the next item of the control ring to the chip, zeroed.
  push rcx                      ; Preserves the rest but rax
  mov eax,[bcsw]
  lea eax,[rax+rax*4]
  shl eax,3                     ; 40 bytes an item
  mov rdi,[bdma]
  add rdi,rax
  push rdi
  mov ecx,40
  xor eax,eax
  cld
  rep stosb
  pop rdi
  pop rcx
  ret

bcm_post:                       ; the item is written: move our position on and ring the doorbell
  mov eax,[bcsw]
  inc eax
  cmp eax,64
  jb .k
  xor eax,eax
.k:
  mov [bcsw],eax
  mov rdx,[bdma]
  add rdx,[bih2dw]
  mov [rdx],eax                 ; ring 0's write position
  mfence
  mov esi,[bpcb]
  add esi,0x140
  mov edx,1
  jmp bcm_wr

bcm_bufpost:                    ; r8d = kind (answer 0xB, event 0xD), r9d = its id, r10d = offset of its
  call bcm_slot                 ; 8 KB buffer in the block
  mov [rdi],r8b
  mov [rdi+4],r9d
  mov word [rdi+8],8192
  mov eax,r10d
  call bcm_dev
  mov [rdi+16],eax
  shr rax,32
  mov [rdi+20],eax
  jmp bcm_post

bcm_ioctl:                      ; ecx = command, rsi = asciz variable name: sent; up to 2 s for the
  push rbx                      ; answer -> [bans], [biolen], [biost]; eax = its status, 0 for
  mov ebx,ecx                   ; done. CF if no answer
  call bcm_iocbuf
.c:
  lodsb
  stosb
  test al,al
  jnz .c
  mov edx,1024
  jmp bcm_iocgo

bcm_setvar:                     ; rsi = asciz variable name, rdx = its new value, r8d = its length.
  push rbx                      ; As bcm_ioctl
  mov ebx,263
  call bcm_iocbuf
  mov r9,rdi
.c:
  lodsb
  stosb
  test al,al
  jnz .c
  mov rsi,rdx
  mov ecx,r8d
  rep movsb
  mov rdx,rdi
  sub rdx,r9
  jmp bcm_iocgo

bcm_setint:                     ; rsi = asciz variable name, eax = its new value
  mov [bival],eax
  lea rdx,[bival]
  mov r8d,4
  jmp bcm_setvar

bcm_iocint:                     ; ecx = command, eax = a number to go with it
  mov [bival],eax
  lea rsi,[bival]
  mov edx,4
bcm_iocset:                     ; ecx = command, rsi = what goes with it, edx = its length
  push rbx
  mov ebx,ecx
  call bcm_iocbuf
  mov ecx,edx
  rep movsb
bcm_iocgo:                      ; ebx = command, edx = length of the buffer; rbx pushed
  call bcm_slot
  mov byte [rdi],9              ; a command, its buffer by address
  mov dword [rdi+4],0xFFFE
  mov [rdi+8],ebx
  inc word [btrans]
  mov ax,[btrans]
  mov [rdi+12],ax
  mov [rdi+14],dx
  mov [rdi+16],dx
  mov eax,DM_IOC
  call bcm_dev
  mov [rdi+24],eax
  shr rax,32
  mov [rdi+28],eax
  call bcm_post
  mov byte [biodone],0
  mov ebx,2000
.w:
  call bcm_poll
  cmp byte [biodone],0
  jne .got
  mov ecx,1000
  call bcm_us
  dec ebx
  jnz .w
  stc
  jmp .r
.got:
  movsx eax,word [biost]
  test eax,eax
  jz .ok
  push rax
  print `[it says error `
  mov eax,[rsp]
  neg eax
  call putdec
  print `] `
  pop rax
.ok:
  clc
.r:
  pop rbx
  ret

bcm_iocbuf:                     ; -> rdi = the command buffer, zeroed. Preserves all but rax
  push rcx
  mov rdi,[bdma]
  add rdi,DM_IOC
  push rdi
  mov ecx,4096
  xor eax,eax
  cld
  rep stosb
  pop rdi
  pop rcx
  ret

bcm_ansstr:                     ; the answer as text, to its first zero
  lea rsi,[bans]
  mov ecx,[biolen]
  cmp ecx,1024
  jbe .l
  mov ecx,1024
.l:
  test ecx,ecx
  jz .e
  lodsb
  test al,al
  jz .e
  cmp al,32
  jb .n
  cmp al,126
  ja .n
  movzx eax,al
  call outc
.n:
  dec ecx
  jmp .l
.e:
  print `\n`
  ret

bcm_poll:                       ; whatever the firmware has put on the control ring from it
  cmp qword [bdma],0            ; stopped
  je .none
  push rbx
  push r12
  push rcx
  push rdx
  rdtsc                         ; how long nobody looked, for the log of a lost network
  shl rdx,32
  or rax,rdx
  mov rcx,rax
  xchg rcx,[bpolt]
  sub rax,rcx
  call bcm_ms
  pop rdx
  pop rcx
  mov [bpolgap],eax
  cmp eax,[nqgap]
  jbe .gk
  mov [nqgap],eax
.gk:
  cmp eax,[bgapmx]
  jbe .l
  mov [bgapmx],eax
.l:
  mov rax,[bdma]
  add rax,[bid2hw]
  mov ebx,[rax]                 ; its write position on that ring
  cmp ebx,64
  jae .r
  mov eax,[bccr]
  cmp eax,ebx
  je .r
  lea eax,[rax+rax*2]
  shl eax,3                     ; 24 bytes an item
  mov r12,[bdma]
  add r12,DM_CC
  add r12,rax
  add r12,[brxoff]
  call bcm_item
  mov eax,[bccr]
  inc eax
  cmp eax,64
  jb .k
  xor eax,eax
.k:
  mov [bccr],eax
  mov rdx,[bdma]
  add rdx,[bid2hr]
  mov [rdx],eax                 ; our read position, for it
  jmp .l
.r:
  call bcm_txc
.rx:
  mov rax,[bdma]                ; frames from the network
  add rax,[bid2hw]
  mov ebx,[rax+8]
  cmp ebx,256
  jae .x
  mov eax,[brcr]
  cmp eax,ebx
  je .x
  lea ecx,[rax+rax*4]
  shl ecx,3                     ; 40 bytes an item
  mov r12,[bdma]
  add r12,DM_RC
  add r12,rcx
  add r12,[brxoff]
  inc eax                       ; passed on before it is handled: what handles it may wait for more
  movzx eax,al
  mov [brcr],eax
  mov rdx,[bdma]
  add rdx,[bid2hr]
  mov [rdx+8],eax
  call bcm_rxitem
  jmp .rx
.x:
  pop r12
  pop rbx
.none:
  ret

bcm_rxpost:                     ; ecx = which 2 KB buffer: handed to the chip for a frame
  push rbx
  mov rbx,[bdma]
  mov eax,[brpw]
  shl eax,5                     ; 32 bytes an item
  lea rdi,[rbx+rax+DM_RP]
  push rcx
  push rdi
  mov ecx,32
  xor eax,eax
  cld
  rep stosb
  pop rdi
  pop rcx
  mov byte [rdi],0x11
  lea eax,[rcx+0x300]
  mov [rdi+4],eax
  mov word [rdi+10],2048
  mov eax,ecx
  shl eax,11
  add eax,DM_RX
  call bcm_dev
  mov [rdi+24],eax
  shr rax,32
  mov [rdi+28],eax
  mov eax,[brpw]
  inc eax
  movzx eax,al
  mov [brpw],eax
  mov rdx,rbx
  add rdx,[bih2dw]
  mov [rdx+4],eax               ; ring 1's write position
  mfence
  pop rbx
  mov esi,[bpcb]
  add esi,0x140
  mov edx,1
  jmp bcm_wr

bcm_rxitem:                     ; r12 = a frame the chip has put in one of our buffers
  cmp byte [r12],0x12
  jne .r
  mov ecx,[r12+4]
  sub ecx,0x300
  cmp ecx,BCM_NRX
  jae .r
  inc dword [brxn]
  push rcx
  push rcx
  movzx edx,word [r12+16]       ; where in the buffer it starts
  test edx,edx
  jnz .o
  mov rdx,[brxoff]
.o:
  mov eax,ecx
  shl eax,11
  add rax,[bdma]
  add rax,DM_RX
  add rax,rdx
  cmp byte [ownbcm],0           ; our TCP/IP takes it
  je .look
  push rax
  mov dl,'<'
  call bcm_dhshow
  pop rax
  cmp word [rax+12],0x0608      ; an ARP reply from the router, to us
  jne .na
  cmp word [rax+20],0x0200
  jne .na
  mov edx,[rax+28]
  cmp edx,[bgw]
  jne .na
  mov edx,[rax+32]
  cmp edx,[bmac]
  jne .na
  mov byte [barpr],1
  mov edx,[rax+22]              ; where it lives, for netq.inc
  mov [nqrmac],edx
  mov dx,[rax+26]
  mov [nqrmac+4],dx
.na:
  cmp word [rax+12],0x0608      ; the router asking who has an address: which
  jne .nq
  cmp word [rax+20],0x0100
  jne .nq
  mov edx,[rax+28]
  cmp edx,[bgw]
  jne .nq
  cmp dword [barpq],6
  jae .nq
  inc dword [barpq]
  push rax
  print `    [the router asks who has `
  mov rsi,[rsp]
  add rsi,38
  call putip
  print `]\n`
  pop rax
.nq:
  cmp dword [brxdump],8         ; the first few, as they came, while we learn
  jae .take
  inc dword [brxdump]
  push rax
  push rax
  print `    in: offset `
  movzx eax,word [r12+16]
  call putdec
  print `/`
  mov rax,[brxoff]
  call putdec
  print `, `
  movzx eax,word [r12+14]
  call putdec
  print ` bytes, flags `
  movzx eax,word [r12+18]
  call puthex16
  print `:`
  mov rsi,[rsp]
  xor ecx,ecx
.hx:
  push rcx
  push rsi
  print ` `
  pop rsi
  pop rcx
  mov al,[rsi+rcx]
  push rcx
  push rsi
  call puthexb
  pop rsi
  pop rcx
  inc ecx
  cmp ecx,40
  jb .hx
  print `\n`
  pop rax
  pop rax
.take:
  movzx ecx,word [r12+14]
  cmp ecx,OWN_BUF
  jbe .len
  mov ecx,OWN_BUF
.len:
  mov [olen],rcx
  mov rsi,rax
  lea rdi,[opkt]
  cld
  rep movsb
  pop rcx
  pop rcx
  call bcm_rxpost
  jmp own_frame
.look:
  movzx edx,word [rax+12]       ; its type
  xchg dl,dh
  cmp edx,0x888E
  jne .other
  inc dword [beapol]
  print `    [`
  mov eax,[bjms]
  call putdec
  print ` ms] a WPA2 handshake frame came to us, `
  movzx eax,word [r12+14]
  call putdec
  print ` bytes\n`
  jmp .back
.other:
  cmp dword [brxn],6
  ja .back
  push rdx
  print `    [`
  mov eax,[bjms]
  call putdec
  print ` ms] a frame came to us, type `
  pop rax
  call puthex16
  print `\n`
.back:
  pop rcx
  pop rcx
  jmp bcm_rxpost
.r: ret

bcm_item:                       ; r12 = one message from the firmware
  movzx eax,byte [r12]
  cmp eax,0xA                   ; it took our command
  je .ack
  cmp eax,0xC                   ; its answer
  je .ans
  cmp eax,0xE                   ; an event
  je .evt
  cmp eax,1
  je .st
  cmp eax,2
  je .st
  cmp eax,4                     ; a ring for sending made, or not
  je .fl
  inc dword [bodd]
  ret
.fl:
  movzx eax,word [r12+8]
  mov [bflst],eax
  mov byte [bflow],1
  test eax,eax
  jz .r
  mov byte [bflow],2
  ret
.ack:
  inc dword [backs]
  ret
.st:
  movzx eax,word [r12+8]
  test eax,eax
  jz .r
  push rax
  print `[it reports a problem: `
  movzx eax,byte [r12]
  call putdec
  print `/`
  pop rax
  call putdec
  print `] `
.r: ret
.ans:
  mov ax,[r12+8]
  mov [biost],ax
  movzx eax,word [r12+12]
  mov [biolen],eax
  mov eax,[r12+4]               ; which of our answer buffers
  sub eax,0x100
  cmp eax,BCM_NBUF
  jae .done
  push rax
  shl eax,13
  mov rsi,[bdma]
  add rsi,DM_RESP
  add rsi,rax
  lea rdi,[bans]
  mov ecx,1024
  cld
  rep movsb
  pop rax
  mov r10d,eax                  ; back to the firmware, for the next answer
  lea r9d,[rax+0x100]
  shl r10d,13
  add r10d,DM_RESP
  mov r8d,0xB
  call bcm_bufpost
.done:
  mov byte [biodone],1
  ret
.evt:
  inc dword [bevts]
  mov eax,[r12+4]
  sub eax,0x200
  cmp eax,BCM_NBUF
  jae .r
  push rax
  push rax
  movzx edx,word [r12+12]       ; the event as a network packet: Ethernet, Broadcom's
  cmp edx,48                    ; header, then the event
  jb .evr
  shl eax,13
  mov rsi,[bdma]
  add rsi,DM_EVT
  add rsi,rax
  add rsi,[brxoff]
  call bcm_event
.evr:
  pop rax
  pop rax
  mov r10d,eax
  lea r9d,[rax+0x200]
  shl r10d,13
  add r10d,DM_EVT
  mov r8d,0xD
  jmp bcm_bufpost

BTR_N equ 24
bcm_ms:                         ; rax = ticks -> eax = ms, at most 4000000000. Clobbers rcx, rdx
  xor edx,edx
  mov rcx,[tschz]
  test rcx,rcx
  jz .no
  push rbx
  mov rbx,rcx
  mov ecx,1000
  mul rcx
  cmp rdx,rbx
  jae .big
  div rbx
  pop rbx
  mov ecx,4000000000
  cmp rax,rcx
  cmova rax,rcx
  ret
.big:
  pop rbx
.no:
  xor eax,eax
  ret

bcm_note:                       ; ebx, r12d, r13d, eax = event, status, reason, flags: the last ones are kept for the log
  push rax                      ; Preserves all but rcx, rdx, rdi
  mov ecx,eax
  cmp ebx,124                   ; there are many of these while it looks for networks
  je .r
  cmp ebx,69
  je .r
  mov eax,[btrn]
  inc dword [btrn]
  xor edx,edx
  push rcx
  mov ecx,BTR_N
  div ecx
  pop rcx
  shl edx,4
  lea rdi,[btr]
  add rdi,rdx
  mov [rdi+8],bx
  mov [rdi+10],r12w
  mov [rdi+12],r13w
  mov [rdi+14],cx
  rdtsc
  mov [rdi],eax
  mov [rdi+4],edx
.r:
  pop rax
  ret

bcm_trail:                      ; those, the oldest first
  push rbx
  push r12
  print `\n  nobody had looked at the chip for `
  mov eax,[blostgap]
  call putdec
  print ` ms then, `
  mov eax,[bgapmx]
  call putdec
  print ` ms at most. Its last events (ms ago: event status reason flags):\n `
  mov ebx,[btrn]
  sub ebx,BTR_N
  jns .l
  xor ebx,ebx
.l:
  cmp ebx,[btrn]
  jae .r
  mov eax,ebx
  inc ebx
  xor edx,edx
  mov ecx,BTR_N
  div ecx
  shl edx,4
  lea r12,[btr]
  add r12,rdx
  print ` `
  rdtsc
  shl rdx,32
  or rax,rdx
  sub rax,[r12]
  call bcm_ms
  call putdec
  print `: `
  movzx eax,word [r12+8]
  call putdec
  print ` `
  movzx eax,word [r12+10]
  call putdec
  print ` `
  movzx eax,word [r12+12]
  call putdec
  print ` `
  movzx eax,word [r12+14]
  call putdec
  print `;`
  jmp .l
.r:
  print `\n`
  pop r12
  pop rbx
  ret

bcm_air:                        ; how well it hears the access point, and what makes it give up. Only asks
  xor eax,eax                   ; the question is as long as its answer: a number and an address
  mov [bans],rax
  mov [bans+8],eax
  mov ecx,127
  lea rsi,[bans]
  mov edx,12
  call bcm_iocset
  jc .r
  test eax,eax
  jnz .r
  print `  signal -`
  mov eax,[bans]
  neg eax
  call putdec
  print ` dBm`
  lea rsi,[s_bcnt]
  call .var
  lea rsi,[s_roam]
  call .var
  print `\n`
.r: ret
.var:
  push rsi
  print `, `
  mov rsi,[rsp]
  call puts
  print ` `
  pop rsi
  mov ecx,262
  call bcm_ioctl
  jc .vr
  mov eax,[bans]
  call putdec
.vr: ret

bcm_event:                      ; rsi = an event from the firmware: shown, and noted
  push rbx
  push r12
  push r13
  mov eax,[rsi+28]
  bswap eax
  mov ebx,eax                   ; which
  mov eax,[rsi+32]
  bswap eax
  mov r12d,eax                  ; how it went
  mov eax,[rsi+36]
  bswap eax
  mov r13d,eax                  ; why
  movzx eax,word [rsi+26]
  xchg al,ah
  call bcm_note
  cmp ebx,69                    ; what a scan found
  je .scan
  test ebx,ebx                  ; the answer to our join
  jnz .lk
  mov byte [bjdone],1
  test r12d,r12d
  jz .show
  mov byte [bjfail],1
  jmp .show
.lk:
  cmp ebx,5                     ; put off the network
  je .lost
  cmp ebx,6
  je .lost
  cmp ebx,11
  je .lost
  cmp ebx,12
  je .lost
  cmp ebx,16
  jne .k
  test al,1
  jnz .k
.lost:
  mov byte [blost],1
  mov [blostev],ebx             ; for the log: what it was, and why
  mov [blostwy],r13d
  mov ecx,[bpolgap]
  mov [blostgap],ecx
.k:
  cmp ebx,16                    ; the link
  jne .p
  and eax,1
  mov [blink],al
  jmp .show
.p:
  cmp ebx,46                    ; the WPA2 handshake; 6 = keys agreed
  jne .show
  cmp r12d,6
  jne .show
  mov byte [bkeyed],1
.show:
  inc dword [bevp]
  cmp dword [bevp],60
  ja .q
  print `    [`
  mov eax,[bjms]
  call putdec
  print ` ms] `
  lea rsi,[bcm_evnames]
.n:
  lodsb
  cmp al,0xFF
  je .num
  cmp al,bl
  je .name
.sk:
  lodsb
  test al,al
  jnz .sk
  jmp .n
.num:
  print `event `
  mov eax,ebx
  call putdec
  jmp .st
.name:
  call puts
  cmp ebx,16
  jne .st
  cmp byte [blink],0
  je .dn
  print ` up`
  jmp .st
.dn:
  print ` down`
.st:
  print `: status `
  mov eax,r12d
  call putdec
  print `, reason `
  mov eax,r13d
  call putdec
  print `\n`
  jmp .q
.scan:
  call nq_scanev
.q:
  pop r13
  pop r12
  pop rbx
  ret

bcm_evnames:                    ; the events we ask for, by number
  db 0,'answer to our join',0
  db 1,'join',0
  db 3,'authentication',0
  db 5,'deauthenticated',0
  db 6,'deauthenticated by the network',0
  db 7,'association',0
  db 9,'reassociation',0
  db 11,'disassociated',0
  db 12,'disassociated by the network',0
  db 16,'link',0
  db 23,'a network left out',0
  db 46,'WPA2 keys',0
  db 0xFF

bcm_evmask:                     ; every event, while we learn what the chip says
  times 16 db 0xFF

bcm_blob:                       ; rsi = a file of rules, rdi = the variable that takes it, rdx = the
  push rbx                      ; one that says how that went: sent to the firmware in pieces
  push r12
  push r13
  push r14
  push r15
  mov r15,rdi
  push rdx
  mov rdi,[bfw]                 ; the firmware is in the chip now: its buffer is free
  mov ecx,0x100000
  call fread
  pop rdx
  jc .nofile
  mov r14,rax                   ; still to send
  mov r13,[bfw]
  push rdx
  print `  `
  mov rsi,r15
  call puts
  print `: `
  mov rax,r14
  call putdec
  print ` bytes, `
  call flush
  mov r12d,0x1002               ; downloader version 1, first piece
.l:
  mov ebx,1400
  cmp r14,rbx
  ja .piece
  mov ebx,r14d
  or r12d,4                     ; last piece
.piece:
  lea rdi,[bstage]
  mov [rdi],r12w
  mov word [rdi+2],2            ; rules for the radio
  mov [rdi+4],ebx
  mov dword [rdi+8],0
  add rdi,12
  mov rsi,r13
  mov ecx,ebx
  cld
  rep movsb
  mov rsi,r15
  lea rdx,[bstage]
  lea r8d,[rbx+12]
  call bcm_setvar
  jc .noans
  test eax,eax
  jnz .bad
  add r13,rbx
  sub r14,rbx
  and r12d,~2
  test r14,r14
  jnz .l
  pop rdx
  print `taken\n`
  jmp .r
.bad:
  pop rsi
  print `refused; it says `
  mov ecx,262
  call bcm_ioctl
  jc .noans2
  mov eax,[bans]
  call putdec
  print `\n`
  jmp .r
.noans:
  pop rdx
.noans2:
  print `no answer in 2 s\n`
  jmp .r
.nofile:
  print `  `
  mov rsi,r15
  call puts
  print `: its file is not on the stick\n`
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

bcm_set:                        ; rsi = name, eax = value: set; CF and a word if it was refused
  push rsi
  call bcm_setint
  pop rsi
  jc .no
  test eax,eax
  jz .r
.no:
  push rsi
  print `[`
  pop rsi
  call puts
  print ` not taken] `
  stc
.r: ret

bcm_cmd:                        ; ecx = command, eax = number: as bcm_set
  push rcx
  call bcm_iocint
  pop rcx
  jc .no
  test eax,eax
  jz .r
.no:
  push rcx
  print `[command `
  pop rax
  call putdec
  print ` not taken] `
  stc
.r: ret

bcm_join:                       ; rules for the radio, then join the network in \fumeos\wifi
  push rbx
  push r12
  lea rsi,[p_bclm]
  lea rdi,[s_clm]
  lea rdx,[s_clms]
  call bcm_blob
  lea rsi,[p_btxc]
  lea rdi,[s_txc]
  lea rdx,[s_txcs]
  call bcm_blob
  call wj_load
  jc .nonet
  lea rsi,[wjpass]              ; its length
  xor ebx,ebx
.pl:
  cmp byte [rsi+rbx],0
  je .pd
  inc ebx
  jmp .pl
.pd:
  print `  joining "`
  lea rsi,[wjname]
  call puts
  print `": `
  call flush
  mov byte [bjdone],0
  mov byte [bjfail],0
  mov byte [blink],0
  mov byte [bjlink],0
  mov byte [bkeyed],0
  mov dword [bjms],0
  mov dword [bevp],0
  lea rsi,[s_evm]               ; the events we want to hear
  lea rdx,[bcm_evmask]
  mov r8d,16
  call bcm_setvar
  mov ecx,20                    ; a station, not an access point
  mov eax,1
  call bcm_cmd
  mov ecx,2                     ; radio up
  mov eax,1
  call bcm_cmd
  jc .fail
  lea rsi,[s_auth]              ; open system authentication; WPA2 does the rest
  xor eax,eax
  call bcm_set
  test ebx,ebx
  jz .open
  lea rsi,[s_wsec]              ; AES
  mov eax,4
  call bcm_set
  jc .fail
  lea rsi,[s_wpaa]              ; WPA2 with a password
  mov eax,0x80
  call bcm_set
  jc .fail
  lea rsi,[s_sup]               ; the firmware does the handshake itself
  mov eax,1
  call bcm_set
  jc .fail
  lea rdi,[bstage]              ; the password, for the firmware only
  push rdi
  mov ecx,132
  xor eax,eax
  cld
  rep stosb
  pop rdi
  mov [rdi],bx
  mov word [rdi+2],1            ; a passphrase, not a key
  lea rsi,[wjpass]
  add rdi,4
  mov ecx,ebx
  rep movsb
  mov ecx,268
  lea rsi,[bstage]
  mov edx,132
  call bcm_iocset
  pushf
  push rax
  call bcm_wipe
  pop rax
  popf
  jc .fail
  test eax,eax
  jnz .fail
  jmp .ssid
.open:
  lea rsi,[s_wsec]
  xor eax,eax
  call bcm_set
  lea rsi,[s_wpaa]
  xor eax,eax
  call bcm_set
  lea rsi,[s_sup]
  xor eax,eax
  call bcm_set
.ssid:
  print `\n  as the chip has them: sup_wpa `
  lea rsi,[s_sup]
  call bcm_getx
  print `, wpa_auth `
  lea rsi,[s_wpaa]
  call bcm_getx
  print `, wsec `
  lea rsi,[s_wsec]
  call bcm_getx
  print `, auth `
  lea rsi,[s_auth]
  call bcm_getx
  print `\n  `
  lea rdi,[bstage]              ; the network's name
  push rdi
  mov ecx,36
  xor eax,eax
  rep stosb
  pop rdi
  mov rcx,[wjn]
  mov [rdi],ecx
  add rdi,4
  lea rsi,[wjname]
  rep movsb
  mov ecx,26
  lea rsi,[bstage]
  mov edx,36
  call bcm_iocset
  jc .fail
  test eax,eax
  jnz .fail
  print `asked\n`
  mov byte [bjtried],1          ; from here on it is the network that says no, not the chip
  call bcm_now
  mov [bjt0],rax
  mov r12d,20000                ; up to 20 s for it to happen
.w:
  call bcm_poll
  cmp byte [bjfail],0
  jne .nogo
  cmp byte [bkeyed],0
  jne .on
  test ebx,ebx
  jnz .wn
  cmp byte [blink],0
  jne .on
.wn:
  cmp byte [blink],0            ; let in, but no keys within 6 s: the password is wrong
  je .wl
  cmp byte [bjlink],0
  jne .wl
  mov byte [bjlink],1
  cmp r12d,6000
  jbe .wl
  mov r12d,6000
.wl:
  call ui_tick
  mov ecx,1000
  call bcm_us
  call bcm_now                  ; by the clock: the picture takes its time too
  sub rax,[bjt0]
  sub eax,[bjms]
  jz .w
  add [bjms],eax
  sub r12d,eax
  jg .w
  print `  not on the network after 20 s\n`
  jmp .r
.on:
  mov eax,[bjms]
  push rax
  print `  on the network after `
  pop rax
  call putdec
  print ` ms: our own driver has joined it\n`
  mov byte [bjoined],1
  mov dword [bevp],1000         ; from here on, events quietly
  jmp .r
.nogo:
  print `  the chip could not join it\n`
  jmp .r
.fail:
  print `\n  stopped: the chip did not take its settings\n`
  jmp .r
.nonet:
  print `  no usable \\fumeos\\wifi: nothing to join\n`
.r:
  print `  frames from the network: `
  mov eax,[brxn]
  call putdec
  print `, of them WPA2 handshake: `
  mov eax,[beapol]
  call putdec
  print `\n`
  pop r12
  pop rbx
  ret

bcm_now:                        ; -> rax = milliseconds, by the processor's clock
  mov rax,[tschz]
  xor edx,edx
  mov ecx,1000
  div rcx
  mov rcx,rax
  rdtsc
  shl rdx,32
  or rax,rdx
  xor edx,edx
  div rcx
  ret

bcm_getx:                       ; rsi = variable name: its value shown in hex, or ?
  mov ecx,262
  call bcm_ioctl
  jc .q
  test eax,eax
  jnz .q
  mov eax,[bans]
  jmp puthex32
.q:
  print `?`
  ret

bcm_wipe:                       ; no copy of the password left in what we and the chip share
  push rcx
  push rdi
  lea rdi,[bstage]
  mov ecx,1424
  xor eax,eax
  cld
  rep stosb
  lea rdi,[bans]
  mov ecx,1024
  rep stosb
  call bcm_iocbuf
  mov rdi,[bdma]
  add rdi,DM_RESP
  mov ecx,BCM_NBUF*8192
  xor eax,eax
  rep stosb
  pop rdi
  pop rcx
  ret

bcm_noring: ret

bcm_txc:                        ; the chip's reports of frames sent: counted, their ring emptied
  cmp qword [bdma],0
  je bcm_noring
  push rbx
.l:
  mov rax,[bdma]
  add rax,[bid2hw]
  mov ebx,[rax+4]
  cmp ebx,256
  jae .r
  mov eax,[btcr]
  cmp eax,ebx
  je .r
  lea ecx,[rax+rax*2]
  shl ecx,3                     ; 24 bytes an item
  mov rdx,[bdma]
  add rdx,DM_TC
  add rdx,rcx
  add rdx,[brxoff]
  cmp byte [rdx],0x10
  jne .n
  inc dword [btxdone]
  movzx ecx,word [rdx+8]        ; how it went
  or cx,[rdx+14]
  jz .n
  inc dword [btxbad]
  mov [btxst],ecx
.n:
  inc eax
  movzx eax,al
  mov [btcr],eax
  mov rdx,[bdma]
  add rdx,[bid2hr]
  mov [rdx+4],eax
  jmp .l
.r:
  pop rbx
  ret

bcm_tx:                         ; rcx = length of the frame at [txcur]: onto a ring for sending
  cmp qword [bdma],0
  je bcm_noring
  push rbx
  push r12
  push r13
  push r14
  mov r12,[txcur]
  mov r13,rcx
  cmp r13,OWN_BUF-2
  jbe .room
  mov r13d,OWN_BUF-2
.room:
  mov ebx,500                   ; up to 50 ms for the chip to finish with older frames
.rw:
  call bcm_txc
  mov eax,[btxpost]
  sub eax,[btxdone]
  cmp eax,15
  jb .go
  mov ecx,100
  call bcm_us
  dec ebx
  jnz .rw
  mov eax,[btxdone]             ; it has lost count: start again
  mov [btxpost],eax
.go:
  mov rax,r12
  mov dl,'>'
  call bcm_dhshow
  mov eax,[btxi]                ; a copy the chip may read while we go on
  inc eax
  and eax,15
  mov [btxi],eax
  mov r14d,eax
  shl eax,11
  mov rdi,[bdma]
  add rdi,DM_TX+2               ; 2 in: what follows its Ethernet header starts on 16 bytes
  add rdi,rax
  mov rsi,r12
  mov rcx,r13
  cld
  rep movsb
  lea r8,[bfr0w]                ; broadcasts on one ring, the rest on the other
  mov r9d,DM_FR0
  mov r10d,8
  cmp byte [btxmode],0          ; unless everything goes on the second
  jne .one
  test byte [r12],1
  jnz .ring
.one:
  lea r8,[bfr1w]
  mov r9d,DM_FR1
  mov r10d,12
.ring:
  mov eax,[r8]
  imul eax,eax,48
  mov rdi,[bdma]
  add rdi,r9
  add rdi,rax
  push rdi
  mov ecx,48
  xor eax,eax
  rep stosb
  pop rdi
  mov byte [rdi],0xF
  lea eax,[r14+1]
  mov [rdi+4],eax
  mov rax,[r12]                 ; its Ethernet header goes in the message
  mov [rdi+8],rax
  mov eax,[r12+8]
  mov [rdi+16],eax
  mov ax,[r12+12]
  mov [rdi+20],ax
  mov byte [rdi+22],1           ; an 802.3 frame
  mov byte [rdi+23],1           ; in one piece
  mov eax,r14d
  shl eax,11
  add eax,DM_TX+16
  call bcm_dev
  mov [rdi+32],eax
  shr rax,32
  mov [rdi+36],eax
  lea eax,[r13-14]
  mov [rdi+42],ax
  mov eax,[r8]
  inc eax
  movzx eax,al
  mov [r8],eax
  mov rdx,[bdma]
  add rdx,[bih2dw]
  mov [rdx+r10],eax             ; that ring's write position
  mfence
  inc dword [btxpost]
  mov esi,[bpcb]
  add esi,0x140
  mov edx,1
  call bcm_wr
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

bcm_flowmk:                     ; rsi = the address frames on it go to, r9d = which (0, 1), r10d = its
  push rbx                      ; place in the block. CF if the chip did not make it
  push rsi
  mov rdi,[bdma]
  add rdi,r10
  mov ecx,256*48
  xor eax,eax
  cld
  rep stosb
  pop rsi
  call bcm_slot
  mov byte [rdi],3
  mov eax,[rsi]
  mov [rdi+8],eax
  mov ax,[rsi+4]
  mov [rdi+12],ax
  mov eax,[bmac]
  mov [rdi+14],eax
  mov ax,[bmac+4]
  mov [rdi+18],ax
  lea eax,[r9+2]
  mov [rdi+22],ax
  mov word [rdi+28],256
  mov word [rdi+30],48
  mov eax,r10d
  call bcm_dev
  mov [rdi+32],eax
  shr rax,32
  mov [rdi+36],eax
  mov byte [bflow],0
  call bcm_post
  mov ebx,2000
.w:
  call bcm_poll
  cmp byte [bflow],0
  jne .got
  mov ecx,1000
  call bcm_us
  dec ebx
  jnz .w
  print `no answer `
  stc
  jmp .r
.got:
  cmp byte [bflow],1
  je .r
  print `refused, `
  mov eax,[bflst]
  call putdec
  print ` `
  stc
.r:
  pop rbx
  ret

bcm_data:                       ; joined: rings for sending, then our TCP/IP over them
  push rbx
  print `  the access point: `
  call flush
  mov ecx,23                    ; where we are joined
  lea rsi,[s_none]
  call bcm_ioctl
  jc .noap
  mov eax,[bans]
  mov [bbssid],eax
  mov ax,[bans+4]
  mov [bbssid+4],ax
  lea rsi,[bbssid]
  mov ecx,6
  call putmac
  print `\n  rings for sending: `
  call flush
  mov dword [bfr0w],0
  mov dword [bfr1w],0
  mov dword [btxi],0
  mov dword [btxpost],0
  mov dword [btxdone],0
  mov dword [btcr],0
  mov dword [btxbad],0
  mov dword [btxst],0
  mov dword [brxdump],0
  mov dword [barpq],0
  lea rsi,[bcast]
  xor r9d,r9d
  mov r10d,DM_FR0
  call bcm_flowmk
  jc .noring
  lea rsi,[bbssid]
  mov r9d,1
  mov r10d,DM_FR1
  call bcm_flowmk
  jc .noring
  print `made\n`
  mov ecx,86                    ; no power saving: it hears every frame, not only at beacons
  xor eax,eax
  call bcm_cmd
  call bcm_air
  mov dword [bgapmx],0
  mov rax,[nquiet]              ; no keyboard while Apple's driver is paused
  push rax
  mov byte [nquiet],1
  mov eax,[mysta]               ; the address it had a moment ago, and its router
  mov [bsta],eax
  mov eax,[mygw]
  mov [bgw],eax
  mov eax,[nhmac]
  mov [bgwmac],eax
  mov ax,[nhmac+4]
  mov [bgwmac+4],ax
  call own_bcm_open
  mov dword [barplen],42
  mov byte [btxmode],1
  cmp byte [bauto],0            ; not a test: straight on
  jne .dh
  mov byte [btxmode],0
  cmp dword [bgw],0
  je .dh
  cmp dword [bsta],0
  je .dh
  print `  the router `
  lea rsi,[bgw]
  call putip
  print ` asked for its card: by broadcast `
  lea rsi,[bcast]
  call bcm_arpt
  mov ebx,eax
  print `, broadcast on the second ring `
  mov byte [btxmode],1
  lea rsi,[bcast]
  call bcm_arpt
  shl eax,1
  or ebx,eax
  print `, to `
  lea rsi,[bgwmac]
  mov ecx,6
  call putmac
  print ` `
  lea rsi,[bgwmac]
  call bcm_arpt
  shl eax,2
  or ebx,eax
  print `\n  the same, to it, 342 bytes long: `
  mov dword [barplen],342
  lea rsi,[bgwmac]
  call bcm_arpt
  print `; 1000 bytes: `
  mov dword [barplen],1000
  lea rsi,[bgwmac]
  call bcm_arpt
  mov dword [barplen],42
  print `\n`
  mov byte [btxmode],1          ; everything on the ring to the access point, as Linux does,
  test ebx,6                    ; unless only the broadcast ring worked
  jnz .dh
  test ebx,1
  jz .dh
  mov byte [btxmode],0
.dh:
  print `  sending everything on `
  cmp byte [btxmode],0
  jne .d1
  print `the broadcast ring\n`
  jmp .d2
.d1:
  print `the access point's ring\n`
.d2:
  mov ecx,30                    ; its DHCP server can take 12 s to offer
  call own_dhcp
  jc .nodh
  print `\r  our address: `
  lea rsi,[mysta]
  call putip
  print `, the router `
  lea rsi,[mygw]
  call putip
  print `                    \n  the router's card: `
  call flush
  mov eax,[mygw]
  call own_resolve
  jc .noarp
  lea rsi,[nhmac]
  mov ecx,6
  call putmac
  cmp byte [bauto],0
  jne .dok
  print `\n  a connection to 1.1.1.1, port 443: `
  call flush
  mov eax,0x01010101
  mov ecx,443
  call own_tcp_open
  jc .notcp
  call own_tcp_close
  print `made and closed`
.dok:
  print `\n`
  mov byte [bdataok],1
  jmp .q
.notcp:
  print `failed\n`
  jmp .q
.noarp:
  print `no answer\n`
  jmp .q
.nodh:
  print `\n  no address from DHCP over our own driver\n`
.q:
  pop rax
  mov [nquiet],rax
  print `  frames: sent `
  mov eax,[btxpost]
  call putdec
  print ` (the chip reports `
  mov eax,[btxdone]
  call putdec
  print ` done, `
  mov eax,[btxbad]
  call putdec
  print ` of them not well: last `
  mov eax,[btxst]
  call puthex32
  print `), received `
  mov eax,[brxn]
  call putdec
  print `\n`
  jmp .r
.noring:
  print `not made\n`
  jmp .r
.noap:
  print `no answer\n`
.r:
  pop rbx
  ret

bcm_dhshow:                     ; rax = an Ethernet frame, dl = its way: if DHCP, said in a line
  cmp word [rax+12],0x0008      ; IPv4
  jne .r
  cmp byte [rax+14],0x45
  jne .r
  cmp byte [rax+23],17          ; UDP
  jne .r
  movzx ecx,word [rax+36]       ; to port 67 or 68
  cmp ecx,0x4300
  je .y
  cmp ecx,0x4400
  jne .r
.y:
  cmp dl,'<'
  jne .ours
  mov ecx,[rax+46]              ; received: other machines' DHCP goes by here too, all day long
  cmp ecx,[dhxid]
  jne .r
.ours:
  push rbx
  push r12
  mov r12,rax
  movzx ebx,dl
  print `    [DHCP `
  mov eax,ebx
  call outc
  print ` type `
  movzx eax,byte [r12+284]      ; option 53 comes first: 35 01 type
  call putdec
  print `, id `
  mov eax,[r12+46]
  call puthex32
  print ` (ours `
  mov eax,[dhxid]
  call puthex32
  print `), to `
  lea rsi,[r12]
  mov ecx,6
  call putmac
  print `, offers `
  lea rsi,[r12+58]
  call putip
  print `]\n`
  pop r12
  pop rbx
.r: ret

bcm_arpt:                       ; as bcm_arpq, for a second, and says so
  mov dword [barpw],1000
  call bcm_arpq
  test eax,eax
  jz .no
  print `answered`
  mov eax,1
  ret
.no:
  print `no`
  xor eax,eax
  ret

bcm_arpq:                       ; rsi = where to: an ARP request for [bgw] from [bsta]. eax = 1 if
  push rbx                      ; answered within [barpw] ms, else 0
  push rsi
  mov byte [barpr],0
  call tx_get
  pop rsi
  mov ax,0x0608
  call eth_hdr
  mov dword [rdi],0x00080100
  mov dword [rdi+4],0x01000406  ; a request
  mov eax,[omac]
  mov [rdi+8],eax
  mov ax,[omac+4]
  mov [rdi+12],ax
  mov eax,[bsta]
  mov [rdi+14],eax
  mov eax,[bgw]
  mov [rdi+24],eax
  mov ecx,[barplen]             ; padded, to see whether size matters
  cmp ecx,42
  jae .pad
  mov ecx,42
.pad:
  push rcx
  push rdi
  add rdi,28
  sub ecx,42
  xor eax,eax
  rep stosb
  pop rdi
  pop rcx
  call tx_send
  call own_ms
  mov ebx,[barpw]
  add rbx,rax
.w:
  cmp byte [barpr],0
  jne .yes
  call own_step
  call own_ms
  cmp rax,rbx
  jb .w
  xor eax,eax
  jmp .r
.yes:
  mov eax,1
.r:
  pop rbx
  ret

s_none: db 0
s_clm: db 'clmload',0
s_clms: db 'clmload_status',0
s_txc: db 'txcapload',0
s_txcs: db 'txcapload_status',0
s_evm: db 'event_msgs',0
s_auth: db 'auth',0
s_wsec: db 'wsec',0
s_wpaa: db 'wpa_auth',0
s_sup: db 'sup_wpa',0
p_bclm: db '\drivers\broadcom\C-4364__s-B3\bali.clmb',0
p_btxc: db '\drivers\broadcom\C-4364__s-B3\bali.txcb',0
s_ver: db 'ver',0
s_mac: db 'cur_etheraddr',0
s_bcnt: db 'bcn_timeout',0
s_roam: db 'roam_off',0

p_bfw: db '\drivers\broadcom\C-4364__s-B3\borneo.trx',0
p_bnv: db '\drivers\broadcom\C-4364__s-B3\P-bali_M-HRPN_V-m__m-7.9.txt',0
%endif
