; ---- the loader: hex with labels in, running code out ----
xinit:                          ; calibrate the TSC; build one stub per interrupt vector
  push rbx
  rdtsc
  shl rdx,32
  lea rbx,[rax+rdx]
  mov [t0],rbx                  ; when fumeos started, for the network report
  bs Stall,100000
  rdtsc
  shl rdx,32
  add rax,rdx
  sub rax,rbx
  lea rax,[rax+rax*4]
  add rax,rax
  mov [tschz],rax
%ifndef ARM
  lea rdi,[stubs]
  xor ecx,ecx
.s:
  mov byte [rdi],0x68           ; push vector
  mov [rdi+1],ecx
  mov byte [rdi+5],0xE9         ; jmp xtrap
  lea rax,[xtrap]
  lea rdx,[rdi+10]
  sub rax,rdx
  mov [rdi+6],eax
  add rdi,16
  inc ecx
  cmp ecx,256
  jb .s
%endif
  pop rbx
  ret

tool_exec:                      ; rsi = tool_use object -> rbuf, rcx = length, eax = 1 on error
  push rbx
  push r12
  mov r12,rsi
  key 'input'
  jc .nocode
  mov rbx,rsi
  mov rsi,r12
  xor r12d,r12d                 ; 0 exec, 1 part, 2 app
  key 'name'
  jc .nocode
  isstr 'exec'
  je .code
  isstr 'kept'
  je .kept
  inc r12d
  isstr 'part'
  je .named
  inc r12d
  isstr 'app'
  je .code
  jmp .nocode
.named:
  mov rsi,rbx
  key 'name'
  jc .badname
  call jname
  jc .badname
.code:
  mov rsi,rbx
  key 'code'
  jc .nocode
  mov rax,[CBUF]
  mov [wp],rax
  call wdecoded
  mov rax,[wp]
  mov word [rax],0
  mov byte [xname],0            ; no app the user knows
  call expand
  jc .aerr
  cmp r12d,1
  je .part
  ja .app
  mov rsi,rbx
  key 'seconds'
  mov eax,10                    ; default
  jc .secs
  call atoi
  test rax,rax
  jnz .nz
  inc eax
.nz:
  mov ecx,600
  cmp rax,rcx
  cmova rax,rcx
.secs:
  mov [secs],rax
  call assemble
  jc .aerr
  print `\n[testing `
  mov eax,[xsize]
  call putdec
  print ` bytes, at most `
  mov eax,[secs]
  call putdec
  print `s]`
  call xrun
  call wifi_after
  jmp .report

.part:                          ; check and remember, do not run
  mov byte [xcheck],1
  call assemble
  mov byte [xcheck],0           ; flags survive mov
  jc .aerr
  call part_put
  jc .proom
  print `\n[part ready: `
  lea rsi,[tname]
  call puts
  print `]\n`
  lea rax,[rbuf]
  mov [wp],rax
  emit 'stored, size='
  mov rax,[xsize]
  call whex
  jmp .good
.proom:
  lea rax,[rbuf]
  mov [wp],rax
  emit 'no room for more parts'
  jmp .bad

.app:
  call assemble
  jc .aerr
  lea rsi,[p_last]              ; on the stick before it runs: /keep can save it even if it
  mov rdi,[XBUF]                ; takes the machine down
  mov rcx,[xsrcn]
  call fwrite
  call log_sync                 ; and what led to it
  call app_launch
  cmp dword [xhow],0
  jne .report
  mov rax,[xregs]
  mov rbx,rax
  call keep_ask
  lea rax,[rbuf]
  mov [wp],rax                  ; flags survive
  jc .discarded
  emit 'the user ran it, quit normally, and kept it as '
  lea rsi,[tname]
  call wstr
  jmp .appout
.discarded:
  emit 'the user ran it, quit normally, and chose not to keep it'
.appout:
%ifdef ARM
  emit '; returned x0='
%else
  emit '; returned rax='
%endif
  mov rax,rbx
  call whex
  xor r12d,r12d
  jmp .output

.kept:
  mov rsi,rbx
  key 'name'
  jc .badname
  call jname
  jc .badname
  lea rsi,[tname]
  call app_load
  jc .noapp
  mov rsi,rbx
  key 'action'
  jc .krun
  isstr 'source'
  je .ksrc
