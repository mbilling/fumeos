; fumeos: a UEFI application that is nothing but a model client and a loader
; for the machine code the model writes.   nasm -f bin -> BOOTX64.EFI, no linker.
bits 64
default rel
%include "macros.inc"

%ifdef ARM                      ; the diagnostic squares are for PCs only
  %undef MARKS
  %undef FAKETR
%endif
%ifndef HOST
  %define HOST 'api.anthropic.com'
%endif
%ifndef OHOST                   ; for keys that do not start sk-ant-
  %define OHOST 'api.openai.com'
%endif
%ifndef PORT
  %define PORT 443
%endif

%ifndef ORIGIN
  %define ORIGIN 0              ; test/run.py assembles at two origins to prove the code has no
%endif                          ; absolute references: nasm would emit those without complaint
section .text start=0 vstart=ORIGIN
image:
image_size equ 0x1000+text_size+bss_size
; ---- PE32+ header, by hand. File offset == RVA throughout. ----
  dw 'MZ'
  times 0x3C-($-$$) db 0
  dd pe
pe:
  db 'PE',0,0
%ifdef ARM
  dw 0xAA64,2                   ; AArch64: code read-only, data apart (the firmware enforces it)
%else
  dw 0x8664,1                   ; x86-64, one section
%endif
  dd 0,0,0
  dw opt_end-opt, 0x0022        ; executable, large address aware
opt:
  dw 0x20B, 0
  dd text_size, 0, bss_size, start, 0x1000
  dq 0x400000                   ; image base (the code is position independent)
  dd 0x1000,0x1000              ; section / file alignment
  dw 0,0, 0,1, 0,0
  dd 0, 0x1000+text_size+bss_size, 0x1000, 0
  dw 10, 0                      ; EFI application
  dq 0x10000,0x1000,0x10000,0x1000
  dd 0, 6
  dq 0,0,0,0,0
  dd reloc, 12                  ; empty table: some loaders insist on one
opt_end:
%ifdef ARM
  db '.text',0,0,0
  dd text_size, 0x1000, text_size, 0x1000, 0,0,0
  dd 0x60000020                 ; code, r-x
  db '.bss',0,0,0,0
  dd bss_size, 0x1000+text_size, 0, 0, 0,0,0
  dd 0xC0000080                 ; uninitialised data, rw-
%else
  db '.fume',0,0,0
  dd text_size+bss_size, 0x1000, text_size, 0x1000, 0,0,0
  dd 0xE00000E0                 ; code+data+bss, rwx
%endif
  times 0x1000-($-$$) db 0

start:
%ifdef ARM
  armenter 0                    ; AAPCS in, our own stack for the translated code
%endif
  push rbx
  push rbp
  push rsi
  push rdi
  push r12
  push r13
  push r14
  push r15
  sub rsp,8
  mov [IMG],rcx
  mov [ST],rdx
  mov rax,[rdx+96]
  mov [BS],rax
  mov rax,[rdx+88]
  mov [RT],rax
  mov rax,[rdx+48]
  mov [CONIN],rax
  mov rax,[rdx+64]
  mov [CONOUT],rax
  call upd_boot                 ; a new version waiting, or this one on trial?
  bs LocateProtocol,@g_conctl,0,@ccp  ; Apple's firmware keeps the screen in graphics mode
  test rax,rax                        ; and drops text until asked to show it
  jz .cctext
  mov qword [ccp],0
  jmp .textok
.cctext:
  proto CCSetMode,[ccp],0             ; EfiConsoleControlScreenText
.textok:
%ifdef FAKETR                   ; tests: a task register in the firmware's table, as Macs have
  sgdt [ftg]
  lea rdi,[ftgdt]
  mov rsi,[ftg+2]
  movzx ecx,word [ftg]
  inc ecx
  push rcx
  rep movsb
  pop rcx
  add ecx,7
  and ecx,-8                    ; the new descriptor's selector
  lea rdx,[ftgdt]
  add rdx,rcx
  lea rax,[fttss]
  mov word [rdx],103
  mov [rdx+2],ax
  shr rax,16
  mov [rdx+4],al
  mov byte [rdx+5],0x89
  mov byte [rdx+6],0
  mov [rdx+7],ah
  shr rax,16
  mov [rdx+8],eax
  mov dword [rdx+12],0
  lea eax,[rcx+15]
  mov [ftg],ax
  lea rax,[ftgdt]
  mov [ftg+2],rax
  lgdt [ftg]
  or ecx,3                      ; with the requested-privilege bits set, as Apple's 0x5B
  ltr cx
  mov rax,cr4                   ; and rdtsc for ring 0 only, as Apple's firmware sets it
  bts rax,2
  mov cr4,rax
%endif
  mov rax,[lpos]                ; what was said before the screen is cleared
  mov [lpre],rax
%ifndef ARM
%ifndef NOGTERM
%ifndef NOSPLASH
  call sp_mode
%endif
  call gt_init                  ; our own console, drawn in pixels, where there is a framebuffer
%ifndef NOSPLASH
  call splash                   ; the opening picture; any key skips it
