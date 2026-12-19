; fumeos: a UEFI application that is nothing but a model client and a loader
; for the machine code the model writes.   nasm -f bin -> BOOTX64.EFI, no linker.
bits 64
default rel
%include "macros.inc"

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
  bs SetWatchdogTimer,0,0,0,0
  bs LocateProtocol,@g_conctl,0,@ccp  ; Apple's firmware keeps the screen in graphics mode
  test rax,rax                        ; and drops text until asked to show it
  jnz .textok
  proto CCSetMode,[ccp],0             ; EfiConsoleControlScreenText
.textok:
  proto ClearScreen,[CONOUT]
  print `fumeos\n`

  bs AllocatePages,0,2,BIG_SIZE/4096,@REQ
  test rax,rax
  jnz nomem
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
  bs AllocatePages,0,1,(ARENA_SIZE+M2)/4096,@ARENA  ; EfiLoaderCode: executable
  test rax,rax
  jnz nomem
  mov rax,[ARENA]
  add rax,M2-1
  and rax,-M2                   ; whole large pages
  mov [ARENA],rax
  mov [apos],rax
  add rax,ARENA_SIZE
  mov [aend],rax
  call xinit
  call svc_init
  call parts_reset
  call hist_reset
  call net_init
  jc fatal

  call key_load
.key:
  cmp qword [keylen],0
  jne .models
  print `\nPaste an Anthropic or OpenAI API key: `
  lea rdi,[apikey]
  mov ecx,255
  mov edx,1
  call readline
  mov [keylen],rax
  mov byte [keynew],1
  jmp .key
.models:
  call choose_model
  cmp eax,1
  je .key                       ; key rejected and cleared
  jb .chat
  print `press Enter to retry `
  lea rdi,[inbuf]
  mov ecx,16
  xor edx,edx
  call readline
  jmp .models
.chat:
  print `\nSay what you want to do; I will build it.\n/apps  /run NAME  /drop NAME  /new  /model  /key  /off  /help\n`
  cmp byte [booted],0
  jne .prompt
  mov byte [booted],1
  call jrn_resume
  jc .prompt
  call chat_resume
.prompt:
  print `\n> `
  lea rdi,[inbuf]
  mov ecx,IN_SIZE-8
  xor edx,edx
  call readline
  test rax,rax
  jz .prompt
  cmp byte [inbuf],'/'
  jne .say
  mov eax,[inbuf+1]
  cmp eax,'help'
  je .help
  cmp eax,'mode'
  je .models
  cmp eax,'new'
  je .new
  cmp eax,'off'
  je .off
  lea rsi,[inbuf+5]
  cmp eax,'run '
  je .run
  inc rsi
  cmp eax,'drop'
  je .drop
  cmp eax,'apps'
  je .apps
  cmp eax,'key'
  jne .say
  call key_clear
  jmp .key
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
.apps:
  call cmd_apps
  jmp .prompt
.new:
  call parts_reset
  call hist_reset
  print `new conversation\n`
  jmp .prompt
.off:
  rt ResetSystem,2,0,0,0
.say:
  call chat_turn
  jmp .prompt

nomem:
  print `not enough memory\n`
fatal:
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
%include "json.inc"
%include "store.inc"
%include "crypto.inc"
%include "net.inc"
%include "chat.inc"
%include "exec.inc"
%ifndef ARM
%include "protect.inc"
%endif
%include "journal.inc"
%include "apps.inc"

; ---- data ----
align 8
reloc: dd 0x1000,12
  dw 0,0
g_loaded: guid 0x5B1B31A1,0x9562,0x11D2,0x8E3F00A0C969723B
g_fs:     guid 0x964E5B22,0x6459,0x11D2,0x8E3900A0C969723B
g_tcpsb:  guid 0x00720665,0x67EB,0x4A99,0xBAF7D3C33A1C7CC9
g_tcp:    guid 0x65530BC7,0xA359,0x410F,0xB0105AADC7EC2B62
g_ip4cfg: guid 0x5B446ED1,0xE30B,0x4FAA,0x871A3654ECA36080
g_rng:    guid 0x3152BCA5,0xEADE,0x433D,0x862EC01CDC291F44
g_snp:    guid 0xA19832B9,0xAC25,0x11D3,0x9A2D0090273FC14D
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
maskbits: db 0,0x80,0xC0,0xE0,0xF0,0xF8,0xFC,0xFE,0xFF
g_gop:    guid 0x9042A9DE,0x23DC,0x4A38,0x96FB7ADED080516A
g_conctl: guid 0xF42F7782,0x012E,0x4C12,0x995649F94304F721  ; Apple console control
g_inex:   guid 0xDD9E7534,0x7762,0x4698,0x8C14F58517A625AA
helptext:
  db 10,'Say what you want in plain words, such as: i would like to write a letter',10
  db 'fumeos plans it, writes and tests the machine code, then starts the app.',10
  db 'When you quit the app, type a name to keep it or press Enter to discard it.',10,10
  db '  /apps        list the apps you kept',10
  db '  /run NAME    start a kept app, without using the model',10
  db '  /drop NAME   delete a kept app',10
  db '  /new         forget this conversation; apps and documents stay',10
  db '  /model       choose another model',10
  db '  /key         delete the saved API key and enter a new one',10
  db '  /off         shut down',10
  db '  /help        show this',10,10
  db '  Esc          cancel while the model is thinking or writing',10
  db '  Ctrl+Q       force-quit an app that is stuck',10,10
  db 'Cyan text is the model thinking. A counting timer means it is still working.',10
  db 'Apps, their documents and your key are stored on the USB stick.',10,0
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
; console
obn: resq 1
ob: resw 132
keystroke: resq 1
evidx: resq 1
; store
fsp: resq 1
fdir: resq 1
fh: resq 1
fsz: resq 1
fapps: resq 1
wpath: resw 80
apath: resb 72
finfo: resb 1032
keylen: resq 1
keynew: resq 1
apikey: resb 264
model: resb 136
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
etime: resq 2
now: resq 3
tm: resq 3
tb: resb TB_SIZE
%include "crypto_bss.inc"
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
apos: resq 1
aend: resq 1
tschz: resq 1
secs: resq 1
xbase: resq 1
xsize: resq 1
xerrmsg: resq 1
xcheck: resq 1
xkill: resq 1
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
alignb 8
ptpool: resq 1
ptnext: resq 1
ptend: resq 1
pstk: resq 1
pstktop: resq 1
isttop: resq 1
irqtop: resq 1
uroot: resq 1
kroot: resq 1
ocr3: resq 1
gop: resq 1
mmsz: resq 1
mmkey: resq 1
mmds: resq 1
mmver: resq 1
hbase: resq 1                    ; where the conversation starts in REQ
booted: resq 1
xprot: resq 1                    ; programs run in ring 3 behind their own page tables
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
ngdt: resq 2
gdt: resb 1024+64
tss: resb TSS_SIZE+7
mmap: resb MM_SIZE
alignb 4096                      ; these two are visible to programs: whole pages
svct: resb 4096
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