.krun:
  call assemble
  jc .aerr
  call app_launch
  jmp .report
.ksrc:
  lea rax,[rbuf]
  mov [wp],rax
  mov rsi,[XBUF]
  mov rcx,[xsrcn]
  mov eax,RBUF_SIZE-64
  cmp rcx,rax
  jbe .kfits
  emit 'the source is too long to show'
  jmp .bad
.kfits:
  call wbytes
  jmp .good
.noapp:
  lea rax,[rbuf]
  mov [wp],rax
  emit 'no kept app has that name'
  jmp .bad
.badname:
  lea rax,[rbuf]
  mov [wp],rax
  emit 'missing or invalid name: use 1-40 letters, digits, - or _'
  jmp .bad
.good:
  xor eax,eax
  jmp .ret

.report:
%ifdef MARKS
  mov eax,0x0104
  mov edx,0x0000FFFF
  call mark
%endif
  lea rax,[rbuf]
  mov [wp],rax
  mov r12d,[xhow]
  cmp r12d,1
  je .fault
  cmp r12d,2
  je .tmo
  ja .quit
%ifdef ARM
  emit 'returned x0='
%else
  emit 'returned rax='
%endif
  mov rax,[xregs]
  call whex
  call .where
  jmp .output
.fault:
%ifdef ARM
  emit 'FAULT '
  mov rax,[xerr]
  shr rax,26                    ; exception class
  lea rsi,[.ecnames]
.ec:
  movzx edx,byte [rsi]
  inc rsi
  cmp edx,0xFF
  je .ecs
  cmp edx,eax
  je .ecs
.ecn:
  lodsb
  test al,al
  jnz .ecn
  mov rax,[xerr]
  shr rax,26
  jmp .ec
.ecs:
  call wstr
  emit ' esr='
  mov rax,[xerr]
  call whex
  emit ' far='
  mov rax,[xcr2]
  call whex
  emit ' pc='
  mov rax,[xrip]
  call whex
  mov rax,[xrip]
  sub rax,[xbase]
  cmp rax,[xsize]
  ja .af
  push rax
  emit ' (base+'
  pop rax
  call whex
  emit ')'
.af:
  call .where
  xor ecx,ecx
.areg:
  push rcx
  cmp ecx,31
  jne .anx
  emit ' sp'
  jmp .anum
.anx:
  emit ' x'
  mov eax,[rsp]
  call wdec
.anum:
  emit '='
  pop rcx
  push rcx
  lea rax,[xregs]
  mov rax,[rax+rcx*8]
  call whex
  pop rcx
  inc ecx
  cmp ecx,32
  jb .areg
  print ` fault`
  jmp .output
.ecnames:
  db 0x25,'(data abort: a load or store to memory that is not there, see far) ',0
  db 0x24,'(data abort: a load or store to memory that is not there, see far) ',0
  db 0x21,'(instruction abort: jumped to an address that is not code, see pc) ',0
  db 0x20,'(instruction abort: jumped to an address that is not code, see pc) ',0
  db 0x00,'(undefined instruction: check the encoding at pc) ',0
  db 0x3C,'(brk) ',0
  db 0x26,'(sp not 16-byte aligned) ',0
  db 0x22,'(pc not 4-byte aligned) ',0
  db 0x0E,'(illegal execution state) ',0
  db 0xFF,'',0
%else
  emit 'FAULT '
  cmp qword [xvec],14
  jne .fv
  test byte [xerr],16
  jnz .fj
  test byte [xerr],2
  jnz .fw
  emit '(read memory it may not use: see cr2) '
  jmp .fv
.fj:
  emit '(jumped or returned to an address that is not code: see rip) '
  jmp .fv
.fw:
  mov rax,[xcr2]
  cmp rax,[ARENA]
  jb .fo
  cmp rax,[xcend]
  jae .fo
  emit '(wrote to its own code, which is locked: variables belong in section .data. see cr2) '
  jmp .fv
.fo:
  emit '(wrote outside its own memory: see cr2; nothing was damaged) '
