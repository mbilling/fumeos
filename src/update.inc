; ---- new versions of fumeos, tried once before they are trusted ----
; A new version waits in \fumeos\next.efi: put there by the install service (a program, so the
; model can change fumeos), by /revert, or by hand from another computer. The version that boots
; is always one that has worked. At start it sees the waiting one, writes \fumeos\trial and runs
; it. The new version clears that mark only when it reaches the model, and makes itself the one
; that boots, keeping the old one as \fumeos\prev.efi. If it crashes or hangs instead, the next
; start (by the watchdog, or by hand) finds the mark still there and moves it aside to
; \fumeos\failed.efi.
%ifdef ARM
  %ifndef TRIALWD
    %define TRIALWD 600         ; seconds a version on trial has to reach the model
  %endif
%endif
UPD_ROOM equ 0x400000

upd_boot:                       ; at start, before anything else is set up
  call dev_init
  bs HandleProtocol,[IMG],@g_loaded,@uli
  test rax,rax
  jnz .plain
  mov rax,[uli]
  cmp dword [rax+48],8          ; LoadOptions: our mark, from the version that started us?
  jne .plain
  mov rcx,[rax+56]
  test rcx,rcx
  jz .plain
  mov rcx,[rcx]
  lea rdx,[trymark]
  cmp rcx,[rdx]
  jne .plain
  mov byte [ontrial],1          ; the watchdog stays as the version before us set it
  ret
.plain:
  bs SetWatchdogTimer,0,0,0,0
  call upd_buf
  jc .r
  lea rsi,[p_trial]
  mov rdi,[ubuf]
  mov ecx,16
  call fread
  jnc .failed                   ; a version was on trial and never reached the model
.try:
  lea rsi,[p_next]
  mov rdi,[ubuf]
  mov ecx,UPD_ROOM
  call fread
  jc .done                      ; nothing waiting
  mov [ulen],rax
  mov rdi,[ubuf]
  call upd_check
  jc .bad
  lea rsi,[p_trial]
  lea rdi,[trymark]
  mov ecx,8
  call fwrite
  jc .done                      ; the stick will not take the mark: do not risk it
  print `\n[trying the new version of fumeos]\n`
  bs LoadImage,0,[IMG],0,[ubuf],[ulen],@uchild
  test rax,rax
  jnz .bad
  bs HandleProtocol,[uchild],@g_loaded,@uli2
  test rax,rax
  jnz .bad
  mov rax,[uli]                 ; it reads its files from our stick, and knows it is on trial
  mov rcx,[rax+24]
  mov rdx,[uli2]
  mov [rdx+24],rcx
  mov dword [rdx+48],8
  lea rcx,[trymark]
  mov [rdx+56],rcx
  call upd_free
  call log_sync
%ifdef TRIALWD
  bs SetWatchdogTimer,TRIALWD,0x10000,0,0
%else
  cmp byte [devon],0            ; nobody may be there to switch it off and on
  je .nowd
  bs SetWatchdogTimer,DEVWD,0x10000,0,0
.nowd:
%endif
  bs StartImage,[uchild],0,0
  rt ResetSystem,0,0,0,0        ; it gave up: start again, and the mark sends it aside
.failed:
  lea rsi,[p_netx]              ; it had no network: not its fault, so it gets two more tries
  lea rdi,[ucnt]
  mov ecx,8
  call fread
  jc .gone
  cmp byte [ucnt],2
  jae .gone
  inc byte [ucnt]
  lea rsi,[p_netx]
  lea rdi,[ucnt]
  mov ecx,1
  call fwrite
  jc .gone
  print `\n[the new version of fumeos had no network on its try; trying it again]\n`
  jmp .try
.gone:
  lea rsi,[p_netx]
  call fdelete
  lea rsi,[p_next]
  mov rdi,[ubuf]
  mov ecx,UPD_ROOM
  call fread
  jc .clear                     ; it had finished taking over when the power went
  mov [ulen],rax
  print `\n[the new version of fumeos did not reach the model; this one stays.\n It is kept as \\fumeos\\failed.efi]\n`
.aside:
  lea rsi,[p_fail]
  mov rdi,[ubuf]
  mov rcx,[ulen]
  call fwrite
  lea rsi,[p_next]
  call fdelete
.clear:
  lea rsi,[p_trial]
  call fdelete
  jmp .done
.bad:
  print `\n[the waiting version of fumeos is not a program this machine can start;\n kept as \\fumeos\\failed.efi]\n`
  jmp .aside
.done:
  call upd_free
.r: ret

upd_commit:                     ; we reached the model: on trial, this version now boots
  cmp byte [ontrial],0
  je .r
  mov byte [ontrial],0
  bs SetWatchdogTimer,0,0,0,0
  call upd_buf
  jc .r
  lea rsi,[p_boot]              ; the one before, for /revert
  mov rdi,[ubuf]
  mov ecx,UPD_ROOM
  call fread
  jc .self
  lea rsi,[p_prev]
  mov rdi,[ubuf]
  mov rcx,rax
  call fwrite
