; Calling conventions
;   internal: args in rsi/rdi/rcx/..., result in rax; rbx rbp r12-r15 survive
;   firmware: Microsoft x64, through the macros below (rsi rdi also survive)
; Macro arguments: '@label' passes an address, '[label]' passes a value.

%macro loada 2
  %defstr _s %2
  %substr _c _s 1
  %if _c == '@'
    %substr _r _s 2,-1
    %deftok _t _r
    lea %1,[rel _t]
  %else
    mov %1,%2
  %endif
%endmacro

; ecall K_BS|K_RT|K_PROTO, OFFSET, args...
%ifdef ARM                      ; tools/arm.py turns this into an AAPCS call
%macro ecall 2-*
  armcall %{1:-1}
%endmacro
%else
%macro ecall 2-*
  push rbp
  mov rbp,rsp
  and rsp,-16
  %assign _n %0-2
  %if _n > 4
    %assign _k ((_n-4)*8+15) & ~15
  %else
    %assign _k 0
  %endif
  sub rsp,32+_k
  %define _kind %1
  %define _off %2
  %rotate 2
  %assign _i 0
  %rep _n
    %if _i == 0
      loada rcx,%1
    %elif _i == 1
      loada rdx,%1
    %elif _i == 2
      loada r8,%1
    %elif _i == 3
      loada r9,%1
    %else
      loada rax,%1
      mov [rsp+_i*8],rax
    %endif
    %rotate 1
    %assign _i _i+1
  %endrep
  %ifidn _kind,K_BS
    mov rax,[BS]
    call [rax+_off]
  %elifidn _kind,K_RT
    mov rax,[RT]
    call [rax+_off]
  %else
    call [rcx+_off]
  %endif
  mov rsp,rbp
  pop rbp
%endmacro
%endif
%define bs ecall K_BS,
%define rt ecall K_RT,
%define proto ecall K_PROTO,

; inline zero-terminated string -> rsi
%macro str_rsi 1+
  call %%over
  db %1,0
%%over:
  pop rsi
%endmacro
%macro print 1+          ; to the console
  str_rsi %1
  call puts
%endmacro
%macro emit 1+           ; to [wp]
  str_rsi %1
  call wstr
%endmacro
%macro key 1             ; jget with a literal key: rsi=object -> rsi=value, CF=missing
  call %%over
  db %1,0
%%over:
  pop rdi
  call jget
%endmacro
%macro isstr 1           ; ZF if the JSON string at rsi equals the literal
  call %%over
  db %1,0
%%over:
  pop rdi
  call jeq
%endmacro

%macro guid 4            ; d32, d16, d16, 'b8 as qword, big-endian'
  dd %1
  dw %2,%3
  %assign _g 56
  %rep 8
    db (%4 >> _g) & 0xFF
    %assign _g _g-8
  %endrep
%endmacro
%macro wz 1              ; UTF-16 string, zero-terminated
  dw __?utf16?__(%1),0
%endmacro

; Boot services
%define AllocatePages 40
%define GetMemoryMap 56
%define AllocatePool 64
%define FreePool 72
%define LoadImage 200
%define StartImage 208
%define CreateEvent 80
%define SetTimer 88
%define WaitForEvent 96
%define CheckEvent 120
%define CloseEvent 112
%define ProtocolsPerHandle 304
%define HandleProtocol 152
%define RaiseTPL 24
%define RestoreTPL 32
%define Stall 248
%define SetWatchdogTimer 256
%define ConnectController 264
%define DisconnectController 272
%define LocateHandleBuffer 312
%define LocateProtocol 320
; Runtime services
%define GetTime 24
%define ResetSystem 104
; Protocol members
%define ReadKeyStroke 8
%define OutputString 8
%define ClearScreen 48
%define CCSetMode 8               ; console control: GetMode, SetMode, LockStdIn
%define SetAttribute 40
%define SetCursorPosition 56
%define EnableCursor 64
%define RegisterKeyNotify 32
%define CreateChild 0
%define DestroyChild 8
%define TcpConfigure 8
D_COUNT equ 12
%define TcpRoutes 16
%define DhMode 0                 ; DHCP4: GetModeData, Configure, Start
%define DhConfigure 8
%define DhStart 16
%define DhStop 40
%define Ip4OldStart 0
%define Ip4OldStop 8
%define Ip4OldGet 16            ; Ip4Config (old): Start, Stop, GetData
%define TcpConnect 24
%define TcpTransmit 40
%define TcpReceive 48
%define TcpPoll 72
%define GetRNG 8
%define IpSetData 0
%define IpGetData 8
%define OpenVolume 8
%define FileOpen 8
%define FileClose 16
%define FileDelete 24
%define FileRead 32
%define FileWrite 40
%define FileGetPos 48
%define FileSetPos 56
%define FileGetInfo 64
%define FileFlush 80
%define BioFlush 40