.fv:
  emit 'vector='
  mov rax,[xvec]
  call whex
  emit ' error='
  mov rax,[xerr]
  call whex
  emit ' cr2='
  mov rax,[xcr2]
  call whex
  emit ' rip='
  mov rax,[xrip]
  call whex
  mov rax,[xrip]
  sub rax,[xbase]
  cmp rax,[xsize]
  ja .f1
  push rax
  emit ' (base+'
  pop rax
  call whex
  emit ')'
.f1:
  call .where
  lea rbx,[xregn]
  xor ecx,ecx
.reg:
  push rcx
  mov rdi,[wp]
  mov byte [rdi],' '
  mov ax,[rbx+rcx*2]
  mov [rdi+1],ax
  mov byte [rdi+3],'='
  add qword [wp],4
  lea rax,[xregs]
  mov rax,[rax+rcx*8]
  call whex
  pop rcx
  inc ecx
  cmp ecx,16
  jb .reg
  ; the bytes at rip, so the model can read the instruction itself (even one in the firmware)
  mov rax,[xrip]
  mov rdx,rax
  shl rdx,16
  sar rdx,16
  cmp rdx,rax                   ; not canonical
  jne .xc9
  cmp rax,4096
  jb .xc9
  cmp qword [xvec],14           ; a fault fetching the code itself
  jne .xc0
  mov rdx,[xcr2]
  sub rdx,rax
  cmp rdx,16
  jb .xc9
.xc0:
  emit ' code='
  mov rsi,[xrip]
  mov ecx,esi
  and ecx,4095
  neg ecx
  add ecx,4096                  ; not past the end of its page
  cmp ecx,16
  jbe .xc1
  mov ecx,16
.xc1:
  mov rdi,[wp]
  lea r8,[hexdig]
.xc2:
  movzx eax,byte [rsi]
  inc rsi
  mov edx,eax
  shr eax,4
  mov al,[r8+rax]
  stosb
  and edx,15
  mov al,[r8+rdx]
  stosb
  dec ecx
  jnz .xc2
  mov [wp],rdi
.xc9:
  print ` fault`
  jmp .output
%endif
.tmo:
%ifdef ARM
  emit 'TIMEOUT: stopped'           ; the timer does not see where
%else
  emit 'TIMEOUT: stopped at rip='
  mov rax,[xrip]
  call whex
  call .where
%endif
  print ` timed out`
  jmp .output
.quit:
  emit 'STOPPED: the user pressed Ctrl+Q; ask what went wrong unless it is obvious'
  call .where
.output:
  emit `\noutput:\n`
  mov rdi,[wp]
  lea rsi,[outbuf]
  mov ecx,OUT_SIZE
.o:
  lodsb
  test al,al
  jz .od
  stosb
  dec ecx
  jnz .o
.od:
  mov [wp],rdi
  mov eax,10
  call outc
  call flush
  xor eax,eax
  test r12d,r12d
  setnz al
  jmp .ret
.where:
  emit ' base='
  mov rax,[xbase]
  call whex
  emit ' size='
  mov rax,[xsize]
  call whex
  ret
.nocode:
  lea rax,[rbuf]
  mov [wp],rax
  emit 'missing input: code'
  jmp .bad
.aerr:                          ; [xerrmsg], rsi = where
  mov rbx,rsi
  lea rax,[rbuf]
  mov [wp],rax
  emit 'not loaded: '
  mov rsi,[xerrmsg]
  call wstr
  emit ' near: '
  mov rsi,rbx
  mov rdi,[wp]
  mov ecx,48
.near:
  lodsb
  test al,al
  jz .neard
  stosb
  dec ecx
  jnz .near
.neard:
  mov [wp],rdi
  print `\n[rejected: it does not assemble]\n`
.bad:
  mov eax,1
.ret:
  mov rcx,[wp]
  lea rdx,[rbuf]
  sub rcx,rdx
  pop r12
  pop rbx
  ret
xregn: db 'axcxdxbxspbpsidir8r9101112131415'

; Two passes over XBUF. Emits into the arena. CF on error: [xerrmsg], rsi.
;   48 89E5   bytes          :name  define label      ; or # comment to end of line
;   "text"    ASCII bytes    'text' UTF-16LE          (no terminator added)
;   %name     rel32          !name  rel8              &name  abs64
%ifndef ARM
is_asm:                         ; ZF: the source in XBUF says asm first: assembly, not hex
  mov rsi,[XBUF]