.self:
  lea rsi,[p_next]
  mov rdi,[ubuf]
  mov ecx,UPD_ROOM
  call fread
  jc .gone
  lea rsi,[p_boot]
  mov rdi,[ubuf]
  mov rcx,rax
  call fwrite
  jc .werr
  lea rsi,[p_next]
  call fdelete
  lea rsi,[p_trial]
  call fdelete
  lea rsi,[p_netx]
  call fdelete
  print `\n[this new version of fumeos works and now starts the machine. /revert goes back]\n`
  jmp .done
.werr:
  print `\n[this new version works, but could not be written as the one that starts the machine]\n`
.gone:
  lea rsi,[p_trial]
  call fdelete
.done:
  call upd_free
.r: ret

upd_stage:                      ; rdi = image, rcx = length: wait in \fumeos\next.efi. CF if refused
  push rbx
  push r12
  mov rbx,rdi
  mov r12,rcx
  mov rax,rcx
  call upd_check
  jc .r
  lea rsi,[p_upd]
  call mkdir
  lea rsi,[p_trial]             ; a fresh try, whatever happened to an earlier one
  call fdelete
  lea rsi,[p_netx]
  call fdelete
  lea rsi,[p_next]
  mov rdi,rbx
  mov rcx,r12
  call fwrite
.r:
  pop r12
  pop rbx
  ret

upd_check:                      ; rdi = image, rax = length: a PE program for this machine? CF if not
  cmp rax,0x1000
  jb .no
  cmp word [rdi],'MZ'
  jne .no
  mov ecx,[rdi+0x3C]
  lea rdx,[rcx+8]
  cmp rdx,rax
  ja .no
  cmp dword [rdi+rcx],'PE'
  jne .no
%ifdef ARM
  cmp word [rdi+rcx+4],0xAA64
%else
  cmp word [rdi+rcx+4],0x8664
%endif
  jne .no
  clc
  ret
.no:
  stc
  ret

upd_now:                        ; a new version waits: start it now, from this one, so the Wi-Fi the
  call upd_buf                  ; firmware joined stays joined (a restart would lose it). Back if not
  jc .r
  lea rsi,[p_next]
  mov rdi,[ubuf]
  mov ecx,UPD_ROOM
  call fread
  jc .no
  mov [ulen],rax
  mov rdi,[ubuf]
  call upd_check
  jc .no
  lea rsi,[p_trial]
  lea rdi,[trymark]
  mov ecx,8
  call fwrite
  jc .no
  bs LoadImage,0,[IMG],0,[ubuf],[ulen],@uchild
  test rax,rax
  jnz .no
  bs HandleProtocol,[uchild],@g_loaded,@uli2
  test rax,rax
  jnz .no
  bs HandleProtocol,[IMG],@g_loaded,@uli
  mov rax,[uli]
  mov rcx,[rax+24]
  mov rdx,[uli2]
  mov [rdx+24],rcx
  mov dword [rdx+48],8
  lea rcx,[trymark]
  mov [rdx+56],rcx
  call upd_free
  call fc_shut                  ; the new version would not know of the keys, and so never wipe them
  print `[trying the new version of fumeos, without restarting]\n`
  call log_sync
  cmp qword [devev],0
  je .ev
  bs CloseEvent,[devev]
  mov qword [devev],0
.ev:
  call gt_off                   ; the console as the firmware had it, for the new version to take
%ifdef TRIALWD
  bs SetWatchdogTimer,TRIALWD,0x10000,0,0
%else
  bs SetWatchdogTimer,DEVWD,0x10000,0,0
%endif
  bs StartImage,[uchild],0,0
  rt ResetSystem,0,0,0,0
.no:
  call upd_free
.r: ret

upd_nettrouble:                 ; on trial, no address from DHCP: say so for the next start
  cmp byte [ontrial],0
  je .r
  lea rsi,[p_netx]
  lea rdi,[ucnt]
  mov ecx,8
  call fread
  jnc .r                        ; an earlier try said so already, with its count
  mov qword [ucnt],0
  lea rsi,[p_netx]
  lea rdi,[ucnt]
  mov ecx,1
  call fwrite
.r: ret

cmd_revert:                     ; /revert: the version before waits to be tried
  call upd_buf
  jc .r
  lea rsi,[p_prev]
  mov rdi,[ubuf]
  mov ecx,UPD_ROOM
  call fread
  jc .none
  mov rdi,[ubuf]
  mov rcx,rax
  call upd_stage
  jc .none
  print `the version before will be tried at the next start: /reboot\n`
  jmp upd_free
.none:
  print `no earlier version is kept\n`
  jmp upd_free
.r: ret

upd_buf:                        ; [ubuf] = room for a whole image. CF if none
  bs AllocatePool,2,UPD_ROOM,@ubuf
  test rax,rax
  jz .r
  mov qword [ubuf],0
  stc
.r: ret
upd_free:
  cmp qword [ubuf],0
  je .r
  bs FreePool,[ubuf]
  mov qword [ubuf],0
.r: ret

align 8
trymark: db 'FUMETRY',0
p_upd:   db '\fumeos',0
p_next:  db '\fumeos\next.efi',0
p_trial: db '\fumeos\trial',0
p_prev:  db '\fumeos\prev.efi',0
p_fail:  db '\fumeos\failed.efi',0
p_netx:  db '\fumeos\nonet',0
%ifdef ARM
p_boot:  db '\EFI\BOOT\BOOTAA64.EFI',0
%else
p_boot:  db '\EFI\BOOT\BOOTX64.EFI',0
%endif