%endif
%endif
%endif
  proto ClearScreen,[CONOUT]
  proto SetAttribute,[CONOUT],0x0C   ; Fume in red
  print `Fume`
  proto SetAttribute,[CONOUT],0x0F   ; OS in white
  print `OS`
  proto SetAttribute,[CONOUT],7
  print `\n`
  call log_replay

  mov dword [REQ],0xFFFFFFFF    ; below 4 GiB if there is room: firmware code (Apple's) may
  mov dword [REQ+4],0           ; trip over stacks and buffers above it
  bs AllocatePages,1,2,BIG_SIZE/4096,@REQ
  test rax,rax
  jz .big4g
  bs AllocatePages,0,2,BIG_SIZE/4096,@REQ
  test rax,rax
  jnz nomem
.big4g:
  mov rax,[REQ]
  add rax,REQ_SIZE
  mov [ABUF],rax
  add rax,ABUF_SIZE
  mov [CBUF],rax
  add rax,CBUF_SIZE
  mov [RESP],rax
  add rax,RESP_SIZE
  mov [LINE],rax
  add rax,LINE_SIZE
  mov [XBUF],rax
  add rax,XBUF_SIZE
  mov [PBUF],rax
  add rax,PBUF_SIZE
%ifndef ARM
  mov [as_mem],rax
  add rax,ASM_SIZE
%endif
  mov [FSMEM],rax
  add rax,FS_SIZE
  mov [ptpool],rax
  add rax,PTP_SIZE
  mov [ptend],rax
  add rax,GUARD
  mov [pstk],rax
  add rax,PSTK_SIZE
  mov [pstktop],rax
  add rax,GUARD+IST_SIZE
  mov [isttop],rax
  add rax,IRQ_SIZE
  mov [irqtop],rax
  mov dword [ARENA],0xFFFFFFFF
  mov dword [ARENA+4],0
  bs AllocatePages,1,1,(ARENA_SIZE+M2)/4096,@ARENA  ; EfiLoaderCode: executable
  test rax,rax
  jz .arena4g
  bs AllocatePages,0,1,(ARENA_SIZE+M2)/4096,@ARENA
  test rax,rax
  jnz nomem
.arena4g:
  mov rax,[ARENA]
  add rax,M2-1
  and rax,-M2                   ; whole large pages
  mov [ARENA],rax
  add rax,ARENA_SIZE
  mov [aend],rax
  mov qword [rxwait],RXWAIT
  mov dword [pgid],0x4655
  call xinit
  call svc_init
  call parts_reset
  call hist_reset
%ifndef ARM
  call ui_wifi                  ; no Wi-Fi network yet: the panel asks for one
%endif
  call net_init
  jc fatal
%ifndef ARM
  call ui_joined
%endif
  mov ecx,1
  call dev_sync                 ; a computer building fumeos: send it the log, take its build
  call dev_timer
  call log_sync

  call key_load
%ifndef ARM
  mov qword [uimsg],0
%endif
.key:
  cmp qword [keylen],0
  jne .models
%ifndef ARM
  cmp byte [uion],0
  je .keyt
  call ui_key
  jmp .key
.keyt:
%endif
  print `\nPaste an Anthropic or OpenAI API key: `
  lea rdi,[apikey]
  mov ecx,255
  mov edx,1
  call readline
  mov [keylen],rax
  mov byte [keynew],1
  jmp .key
.models:
%ifndef ARM
  call ui_asking
%endif
  call choose_model
  cmp eax,1
  jb .chat
  jne .noans
%ifndef ARM
  uiset uimsg,'That key was not accepted, try again'
%endif
  jmp .key                      ; key rejected and cleared
.noans:
%ifndef ARM
  cmp byte [uion],0
  je .noanst
  call ui_retry
  jmp .models
.noanst:
%endif
  print `press Enter to retry `
  call log_sync
  lea rdi,[inbuf]
  mov ecx,16
  xor edx,edx
  call readline
  jmp .models
.chat:
%ifndef ARM
  call ui_leave                 ; everything is set: the terminal
%endif
  call upd_commit               ; on trial: it reached the model, so it stays
  print `\nSay what you want to do; I will build it.\n/apps  /run NAME  /drop NAME  /new  /model  /key  /off  /help\n`
  cmp byte [booted],0
  jne .prompt
  mov byte [booted],1
  call jrn_resume
  jc .prompt
  call chat_resume
.prompt:
  cmp byte [fromdev],0
  je .local
  bs SetWatchdogTimer,0,0,0,0   ; the line it sent is done
  mov byte [fromdev],0          ; until a line comes from the dev link's computer
.local:
%ifdef MARKS
  call dlog
%endif
  print `\n> `
  call log_sync
  mov byte [rlpoll],1
  lea rdi,[inbuf]
  mov ecx,IN_SIZE-8
  xor edx,edx
  call readline
  mov byte [rlpoll],0
  test rax,rax
  jz .prompt
  mov byte [devmiss],0
  mov cl,[fromdev]              ; from the dev link's computer: nobody may be here to switch the machine
  mov [devwatch],cl             ; off and on, so a hang or a lost network starts it again
  test cl,cl
  jz .typed
  push rax                      ; the line's length
  bs SetWatchdogTimer,LINEWD,0x10000,0,0
  pop rax
.typed:
  cmp byte [inbuf],'/'
  jne .say
  lea rdi,[inbuf]               ; a command. Spaces after it do not count
.trim:
  cmp byte [rdi+rax-1],' '
  jne .trimmed
  dec rax
  mov byte [rdi+rax],0
  jmp .trim
.trimmed:                       ; one we have, whole: a typing mistake must not start something else,
  lea rdi,[cmdlist]             ; nor go to the model
.cmd:
  cmp byte [rdi],0
  je .unknown
  lea rsi,[inbuf+1]
.cmdc:
  mov al,[rdi]
  inc rdi
  test al,al
  jz .cmde
  cmp al,[rsi]
  jne .cmds
  inc rsi
  jmp .cmdc
.cmde:
  cmp byte [rsi],0
  je .known
  cmp byte [rsi],' '
  je .known
  jmp .cmd
.cmds:
  mov al,[rdi]
  inc rdi
  test al,al
  jnz .cmds
  jmp .cmd
.known:
  mov eax,[inbuf+1]
  cmp eax,'help'
  je .help
  cmp eax,'mode'
  je .model
  cmp eax,'new'
  je .new
  cmp eax,'off'
  je .off
  cmp eax,'rebo'
  je .reboot
  cmp eax,'net'
  je .net
%ifndef ARM
  cmp eax,'netq'
  je .netq
%endif
  cmp eax,'net '
  je .netset
  cmp eax,'dev'
  je .dev
  cmp eax,'dev '
  je .dev
  cmp eax,'wifi'
  je .wifi
  cmp eax,'ipco'
  je .ipconfig
  cmp eax,'ping'
  je .ping
  cmp eax,'disk'
  je .disk
  cmp eax,'fume'
  je .fumefs
  cmp eax,'curl'
  je .curl
%ifndef ARM
  cmp eax,'allo'
  je .allowed
  cmp eax,'soun'
  je .sound
%endif
  cmp eax,'dump'
  je .dump
  cmp eax,'join'
  je .join
  cmp eax,'scan'
  je .scan
  cmp eax,'test'
  je .test
  cmp eax,'bcm'
  je .bcm
  cmp eax,'bcm '
  je .bcmup
%ifdef MARKS
  cmp eax,'prot'
  je .prot
%endif
  lea rsi,[inbuf+5]
  cmp eax,'run '
  je .run
  cmp eax,'run'
  je .apps
  inc rsi
  cmp eax,'drop'
  je .drop
  cmp eax,'keep'
  je .keep
  cmp eax,'reve'
  je .revert
  cmp eax,'apps'
  je .apps
  cmp eax,'key'
  jne .unknown
  call key_clear
  jmp .key
.model:
  cmp byte [inbuf+6],0
  je .models
  cmp dword [inbuf+6],' res'    ; /model reset
  jne .unknown
  cmp word [inbuf+10],'et'
  jne .unknown
  cmp byte [inbuf+12],0
  jne .unknown
  lea rsi,[p_model]
  call fdelete
  print `[no model remembered now: the next start asks, /reboot; until then this one goes on]\n`
  jmp .prompt
.help:
  lea rsi,[helptext]
  call puts
  jmp .prompt
.run:
  call cmd_run
  jmp .prompt
.drop:
  cmp byte [inbuf+5],' '        ; a bare /drop must not see an older line's leftovers
  jne .apps
  call cmd_drop
  jmp .prompt
.keep:
  cmp byte [inbuf+5],' '
  jne .apps
  call cmd_keep
  jmp .prompt
.apps:
  call cmd_apps
  jmp .prompt
.revert:
  call cmd_revert
  jmp .prompt
.new:
  call parts_reset
  call hist_reset
  print `new conversation\n`
  jmp .prompt
%ifdef MARKS
.prot:                          ; diagnostic build: run tests with or without the protected core
  xor byte [noprot],1
  print `[protected core for test runs: `
  cmp byte [noprot],0
  jne .protoff
  print `on]\n`
  jmp .prompt
.protoff:
  print `off]\n`
  jmp .prompt
%endif
.test:                          ; programs of three kinds, and does Wi-Fi survive each
  call cmd_test
  jmp .prompt
.scan:                          ; the access points the Wi-Fi card can hear
  call cmd_scan
  jmp .prompt
.join:                          ; the Wi-Fi network fumeos joins by itself
  call cmd_join
  jmp .prompt
.dump:                          ; a driver to the dev link's computer
  call cmd_dump
  jmp .prompt
.ipconfig:
  call cmd_ipconfig
  jmp .prompt
.ping:
  lea rsi,[inbuf+5]
  cmp byte [rsi],' '
  jne .pinged
  inc rsi
.pinged:
  call cmd_ping
  jmp .prompt
.disk:                          ; the stick: how fast, how honest
  lea rsi,[inbuf+5]
  call cmd_disk
  jmp .prompt
.fumefs:                        ; the encrypted area on it
  lea rsi,[inbuf+7]
  call cmd_fumefs
  jmp .prompt
.curl:
  lea rsi,[inbuf+5]
  cmp byte [rsi],' '
  jne .curled
  inc rsi
.curled:
  call cmd_curl
  jmp .prompt
%ifndef ARM
.netq:                          ; how good the Wi-Fi has been
  call cmd_netq
  jmp .prompt
.allowed:
  call cmd_allowed
  jmp .prompt
.sound:                         ; the firmware's sounds, and a look at the T2's channel
  lea rsi,[inbuf+6]
  cmp dword [rsi],' bee'
  je .chime
  cmp dword [rsi],' loo'
  je .chime
  call cmd_sound                ; our own driver: look, up, test, rec, off
  cmp byte [inbuf+6],0          ; and after the look, or for help, what else there is
  je .chime
  cmp word [inbuf+6],' ?'
  jne .prompt
.chime:
  lea rsi,[inbuf+6]
  call cmd_chime
  jmp .prompt
%endif
.wifi:                          ; what the firmware offers for the Wi-Fi card
  call cmd_wifi
  jmp .prompt
.dev:                           ; talk to the dev link's computer now
  call cmd_dev
  jmp .prompt
.bcm:                           ; the Wi-Fi chip, looked at directly
  call cmd_bcm
  jmp .prompt
.bcmup:                         ; /bcm up: our own start of it; then Wi-Fi again, Apple's way
  call cmd_bcmup
  jc .prompt
  jmp .net
.netset:                        ; /net own, /net firmware
  call cmd_netset
  jc .prompt
.net:                           ; the network went away: set it up again, with the full report
  call net_init
  mov dword [hostip],0
  jmp .prompt
.reboot:
  cmp byte [inbuf+7],0          ; nothing after it
  jne .unknown
  call fc_shut                  ; memory may outlast this: no keys in it
  rt ResetSystem,0,0,0,0        ; EfiResetCold
.off:
  call fc_shut
  rt ResetSystem,2,0,0,0
.unknown:
  print `no such command; /help lists them\n`
  jmp .prompt
.say:                           ; rax is still the line's length
  call chat_turn
  jmp .prompt

nomem:
  print `not enough memory\n`
fatal:
%ifndef ARM
  call ui_leave
%endif
  call snd_off                  ; nothing may go on talking to the T2
  call log_sync
  cmp byte [devon],0            ; a try that cannot go on: back to the version before
  je .wait
  cmp byte [ontrial],0
  je .wait
  rt ResetSystem,0,0,0,0
.wait:
  print `press Enter to return to the firmware `
  lea rdi,[inbuf]
  mov ecx,16
  xor edx,edx
  call readline
  add rsp,8
  pop r15
  pop r14
  pop r13
  pop r12
  pop rdi
  pop rsi
  pop rbp
  pop rbx
  mov rax,ERR|21                ; EFI_ABORTED
  ret

%include "console.inc"
%include "gterm.inc"
%include "splash.inc"
%include "update.inc"
%include "fs.inc"
%include "fscmd.inc"
%include "devlink.inc"
%include "join.inc"
%include "wifi.inc"
%include "json.inc"
%include "store.inc"
%include "blk.inc"
%include "crypto.inc"
%include "seal.inc"
%include "net.inc"
%include "chat.inc"
%include "exec.inc"
%ifndef ARM
%include "asm.inc"
%endif
%ifndef ARM
%include "protect.inc"
%endif
%include "journal.inc"
%include "apps.inc"
%ifndef ARM
%include "limit.inc"
%include "chime.inc"
%include "ask.inc"
%endif
%include "apinet.inc"
%include "t2.inc"                ; the T2 chip: sound on Intel Macs
%ifndef ARM
%include "t2chan.inc"            ; the same through the firmware's own driver of the channel
%endif
%include "sound.inc"
%include "stream.inc"            ; sound for programs
%include "netq.inc"              ; how good the Wi-Fi is, over time

; ---- data ----
%ifndef ARM
align 16
fxclean:                        ; a processor's SSE and x87 state with nothing in it
  dw 0x37F,0,0,0
  dq 0,0
  dd 0x1F80,0
  times 60 dq 0
%endif
align 8
reloc: dd 0x1000,12
  dw 0,0
g_loaded: guid 0x5B1B31A1,0x9562,0x11D2,0x8E3F00A0C969723B
g_fs:     guid 0x964E5B22,0x6459,0x11D2,0x8E3900A0C969723B
g_devp:   guid 0x09576E91,0x6D3F,0x11D2,0x8E3900A0C969723B
g_blkio:  guid 0x964E5B21,0x6459,0x11D2,0x8E3900A0C969723B
g_fsinfo: guid 0x09576E93,0x6D3F,0x11D2,0x8E3900A0C969723B
g_tcpsb:  guid 0x00720665,0x67EB,0x4A99,0xBAF7D3C33A1C7CC9
g_tcp:    guid 0x65530BC7,0xA359,0x410F,0xB0105AADC7EC2B62
g_ip4cfg: guid 0x5B446ED1,0xE30B,0x4FAA,0x871A3654ECA36080
g_rng:    guid 0x3152BCA5,0xEADE,0x433D,0x862EC01CDC291F44
g_snp:    guid 0xA19832B9,0xAC25,0x11D3,0x9A2D0090273FC14D
g_pciio:  guid 0x4CF5B200,0x68B8,0x4CA5,0x9EECB23E3F50029A
g_fv2:    guid 0x220E73B6,0x6BDB,0x4413,0x8405B974B108619A
g_acpi20: guid 0x8868E871,0xE4F1,0x11D3,0xBC220080C73C8881
g_ip4old: guid 0x3B95AA31,0x3793,0x434B,0x8667C8070892E05E  ; Ip4Config, before UEFI 2.5
g_dhcpsb: guid 0x9D9A39D8,0xBD42,0x4A73,0xA4D58EE94BE11380
g_dhcp:   guid 0x8A219718,0x4EF5,0x4761,0x91C8C0F04BDA9E56
%defstr BUILD_DATE __?UTC_DATE_NUM?__
%assign BT __?UTC_TIME_NUM?__
%assign BT1 '0'+BT/100000
%assign BT2 '0'+BT/10000-BT/100000*10
%assign BT3 '0'+BT/1000-BT/10000*10
%assign BT4 '0'+BT/100-BT/1000*10
%assign BT5 '0'+BT/10-BT/100*10
%assign BT6 '0'+BT-BT/10*10
builtat:  db BUILD_DATE,BT1,BT2,BT3,BT4,BT5,BT6   ; certificates are never checked against an earlier time
hexdig:   db '0123456789ABCDEF'
maskbits: db 0,0x80,0xC0,0xE0,0xF0,0xF8,0xFC,0xFE,0xFF
g_gop:    guid 0x9042A9DE,0x23DC,0x4A38,0x96FB7ADED080516A
g_serial: guid 0xBB25CF6F,0xF1D4,0x11D2,0x9A0C0090273FC1FD
g_mp:     guid 0x3FDDA605,0xA76E,0x4F46,0xAD2912F4531B3D08
g_conctl: guid 0xF42F7782,0x012E,0x4C12,0x995649F94304F721  ; Apple console control
g_inex:   guid 0xDD9E7534,0x7762,0x4698,0x8C14F58517A625AA
cmdlist: db 'help',0,'model',0,'new',0,'off',0,'reboot',0,'net',0,'dev',0,'wifi',0,'ipconfig',0,'ping',0,'disk',0,'fumefs',0
%ifndef ARM
  db 'allowed',0,'sound',0,'netq',0
%endif
  db 'curl',0,'dump',0,'join',0,'scan',0,'test',0,'bcm',0,'prot',0,'run',0,'drop',0,'keep',0,'revert',0
  db 'apps',0,'key',0,0
helptext:                       ; every command of cmdlist but /prot: test/run.py looks. Under 24 lines of 80
  db 10,'Say what you want in plain words, such as: i would like to write a letter',10
  db 'When you quit an app, type a name to keep it or press Enter to discard it.',10,10
  db ' Apps     /apps lists them   /run NAME   /keep NAME the last one   /drop NAME',10
%ifndef ARM
  db '          /allowed: what they may reach without asking   /allowed reset',10
%endif
  db ' Model    /new forgets this conversation   /model chooses another one',10
  db '          /model reset: ask at the next start   /key enters a new API key',10
  db ' Network  /ipconfig shows the address   /ping HOST   /curl URL [NAME to save]',10
  db '          /join chooses the Wi-Fi network   /scan   /net sets it up again',10
  db '          /net own, /net firmware: whose TCP/IP',10
%ifndef ARM
  db '          /netq: how good the Wi-Fi has been',10
%endif
  db ' Stick    /disk: how fast   /disk cut: is all saved when it is pulled out',10
  db '          /fumefs opens the encrypted area, then /fumefs ls, cat, check, close',10
%ifndef ARM
  db ' Sound    /sound beep   /sound look: the driver of the T2 chip   /sound ?',10
%endif
  db ' Machine  /reboot   /off   /revert undoes the last update   /help',10
  db ' Faults   /wifi   /bcm   /test   /dev sends the log   /dump N sends a driver',10,10
  db ' Esc cancels the model; Ctrl+Q force-quits an app that is stuck.',10
  db ' Cyan text is the model thinking. A counting timer means it is still working.',10
  db ' Apps, their documents and your key are stored on the USB stick.',10,0
url_models: db '/v1/models?limit=100',0
url_msgs:   db '/v1/messages',0
url_omodels: db '/v1/models',0
url_resp:   db '/v1/responses',0
v_host:     db HOST,0
v_host_len equ $-v_host-1
v_ohost:    db OHOST,0
v_ohost_len equ $-v_ohost-1

%ifdef ARM
prompt: incbin "prompt-arm.txt"
%else
prompt: incbin "prompt.txt"
%endif
prompt_len equ $-prompt
tools:  incbin "tools.json"
  db 0
otools: incbin "tools-openai.json"
  db 0
  align 4096, db 0
text_size equ $-$$-0x1000

section .bss nobits follows=.text align=4096
bss:
IMG: resq 1
ST: resq 1
BS: resq 1
RT: resq 1
CONIN: resq 1
CONOUT: resq 1
REQ: resq 1                     ; request under construction == conversation history
ABUF: resq 1                    ; assistant content array being streamed
CBUF: resq 1                    ; unescaped tool input
RESP: resq 1                    ; non-streamed response body
LINE: resq 1                    ; current server-sent-event line
ARENA: resq 1
XBUF: resq 1                     ; program source with its parts filled in
PBUF: resq 1                     ; text of the parts
FSMEM: resq 1                    ; fumefs: fs.inc
; console
obn: resq 1
ob: resw 132
keystroke: resq 1
mpp: resq 1
gt_on: resq 1
gt_fb: resq 1
gt_fmt: resq 1
gt_w: resq 1
gt_h: resq 1
gt_pitch: resq 1
gt_cw: resq 1
gt_chh: resq 1
gt_gsz: resq 1
gt_font: resq 1
gt_cols: resq 1
gt_rows: resq 1
gt_ox: resq 1
gt_oy: resq 1
gt_jump: resq 1
gt_cap: resq 1
gt_grid: resq 1
gt_bkey: resq 1
gt_cx: resq 1
gt_cy: resq 1
gt_attr: resq 1
gt_cur: resq 1
gt_shown: resq 1
gt_scx: resq 1
gt_scy: resq 1
gt_blend: resd 16
gt_ser: resq 1
gt_sn: resq 1
gt_crc: resq 1
ocon: resq 1
gt_sbuf: resb 256
gt_pat: resq 1
gt_pg: resq 1
gt_wc: resq 1
nstepn: resq 1
t0: resq 1
tstate: resq 1
ipmd: resb 96
snpmd: resb 1024
ncpu: resq 2
evidx: resq 1
; store
fsp: resq 1
fdir: resq 1
fh: resq 1
fsz: resq 1
fstat: resq 1                    ; why the last fopen failed
xname: resb 48                   ; the kept app that runs, or nothing
%ifndef ARM
; ask.inc
xid: resb 32
sesn: resq 1
ses: resb SES_SIZE
alwld: resq 1
alwn: resq 1
alw: resb ALW_SIZE
askl: resb 400
objb: resb 80
asko: resq 1
askk: resq 1
askr: resq 1
asknew: resq 1
askd: resq 2
askt: resq 1
okip: resq 1
panp: resq 1
pann: resq 1
pans: resq 5
%endif
fapps: resq 1
; the stick
volh: resq 1
volp: resq 1
voln: resq 1
volb: resq 1
volhd: resb 48
; blocks
bkfh: resq 1
bkio: resq 1
bkn: resq 1
bkpos: resq 1
bksz: resq 1
bkwant: resq 1
bkpath: resq 1
bkmode: resq 1
bkerr: resq 1
bkbad: resq 1
dkseed: resq 1
dkrng: resq 1
dkrun: resq 1
dkruns: resq 1
dkat: resq 1
dktime: resq 1
dkn: resq 1
dkmax: resq 1
dkvol: resq 1
dkfree: resq 1
cutid: resq 1
dkkind: resq 1
dkbuf: resb 40
dkstop: resb 1
dkwrong: resb 1
  resb 6
wpath: resw 80
apath: resb 72
finfo: resb 1032
keylen: resq 1
keynew: resq 1
apikey: resb 264
model: resb 136
mlast: resb 136
mauto: resb 1
alignb 8
oai: resq 1                      ; 1: the key is OpenAI's
host: resq 1                     ; and so is this API host
hostn: resq 1
; net
nh: resq 1
hbuf: resq 1
tcpsb: resq 1
tcp: resq 1
ipcfg: resq 1
ipsz: resq 1
policy: resq 1
ipinfo: resb 1024
dnsip: resb 64
hostip: resq 1
lport: resq 1
child: resq 1
evc: resq 1
evio: resq 1
evt: resq 1
tcpbad: resd 1                  ; segments that came with a wrong checksum
tcpn: resd 1
sp_sz: resq 1
sp_inf: resq 1
uititle: resq 1                 ; the panel (setup.inc)
uimsg: resq 1
uilab1: resq 1
uilab2: resq 1
uibtn: resq 1
uibuf: resq 1
uipp: resq 1
uitmo: resq 1
uilist: resq 128
uiw: resd 1
uih: resd 1
uix: resd 1
uiy: resd 1
uiramp: resd 1
uipt: resd 1
uimx: resd 1
uiln: resd 1
uisel: resd 1
uitop: resd 1
uifocus: resd 1
uitn: resd 1
uitmax: resd 1
uians: resd 1
uidx: resd 1
uidotn: resd 1
uiidx: resd 1
uiwork: resd 1
uileft: resd 1
uiapn: resd 1
uistrips: resd 1
uihad: resd 1
uifrm: resd 1
uiworst: resd 1
alignb 8
uijob: resq 1
uift: resq 1
uisum: resq 1
uiev: resq 1
uiwmem: resq 1
uiwsz: resq 1
uipsz: resq 1
uinext: resq 1
uicur: resq 1
uibufs: resq 3
uiprov: resd 1
uinetn: resd 1
bjt0: resq 1
uinets: resb 41*40
uitext: resb 256
uipool: resb 12288
uion: resb 1
uibusy: resb 1
uilock: resb 1
uistop: resb 1
uistuck: resb 1
uipanel: resb 1
uiopen: resb 1
uimask: resb 1
uifresh: resb 1
bjtried: resb 1
bjlink: resb 1
fakeon: resb 1
alignb 16
spv: resb 352                   ; the opening picture (splash.inc)
pal: resq 2*512                 ; memory the program holds: from, to
pev: resq 32
pfns: resq 64                   ; what it may call
pblt: resq 9
pamem: resq 1
pevt: resq 1
pgsz: resq 1
pginf: resq 1
prax: resq 1
paln: resd 1
pevn: resd 1
pfnn: resd 1
alignb 8
uwas: resq 3                     ; the API's host while the user's is in its place
uhostn: resq 1
uat: resq 1                     ; what is left of a TLS record a program has read part of
uleft: resq 1
rxwait: resq 1
nsfl: resq 1
pgt0: resq 1
pgt1: resq 1
pgid: resd 1
pgip: resd 1
pgto: resd 1
uport: resd 1
osticks: resd 1
pgok: resb 1
ugen: resb 1
uhttp: resb 1
uopen: resb 1
insvc: resb 1
ntout: resb 1
nclosed: resb 1
uhost: resb 256
upath: resb 1024
uloc: resb HEAD_SIZE
alignb 16
ostk: resb 65536                ; where fumeos runs when the clock takes the processor from a program
ostop:
neterr: resq 1
ntrans: resq 1                   ; 1 if the last failure may pass
ntries: resq 1                   ; quiet retries of this request so far
srv: resq 1                      ; the block being streamed is a server tool call
paused: resq 1                   ; the last reply was paused: the next one continues it
pauses: resq 1                   ; continuations in this turn
tcfg: resq 4
ctok: resq 2
iotok: resq 3
txd: resq 4
rxd: resq 4
rxn: resq 1
rxb: resb RX_SIZE
txb: resb 16384+64
head: resb HEAD_SIZE
; tls
rngp: resq 1
ccp: resq 1
snp: resq 1
ipold: resq 1
evd1: resq 1
evd2: resq 1
evd3: resq 1
dhsb: resq 1
dhch: resq 1
dhc: resq 1
dhcfgd: resq 9
dhmode: resb 160
mysta: resq 1
mymask: resq 1
mygw: resq 1
ustatic: resq 1
zero4: resq 1
d_cfg2: resq 1                    ; what each way onto the network answered, for the report
d_cfg2get: resq 1
d_cfg2set: resq 1
d_old: resq 1
d_oldst: resq 1
d_dhsb: resq 1
d_dhcfg: resq 1
d_dhst: resq 1
d_dhstate: resq 1
d_tcp: resq 1
d_oldget: resq 1
d_oldstop: resq 1
nsaved: resq 1
clockwarn: resq 1
ipbytes: resq 1
netline: resb 64
ntick: resq 1
nround: resq 1
rxrec: resq 1
rxenc: resq 1
rxk: resq 7
txk: resq 7
nn: resq 2
tn: resq 1
tp: resq 1
eph: resq 4
rnd: resq 4
peer: resq 4
shared: resq 4
th: resq 4
sec: resq 4
s_hs: resq 4
c_hs: resq 4
s_ap: resq 4
c_ap: resq 4
fkey: resq 4
fin: resb 40
dg: resq 6
cvbuf: resb 136
leaf: resq 9
inter: resq 9
upper: resq 9
cnext: resq 1
cdepth: resq 1
etime: resq 2
now: resq 3
tm: resq 3
tb: resb TB_SIZE
%include "crypto_bss.inc"
%include "seal_bss.inc"
%include "fs_bss.inc"
%include "sound_bss.inc"          ; after sound.inc: it needs SD_SIZE
fcpass: resb FC_PASS+8           ; fscmd.inc
fcname: resb 264
fcnum: resb 24
fctell: resq 1
fcfiles: resq 1
fcdirs: resq 1
fclog: resq 1
fcany: resq 1
fcstop: resq 1
fcseen: resq 1
%ifndef ARM
%include "asm_bss.inc"
chvo: resq 1                     ; chime.inc
chif: resq 1
chbase: resq 1
chsize: resq 1
chuse: resb 24
%endif
; http
rdata: resq 1
sink: resq 1
hdone: resq 1
chunked: resq 1
haslen: resq 1
left: resq 1
ckst: resq 1
respn: resq 1
linen: resq 1
; chat
wp: resq 1
rend: resq 1
turn: resq 1
stop: resq 1
kind: resq 1
blk: resq 1
pay: resq 1
sig: resq 1
pgstr: resq 1                    ; progress display: inside a string, after a backslash,
pgesc: resq 1
pglen: resq 1                    ; line so far, last finished line, lines finished
pgshow: resq 1
pgnum: resq 1
pgnew: resq 1
pgbuf: resb 72
pgout: resb 72
inbuf: resb IN_SIZE
mlist: resq 128                 ; the model objects offered, in RESP
adapt: resq 1                    ; the chosen model takes adaptive thinking
thk: resq 1                      ; thinking text is on screen
ocalls: resq 1                   ; the reply calls tools that need results
orefused: resq 1                 ; and it refused
busy: resq 1
busyt0: resq 1
busysec: resq 1
quiet: resq 1                    ; seconds since anything was printed
phase: resq 1                    ; 0 waiting, 1 thinking, 2 writing code
stlen: resq 1
stbuf: resb 64
; exec
aend: resq 1
tschz: resq 1
secs: resq 1
xbase: resq 1
xcend: resq 1                    ; the end of the program's locked code
xloose: resq 1                   ; the source is a kept app's
xsize: resq 1
xerrmsg: resq 1
xcheck: resq 1
xkill: resq 1
xstop: resq 1                   ; time is up (or Ctrl+Q) while in a firmware call: stop on the way back
xsrcn: resq 1
ppos: resq 1
nparts: resq 1
tnlen: resq 1
tname: resb 72
inex: resq 1
khnd: resq 1
tries: resq 1
parts: resb MAXPART*PT_SIZE
labs: resb MAXLAB*24
alignb 16
xrsp0: resq 1
xrsp2: resq 1
xactive: resq 1
xhow: resq 1
xdeadline: resq 1
xdead2: resq 1
%ifdef FAKETR
ftg: resq 2
ftgdt: resb 1024+32
fttss: resb 104
%endif
%ifdef MARKS
noprot: resq 1
mkfb: resq 1
mkstride: resq 1
mkcnt: resq 1
mkfault: resq 1
mkvec: resq 1
mkrip: resq 1
%endif
xregs: resq 32
xvec: resq 1
xerr: resq 1
xrip: resq 1
xcr2: resq 1
oidt: resq 2
nidt: resq 2
origs: resq 256
alignb 16
idt: resb 4096
stubs: resb 256*16
gidt: resb 4096                 ; while our Wi-Fi driver starts: a table of interrupts that watches the time
gstub: resb 256*16
gwas: resq 256
gold: resq 2
gnew: resq 2
gdead: resq 1
gsize: resd 1
blostev: resd 1
blostgap: resd 1                ; ms nobody had looked at the chip when we heard of it
bgapmx: resd 1                  ; and the longest time since we joined
bpolgap: resd 1
btrn: resd 1                    ; the chip's last events: how many, and BTR_N of them: time, event, status, reason, flags
alignb 8
bpolt: resq 1
btr: resb 24*16
nqbeg: resq 1                   ; netq.inc: when these ten minutes began, the last sample, the last scan
nqlast: resq 1
nqscat: resq 1
nqpos: resq 1
nqbuf: resq 1
nqwin:                          ; what a new ten minutes empties: each a count and its samples
nqnoise: resd 65
nqrtt: resd 65
nqgaps: resd 65
nqscms: resd 65
nqcost: resd 65
nqsent: resd 1
nqlost: resd 1
nqdrops: resd 1
nqmoves: resd 1
nqwinend:
nqaps: resb 272*16
nqsort: resd 64
nqtk: resd 1
nqscn: resd 1
nqfake: resd 1
nqgap: resd 1
nqpn: resd 1
nqap: resd 2
nqrmac: resd 2
barpw: resd 1
nqapch: resw 1
nqmut: resb 1
nqtap: resb 1
nqnono: resb 1
nqnoscan: resb 1
nqscing: resb 1
alignb 8
NQSC_SZ equ 72+16*2
nqscb: resb NQSC_SZ
nqpend: resb 8192
blostwy: resd 1
gon: resb 1
alignb 8
ptpool: resq 1
ptnext: resq 1
ptend: resq 1
pstk: resq 1
pstktop: resq 1
isttop: resq 1
irqtop: resq 1
uroot: resq 1
KNX_MAX equ 4
knxn: resq 1
knxp: resq KNX_MAX
kcopy: resq 1
kroot: resq 1
ocr3: resq 1
gop: resq 1
mmsz: resq 1
mmkey: resq 1
mmds: resq 1
mmver: resq 1
hbase: resq 1                    ; where the conversation starts in REQ
booted: resq 1
uli: resq 1
uli2: resq 1
uchild: resq 1
ubuf: resq 1
ulen: resq 1
ontrial: resq 1
dnsc: resb 80
lastgw: resq 1
probeip: resq 1
tcpwhy: resq 1
devon: resq 1                    ; the dev link
devip: resq 1
devport: resq 1
devbuf: resq 1
devev: resq 1
devevs: resq 2
devwait: resq 1
nquiet: resq 1
nfresh: resq 1
ucnt: resq 1
wnh: resq 1                      ; /wifi
wbuf: resq 1
wpg: resq 1
wpn: resq 1
wpci: resq 1
wvid: resq 1
wfound: resq 1
wif: resq 1
wni: resq 1
wibuf: resq 1
wli: resq 1
wic: resq 1
wused: resb 256
wint: resb 256
dname: resb 40
dhsel: resq 1
wjif: resq 1
wjh: resq 1
wjnh: resq 1
wjhb: resq 1
wjosz: resq 1
wjn: resq 1
wjout: resb 80
wjp: resb 192
wjfile: resb 128
wjname: resb 72
wjpass: resb 72
wjtmp: resb 40
wjrev: resq 1
wjbuf: resq 1
wjlen: resq 1
wjsb: resq 1
wtcr4: resq 1
own: resq 1
ownup: resq 1
owncard: resq 1
nguidp: resq 1
tsms: resq 1
osnp: resq 1
d_own: resq 1
omac: resq 1
nhmac: resq 1
arpmac: resq 1
arpip: resd 1
arpok: resd 1
txi: resq 1
txcur: resq 1
txlen: resq 1
txdone: resq 1
olen: resq 1
ipid: resq 1
dhxid: resd 1
dhyi: resd 1
dhsrv: resd 1
arpme: resd 1
dhmask: resd 1
dhgw: resd 1
dhdns: resd 1
dhgot: resd 1
dhnext: resq 1
tst: resd 1
trst: resd 1
tfin: resd 1
tprog: resd 1
trip: resd 1
trport: resw 1
tlport: resw 1
sun: resd 1
snx: resd 1
rnx: resd 1
swnd: resd 1
rmss: resd 1
sgseq: resd 1
sgack: resd 1
sgwin: resd 1
segh: resd 1
seglen: resd 1
lastadv: resd 1
tdead: resq 1
otxbusy: resq 1
bcfo: resq 1
bcfg: resq 1
bpci: resq 1
bnh: resq 1
bhbuf: resq 1
bseg: resq 1
bbus: resq 1
bdev: resq 1
bfn: resq 1
bar0: resq 1
bar1: resq 1
bhnd: resq 1
btpl: resq 1
bchip: resd 1
bccb: resd 1
bcr4b: resd 1
bcr4w: resd 1
bpcb: resd 1
bpcrev: resd 1
bramsz: resd 1
bereg: resd 1
bewrap: resd 1
bewt: resd 1
bwrit: resd 1
bncore: resq 1
bfw: resq 1
bfwn: resq 1
bnv: resq 1
bnvn: resq 1
bnve: resq 1
bnva: resq 1
bcores: resb 16*32
bdma: resq 1
bdmd: resq 1
bdmn: resq 1
bdmap: resq 1
brxoff: resq 1
bih2dw: resq 1
bih2dr: resq 1
bid2hw: resq 1
bid2hr: resq 1
bshfl: resd 1
bcsw: resd 1
bccr: resd 1
backs: resd 1
bevts: resd 1
bodd: resd 1
biolen: resd 1
biost: resw 1
btrans: resw 1
biodone: resb 1
alignb 8
bans: resb 1024
bival: resd 1
bjdone: resb 1
bjfail: resb 1
blink: resb 1
bkeyed: resb 1
alignb 4
brpw: resd 1
brcr: resd 1
brxn: resd 1
beapol: resd 1
bjms: resd 1
bevp: resd 1
bflst: resd 1
bfr0w: resd 1
bfr1w: resd 1
btxi: resd 1
btxpost: resd 1
btxdone: resd 1
btcr: resd 1
btxbad: resd 1
btxst: resd 1
brxdump: resd 1
bsta: resd 1
bgw: resd 1
bgwmac: resq 1
btxmode: resb 1
barpr: resb 1
alignb 4
barplen: resd 1
barpq: resd 1
alignb 8
bmac: resq 1
bbssid: resq 1
bflow: resb 1
bjoined: resb 1
bdataok: resb 1
bonreq: resb 1
bcmon: resb 1
bauto: resb 1
bautod: resb 1
bfresh: resb 1
blost: resb 1
btouch: resb 1
muted: resb 1
bmark: resb 9
ownbcm: resb 1
alignb 8
alignb 8
bstage: resb 1424
bfv: resq 1
fvkey: resq 16
fvtype: resq 1
fvname: resq 2
fvattr: resq 1
fvsize: resq 1
fvbuf: resq 1
fvbsz: resq 1
fvauth: resq 1
fvftype: resq 1
alignb 16
opkt: resb OWN_BUF
otx: resb OWN_TXN*OWN_BUF
ltss: resq 1
ltsav: resq 2
xtss: resq 3
wtsave: resq 2
wtsecs: resq 1
wtnone: resq 1
wjpci: resq 1
wjvid: resq 1
dcopy: resq 1
dlen: resq 1
wshown: resb 1024
wimg: resb 256*32
nqwait: resq 1
lpre: resq 1
devloud: resq 1
rlpoll: resq 1
devtk: resd 1
alignb 8
lpos: resq 1
lsent: resq 1
devkey: resb 32
devid: resb 32
devmac: resb 32
devh: resb 32
devhdr: resb 128
devcmd: resb DEVCMD_MAX+8
devcmdn: resb 1
fromdev: resb 1
devwatch: resb 1
devmiss: resb 1
alignb 8
lbuf: resb LOG_ROOM
xprot: resq 1                    ; programs run in ring 3 behind their own page tables
%ifndef ARM
xcalled: resq 1                 ; the program has called us or the firmware
xown6: resb 144                 ; its rcx, rdx, r8-r11 and xmm0-xmm5 meanwhile
xrdx: resq 1                     ; a service's second result, -1: none
oscr4: resq 1
%endif
umode: resq 1                    ; the program's map is loaded
xown: resq 1
pgfail: resq 1
has1g: resq 1
ucs: resq 1
uss: resq 1
kcs: resw 1
kss: resw 1
kds: resw 1
kes: resw 1
kfs: resw 1
kgs: resw 1
otr: resw 2
ogdt: resq 2
ocr4: resq 1
ngdt: resq 2
gdt: resb 1024+64
tss: resb TSS_SIZE+7
mmap: resb MM_SIZE
alignb 4096                      ; these two are visible to programs: whole pages
svct: resb 4096
ptab: resb 4096                 ; the tables programs get (limit.inc)
outbuf: resb OUT_SIZE
%ifdef ARM
jbuf: resb 8192
alignb 16
sstk: resb 256<<10
sstktop:
%include "arm/bss.inc"
%endif
rbuf: resb RBUF_SIZE
alignb 4096
bss_size equ $-bss