.l:
  lodsb
  cmp al,';'
  je .com
  test al,al
  jz .no
  cmp al,' '
  jbe .l
  mov eax,[rsi-1]
  and eax,0xFFFFFF
  cmp eax,'asm'
  jne .r
  cmp byte [rsi+2],' '
  jbe .yes
.no:
  or al,1
.r:
  ret
.yes:
  cmp al,al
  ret
.com:
  lodsb
  test al,al
  jz .no
  cmp al,10
  jne .com
  jmp .l

asm_text:                       ; as assemble, by asm.inc
  call arena_clean
  mov rax,[XBUF]
  mov [as_src],rax
  mov rax,[ARENA]
  mov [xbase],rax
  mov [as_base],rax
  mov [as_out],rax
  mov rcx,[aend]
  sub rcx,rax
  mov [as_room],rcx
  mov qword [as_inc],0
  mov al,[xcheck]
  mov [as_chk],al
  call as_run
  jc .bad
  test rax,rax
  jz .empty
  mov [xsize],rax
  cmp byte [xcheck],0
  jne .r                        ; CF is clear
  mov rax,[as_tend]
  test rax,rax
  jz .empty
  mov cl,[xloose]
  xor cl,1
  or cl,[as_dused]
  jz .r                         ; kept from when there were no sections: code and variables are one, CF is clear
  add rax,[ARENA]
  add rax,4095
  and rax,-4096
  mov [xcend],rax
.r:
  ret
.empty:
  mov rsi,[XBUF]
  call .e
  db 'no code',0
.e:
  pop rax
  mov [xerrmsg],rax
  stc
  ret
.bad:
  mov rax,[as_msg]
  mov [xerrmsg],rax
  stc
  ret
%endif

arena_clean:                    ; nothing of the program before is left to the next. Not for a part, which is only checked
  mov rax,[ARENA]
  mov [xcend],rax               ; nothing locked yet
  cmp byte [xcheck],0
  jne .r
  mov rdi,[ARENA]
  mov ecx,ARENA_SIZE/8
  xor eax,eax
  rep stosq
.r:
  ret

assemble:
%ifndef ARM
  call is_asm
  je asm_text
%endif
  push rbx
  push r12
  push r13
  push r14
  push r15
  call arena_clean
  mov r12,[ARENA]
  mov [xbase],r12
  xor r14d,r14d                 ; pass
  xor r15d,r15d                 ; label count
.pass:
  mov rsi,[XBUF]
  mov r13,r12
.tok:
  mov rbx,rsi                   ; token start, for error messages
  lodsb
  test al,al
  jz .eof
  cmp al,' '
  jbe .tok
  cmp al,','
  je .tok
  cmp al,';'
  je .com
  cmp al,'#'
  je .com
  cmp al,':'
  je .def
  cmp al,'%'
  je .r32
  cmp al,'!'
  je .r8
  cmp al,'&'
  je .abs
  cmp al,'"'
  je .str
  cmp al,"'"
  je .str
%ifdef ARM
  mov rdi,rsi                   ; eight hex digits and a delimiter: one instruction word
  dec rdi
  xor edx,edx
  xor ecx,ecx
.wd:
  mov al,[rdi+rcx]
  call hexval
  jc .wend
  shl edx,4
  or edx,eax
  inc ecx
  cmp ecx,9
  jb .wd
  jmp .bytes
.wend:
  cmp ecx,8
  jne .bytes
  test r13b,3                   ; instructions sit on multiples of 4
  jnz .unal
  lea rsi,[rdi+8]
  cmp byte [rsi],'@'
  jne .wput
  inc rsi
  push rdx
  call .ref
  pop rdx
  jc .undef
  sub rax,r13                   ; byte offset from this word
  call .fixup
  jc .farw
.wput:
  mov eax,edx
  mov ecx,4
  jmp .putn
.bytes:
  mov al,[rsi-1]
%endif
  call hexval
  jc .badtok
  mov edx,eax
  lodsb
  call hexval
  jc .badtok
  shl edx,4
  or eax,edx
  call .put
  jmp .tok