%define ERR 0x8000000000000000
%define H200 200
%define H400 400
%define H401 401
%define H413 413

REQ_SIZE  equ 16<<20
ABUF_SIZE equ 4<<20
CBUF_SIZE equ 4<<20
RESP_SIZE equ 4<<20
LINE_SIZE equ 4<<20
XBUF_SIZE equ 4<<20
PBUF_SIZE equ 8<<20
BIG_SIZE  equ REQ_SIZE+ABUF_SIZE+CBUF_SIZE+RESP_SIZE+LINE_SIZE+XBUF_SIZE+PBUF_SIZE+ASM_SIZE+FS_SIZE+PTP_SIZE+GUARD+PSTK_SIZE+GUARD+IST_SIZE+IRQ_SIZE
%ifdef ARM
ASM_SIZE  equ 0
%else
ASM_SIZE  equ 2<<20             ; the assembler's labels (AS_MEM)
%endif
FS_SIZE   equ 902*4096          ; what fumefs has read (fscmd.inc checks that it is enough)
PTP_SIZE  equ 2<<20             ; page tables
GUARD     equ 65536             ; out of reach, to catch a stack that grows too far
PSTK_SIZE equ 256<<10           ; a program's stack
IST_SIZE  equ 32<<10
IRQ_SIZE  equ 64<<10
MM_SIZE   equ 65536
TSS_SIZE  equ 104+8192+1
%ifdef ARM                      ; no protection there to check for (src/limit.inc)
%macro ckr 2
  clc
%endmacro
%macro ckw 2
  clc
%endmacro
%macro ckz 1
  clc
%endmacro
%else                           ; src/limit.inc
%macro ckr 2                    ; address, length: CF unless the program may read it all. Preserves all
  push %2
  push %1
  call ur_ok
%endmacro
%macro ckw 2                    ; the same, for writing
  push %2
  push %1
  call uw_ok
%endmacro
%macro ckz 1                    ; CF unless there is a zero-terminated string there
  push %1
  call uz_ok
%endmacro
%endif
SVC_COUNT equ 21
RXWAIT    equ 300000           ; ms: the model may think for a while; the API sends pings
PRT_HEAD  equ 24+MAXPART*PT_SIZE
; a named part
PT_NLEN equ 0
PT_PTR  equ 8
PT_LEN  equ 16
PT_NAME equ 24
PT_SIZE equ 72
MAXPART equ 128
ARENA_SIZE equ 4<<20
M2        equ 2<<20
OUT_SIZE  equ 65536
RBUF_SIZE equ 1<<18
RX_SIZE   equ 32768            ; more than one TLS record
TB_SIZE   equ 32768            ; handshake transcript
HEAD_SIZE equ 2048
IN_SIZE   equ 65536
MAXLAB    equ 2048

; parsed certificate
%define C_TBS 0
%define C_TBSN 8
%define C_SIG 16
%define C_SIGN 24
%define C_HASH 32               ; 0 SHA-256, 1 SHA-384
%define C_CURVE 40
%define C_PUB 48
%define C_EXT 56
%define C_EXTN 64

%ifndef DEVWD
  %define DEVWD 240             ; seconds a version on trial has to reach the model, in dev mode
%endif
DEVLOST equ 4                   ; asks in a row without an answer, after a line it sent, before starting again
%ifndef LINEWD
  %define LINEWD 300            ; seconds a line from the dev link's computer may take
%endif
DEVCMD_MAX equ 200             ; the longest line the dev link's computer may type
%ifndef DEVPOLL
  %define DEVPOLL 15            ; seconds between asks while the prompt waits
%endif

; src/setup.inc
%macro pushall 0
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
%endmacro
%macro popall 0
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
%endmacro
%macro uiset 2+                 ; a variable = a string
  call %%o
  db %2,0
%%o:
  pop qword [%1]
%endmacro
%macro uisay 2                  ; two strings
  uiset uititle,%1
  uiset uimsg,%2
  call ui_say
%endmacro