%ifdef ARM
.fixup:                         ; edx = word, rax = byte offset -> edx with the offset in place. CF if out of range
  test r14d,r14d
  jz .fok                       ; first pass: sizes only
  mov ecx,edx
  and ecx,0x9F000000
  cmp ecx,0x10000000            ; ADR
  je .fadr
  test al,3
  jnz .fbad
  sar rax,2
  mov ecx,edx
  and ecx,0x7C000000
  cmp ecx,0x14000000            ; B, BL
  je .f26
  mov ecx,edx
  and ecx,0x7E000000
  cmp ecx,0x36000000            ; TBZ, TBNZ
  je .f14
  cmp ecx,0x34000000            ; CBZ, CBNZ
  je .f19
  mov ecx,edx
  and ecx,0xFF000010
  cmp ecx,0x54000000            ; B.cond
  je .f19
  mov ecx,edx
  and ecx,0x3B000000
  cmp ecx,0x18000000            ; LDR literal
  je .f19
.fbad:
  stc
  ret
.f26:
  mov rcx,rax
  sar rcx,25
  inc rcx
  cmp rcx,1
  ja .fbad
  and eax,0x03FFFFFF
  and edx,0xFC000000
  or edx,eax
.fok:
  clc
  ret
.f19:
  mov rcx,rax
  sar rcx,18
  inc rcx
  cmp rcx,1
  ja .fbad
  and eax,0x7FFFF
  shl eax,5
  and edx,0xFF00001F
  or edx,eax
  clc
  ret
.f14:
  mov rcx,rax
  sar rcx,13
  inc rcx
  cmp rcx,1
  ja .fbad
  and eax,0x3FFF
  shl eax,5
  and edx,0xFFF8001F
  or edx,eax
  clc
  ret
.fadr:
  mov rcx,rax
  sar rcx,20
  inc rcx
  cmp rcx,1
  ja .fbad
  mov ecx,eax
  and ecx,3
  shl ecx,29
  shr eax,2
  and eax,0x7FFFF
  shl eax,5
  and edx,0x9F00001F
  or edx,ecx
  or edx,eax
  clc
  ret
%endif
.com:
  lodsb
  test al,al
  jz .eof
  cmp al,10
  jne .com
  jmp .tok
.str:
  mov dl,al
.sl:
  lodsb
  test al,al
  jz .unterminated
  cmp al,dl
  je .tok
  call .put
  cmp dl,"'"
  jne .sl
  xor eax,eax
  call .put
  jmp .sl
.def:
  call .ident
  test r14d,r14d
  jnz .tok
  push rcx
  call .find
  pop rcx
  jnc .dup
  cmp r15d,MAXLAB
  jae .many
  lea rax,[r15+r15*2]
  lea r8,[labs]
  lea r8,[r8+rax*8]
  mov [r8],rdi
  mov [r8+8],rcx
  mov [r8+16],r13
  inc r15d
  jmp .tok
.r32:
  call .ref
  jc .undef
  sub rax,r13
  sub rax,4
  mov ecx,4
  jmp .putn
.abs:
  call .ref
  jc .undef
  mov ecx,8
  jmp .putn
.r8:
  call .ref
  jc .undef
  sub rax,r13
  dec rax
  test r14d,r14d
  jz .r8ok
  movsx rdx,al
  cmp rdx,rax
  jne .far
.r8ok:
  mov ecx,1
.putn:
  call .put
  shr rax,8
  dec ecx
  jnz .putn
  jmp .tok
.eof:
  inc r14d
  cmp byte [xcheck],0           ; a part may use labels defined elsewhere: syntax check only
  jne .sized
  cmp r14d,2
  jb .pass
.sized:
  cmp r13,r12
  je .empty
  mov rax,r13
  sub rax,r12
  mov [xsize],rax
  clc
.out:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret
%macro asmerr 2
%1:
  call %%o
  db %2,0
%%o:
  pop rax
  jmp .err
%endmacro
%ifdef ARM
asmerr .badtok,'expected two hex digits or a token'
%else
asmerr .badtok,'expected two hex digits or a token (for assembly, the first word of the program must be asm)'
%endif
asmerr .unterminated,'unterminated string'
asmerr .dup,'duplicate label'
asmerr .many,'too many labels'
asmerr .undef,'undefined label'
asmerr .far,'!label out of rel8 range, use a rel32 form'
asmerr .empty,'no code'
asmerr .unal,'an 8-digit word must start at a multiple of 4 bytes: pad the data before it with 00'
asmerr .farw,'word@label: target out of range for this instruction, or not an instruction with a label field (B BL B.cond CBZ CBNZ TBZ TBNZ LDR-literal ADR)'
.full:
  pop rax                       ; .put's return address
  call .fullm
  db 'the program is larger than 4 MiB',0
.fullm:
  pop rax
.err:
  mov [xerrmsg],rax
  mov rsi,rbx
  stc
  jmp .out

.put:                           ; al -> [r13++], writing on the second pass only
  cmp r13,[aend]
  jae .full
  test r14d,r14d
  jz .pn
  mov [r13],al
.pn:
  inc r13
  ret
.ident:                         ; name at rsi -> rdi start, rcx length
  mov rdi,rsi
.il:
  mov al,[rsi]
  cmp al,' '
  jbe .ie
  cmp al,';'
  je .ie
  cmp al,','
  je .ie
  inc rsi
  jmp .il
.ie:
  mov rcx,rsi
  sub rcx,rdi
  ret
.ref:                           ; name at rsi -> rax address, CF if undefined (pass 2)
  call .ident
  call .find
  jnc .rr
  test r14d,r14d
  jnz .ru
  xor eax,eax
.rr:
  clc
  ret
.ru:
  stc
  ret
.find:                          ; rdi, rcx -> rax address, CF if absent
  xor edx,edx
  lea r8,[labs]
.fl:
  cmp edx,r15d
  jae .ru
  cmp [r8+8],rcx
  jne .fn
  push rsi
  push rdi
  push rcx
  mov rsi,[r8]
  repe cmpsb
  pop rcx
  pop rdi
  pop rsi
  je .ff
.fn:
  add r8,24
  inc edx
  jmp .fl
.ff:
  mov rax,[r8+16]
  clc
  ret

%ifdef ARM
  a64file "arm/exec.s"
%else
; Run [xbase] with faults and a deadline caught. -> [xhow] 0 returned, 1 fault, 2 timeout
%ifdef MARKS
mk_setup:                       ; where to draw the diagnostic squares
  mov qword [mkfb],0
  bs LocateProtocol,@g_gop,0,@gop
  test rax,rax
  jnz .r
  mov rax,[gop]
  mov rax,[rax+24]              ; mode
  mov rdx,[rax+24]
  mov [mkfb],rdx
  mov rax,[rax+8]               ; info
  mov eax,[rax+32]              ; pixels per scan line
  shl eax,2
  mov [mkstride],rax
.r: ret
mark:                           ; eax = square 0.., edx = colour; keeps every register and flag
  pushfq
  push rax
  push rcx
  push rdi
  push rsi
  cld
  mov rdi,[mkfb]
  test rdi,rdi
  jz .r
  push rax
  movzx eax,al
  imul eax,24*4
  add eax,16*4
  add rdi,rax
  pop rax
  movzx eax,ah                  ; row
  imul eax,24
  add eax,16
  imul rax,[mkstride]
  add rdi,rax
  mov esi,16
.row:
  push rdi
  mov ecx,16
  mov eax,edx
  rep stosd
  pop rdi
  add rdi,[mkstride]
  dec esi
  jnz .row
.r:
  pop rsi
  pop rdi
  pop rcx
  pop rax
  popfq
  ret
mkbits:                         ; ah = row, rdx = value, ecx = bits: white 1, dark grey 0, high bit first
  push rax
  push rcx
  push rdx
  push rsi
  mov rsi,rdx
  mov al,0
.b:
  test ecx,ecx
  jz .d
  dec ecx
  mov edx,0x00303030
  bt rsi,rcx
  jnc .z
  mov edx,0x00FFFFFF
.z:
  call mark
  inc al
  jmp .b
.d:
  pop rsi
  pop rdx
  pop rcx
  pop rax
  ret
%endif
%ifndef ARM
irq_done:                       ; a program died in, or on the way into, an interrupt: tell the interrupt
  mov ecx,0x1B                  ; controller it is over, or it holds back the clock's from now on. IF off
  rdmsr
  bt eax,11
  jnc .r                        ; off
  shl rdx,32
  mov rsi,rax
  or rsi,rdx
  and rsi,-4096
  mov r8d,eax
  mov edi,16                    ; one of each priority at most
.l:
  xor edx,edx
  mov ecx,0x810                 ; what is in service, 8 words
.w:
  bt r8d,10                     ; as MSRs, or as memory
  jnc .mem
  push rdx
  rdmsr
  pop rdx
  jmp .got
.mem:
  mov eax,ecx
  and eax,15
  shl eax,4
  mov eax,[rsi+rax+0x100]
.got:
  or edx,eax
  inc ecx
  cmp ecx,0x818
  jb .w
  test edx,edx
  jz .r
  bt r8d,10
  jnc .meme
  xor eax,eax
  xor edx,edx
  mov ecx,0x80B
  wrmsr
  jmp .n
.meme:
  mov dword [rsi+0xB0],0
.n:
  dec edi
  jnz .l
.r: ret
%endif
idt_build:                      ; our table: the firmware's, every present gate through our stubs. Interrupts off
  sidt [oidt]
  lea rsi,[idt]
  mov rdi,rsi
  xor eax,eax
  mov ecx,512
  rep stosq
  mov rdi,rsi
  mov rsi,[oidt+2]
  movzx ecx,word [oidt]
  inc ecx
  mov edx,4096
  cmp ecx,edx
  cmova ecx,edx
  rep movsb
  ; point every present gate at our stubs, remember where it went
  lea rdi,[idt]
  lea rsi,[stubs]
  lea r8,[origs]
  mov ecx,256
.g:
  test byte [rdi+5],0x80
  jz .gn
  mov eax,[rdi+8]
  shl rax,16
  mov ax,[rdi+6]
  shl rax,16
  mov ax,[rdi]
  mov [r8],rax
  mov rax,rsi
  mov [rdi],ax
  shr rax,16
  mov [rdi+6],ax
  shr rax,16
  mov [rdi+8],eax
.gn:
  add rdi,16
  add rsi,16
  add r8,8
  dec ecx
  jnz .g
  mov word [nidt],4095
  lea rax,[idt]
  mov [nidt+2],rax
  ret

xrun:
  push rbx
  push rbp
  push rsi
  push rdi
  push r12
  push r13
  push r14
  push r15
  lea rdi,[outbuf]
  xor eax,eax
  mov ecx,OUT_SIZE/8
  rep stosq
  mov [xhow],rax
  mov [xkill],rax
  mov [xstop],rax
%ifndef ARM
  call ask_start
  xor eax,eax
%endif
%ifndef ARM                     ; ARM: programs run on the firmware's stack
  mov rdi,[pstk]
  mov ecx,PSTK_SIZE/8
  rep stosq
  mov [xcalled],al              ; the registers it starts with are set below
%endif
%ifdef ARM                      ; programs here can mask interrupts: a watchdog as backstop.
  mov rax,[secs]                ; On x86 the protected core refuses cli, and arming the
  test rax,rax                  ; watchdog on a Mac left its Wi-Fi dead after test runs
  jz .nodog
  add rax,30
  bs SetWatchdogTimer,rax,0x10000,0,0
.nodog:
%endif
  call prot_build
%ifndef ARM
  call lim_build
%endif
%ifdef MARKS
  cmp byte [noprot],0
  je .pk
  mov byte [xprot],0
.pk:
  call mk_setup
  xor eax,eax
  mov edx,0x000000FF            ; square 1 blue: protected run starting (white: unprotected)
  cmp byte [xprot],0
  jne .pb
  mov edx,0x00FFFFFF
.pb:
  call mark
%endif
  call fc_apart                 ; an open fumefs is closed if nothing keeps this program from it
  cli
  call idt_build

  rdtsc
  shl rdx,32
  lea rbx,[rax+rdx]
  mov rax,[secs]
  mul qword [tschz]
  add rax,rbx
  cmp qword [secs],0
  jne .dl
  or rax,-1
.dl:
  mov [xdeadline],rax
  mov rbx,rax
  mov rax,[tschz]
  lea rax,[rax+rax*2]           ; firmware calls get 3 s more before they are cut off too
  add rax,rbx
  cmovc rax,rbx                 ; no limit stays no limit
  mov [xdead2],rax
  mov [xrsp0],rsp
  and rsp,-16
  mov [xrsp2],rsp
  mov byte [xactive],1
  mov byte [xown],0
  call prot_enter
  lidt [nidt]
  mov rsp,[pstktop]
  sti
  mov rcx,[IMG]
  lea rdx,[ptab]
  lea r8,[outbuf]
  mov r9d,OUT_SIZE
  lea r10,[svct]
  mov rax,cr4
  mov [oscr4],rax
  sub rsp,32
%ifdef MARKS
  mov eax,1
  mov edx,0x0000FF00            ; square 2 green: about to enter the program
  call mark
  mov rcx,[IMG]
  lea rdx,[ptab]
%endif
  fxrstor [fxclean]             ; and nothing of ours in the registers it is not told about
  bt dword [oscr4],18           ; the upper halves of the ymm registers, where they are in use
  jnc .noavx
  push rcx
  push rdx
  xor ecx,ecx
  xgetbv
  pop rdx
  pop rcx
  test al,4
  jz .noavx
  db 0xC5,0xFC,0x77             ; vzeroall
.noavx:
  xor eax,eax
  xor ebx,ebx
  xor ebp,ebp
  xor esi,esi
  xor edi,edi
  xor r11d,r11d
  xor r12d,r12d
  xor r13d,r13d
  xor r14d,r14d
  xor r15d,r15d
  call [xbase]
xreturn:
  mov [xregs],rax
xabort:                         ; every way out of a program leads here
  cli
  cld
%ifdef MARKS
  mov eax,4
  mov edx,0x00FF0000            ; square 5 red: back in fumeos
  call mark
  mov eax,0x0200                ; row 3: the last fault's vector
  mov rdx,[mkvec]
  mov ecx,8
  call mkbits
  mov eax,0x0300                ; row 4: where it was, low 32 bits
  mov rdx,[mkrip]
  mov ecx,32
  call mkbits
  mov eax,0x0400                ; row 5: how the run ended (1 fault, 2 time, 3 Ctrl+Q)
  movzx edx,byte [xhow]
  mov ecx,4
  call mkbits
  mov eax,0x0500                ; row 6: the firmware's task register
  movzx edx,word [otr]
  mov ecx,16
  call mkbits
  mov eax,0x0600                ; row 7: the fault's place inside fumeos, all ones if outside
  mov rdx,[mkrip]
  lea rcx,[image]
  sub rdx,rcx
  cmp rdx,image_size
  jb .mkin
  mov edx,0xFFFF
.mkin:
  mov ecx,16
  call mkbits
%endif
  mov byte [xactive],0
  cmp byte [xprot],0
  je .stack
  mov rax,[kroot]               ; a fault may bring us here still in the program's map,
  mov cr3,rax                   ; where our own stack is read-only
.stack:
  mov rsp,[xrsp2]
  call prot_leave
%ifdef MARKS
  mov eax,0x0100
  mov edx,0x0000FFFF
  call mark
%endif
  lidt [oidt]
%ifndef ARM
%ifndef NOEOI                   ; tests: without it, the clock stops
  call irq_done
%endif
%endif
  fninit
  mov dword [evidx],0x1F80
  ldmxcsr [evidx]
%ifdef MARKS
  mov eax,0x0101
  mov edx,0x0000FFFF
  call mark
%endif
  bs RaiseTPL,31                ; whatever level it died at, come back to application level
  bs RestoreTPL,4
%ifdef MARKS
  mov eax,0x0102
  mov edx,0x0000FFFF
  call mark
%endif
  sti
  bs SetWatchdogTimer,0,0,0,0
%ifndef ARM
  call stm_done
  call lim_end
  cmp byte [gt_on],0            ; our own console: draw it again over whatever the program left
  je .ccx
  call gt_after
  jmp .cc
.ccx:
%endif
  cmp qword [ccp],0             ; a program may have put a Mac's screen in graphics mode: text again
  je .cc
  proto CCSetMode,[ccp],0
.cc:
%ifdef MARKS
  mov eax,0x0103
  mov edx,0x0000FFFF
  call mark
%endif
  mov rsp,[xrsp0]
  pop r15
  pop r14
  pop r13
  pop r12
  pop rdi
  pop rsi
  pop rbp
  pop rbx
  ret
%endif
