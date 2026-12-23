; ---- the assembler: a subset of NASM (docs/assembler.md), to the same bytes ----
; Reads as many times as it takes: jumps start short and grow until nothing moves, as NASM's do; then once more
; to write. Knows what fumeos's own source needs, and what programs usually need. No macros yet.
; In: [as_src] zero-terminated source, [as_out] where to, [as_room] bytes there, [as_base] the address it will run
; at, [as_mem] AS_MEM bytes of room for labels, [as_chk] 1: labels may be missing (a part). [as_inc]: for incbin,
; or 0: rdi = name, ecx = its length -> rsi, rcx = the file, CF if there is none.
; A program (base not 0) may have sections: .text, and .data and .bss as one behind it, on a page of its own.
; Out: rax = length, [as_tend] = that of .text. Or CF: [as_msg] what is wrong, rsi where.
; While it works: r13 = where in the source; the rest of the state is in as_*.
AS_SYMS equ 32768
AS_REC  equ 48
AS_HASH equ 16384
AS_MEM  equ AS_SYMS*AS_REC+AS_HASH*4
; a label: name 0, its length 8, the length of the label before the dot 12, that label 16, value 24, addresses in it 32 (1: it moves with the program),
; the pass that defined it 36, hash 40, next with this hash 44
; an operand
O_T   equ 0                     ; what: 1 register, 2 memory, 3 number, 4 xmm, 5 segment, 6 cr, 7 dr, 8 x87
O_S   equ 1                     ; bytes, 0 = not said
O_R   equ 2                     ; register
O_F   equ 3                     ; 1 ah..bh, 2 spl..dil, 4 strict, 8 short, 16 near
O_B   equ 4                     ; memory: base, index (0xFF: none), scale, 1 = relative to rip
O_I   equ 5
O_C   equ 6
O_M   equ 7
O_V   equ 8                     ; number or displacement
O_A   equ 16                    ; addresses in it
O_U   equ 17                    ; 1: not known yet
O_G   equ 18                    ; segment prefix
O_LEN equ 24

%macro aerr 1                   ; does not come back
  call %%o
  db %1,0
%%o:
  pop rax
  jmp as_fail
%endmacro

as_run:
  push rbx
  push rbp
  push rdi
  push r12
  push r13
  push r14
  push r15
  mov [as_sp],rsp
  mov rdi,[as_mem]
  add rdi,AS_SYMS*AS_REC
  or eax,-1
  mov ecx,AS_HASH
  rep stosd
  xor eax,eax
  mov [as_nsym],eax
  mov [as_pass],eax
  mov [as_dstart],rax
  mov [as_final],al
.pass:
  inc dword [as_pass]
  call as_once
  cmp byte [as_final],0
  jne .done
  cmp dword [as_pass],2
  jb .pass
  cmp byte [as_chk],0
  jne .done
  cmp dword [as_pass],200
  jae .never
  cmp byte [as_moved],0
  jne .pass
  mov byte [as_final],1
  jmp .pass
.never:
  aerr 'the sizes never settle'
.done:
  mov rax,[as_pos]
  clc
.out:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rdi
  pop rbp
  pop rbx
  ret
as_fail:                        ; rax = message
  mov [as_msg],rax
  mov rsi,r13
  mov rsp,[as_sp]
  stc
  jmp as_run.out

as_once:
  xor eax,eax
  mov [as_pos],rax
  mov [as_moved],al
  mov [as_abs],al
  mov byte [as_rel],1
  mov [as_scn],eax
  mov [as_sec],al
  mov [as_dused],al
  mov rax,[as_dstart]
  mov [as_opos],rax
  mov r13,[as_src]
.l:
  call as_line
.com:                           ; and past a comment
  mov al,[r13]
  test al,al
  jz .r
  inc r13
  cmp al,10
  jne .com
  jmp .l
.r:
  call as_text
  mov rax,[as_pos]
  mov [as_tend],rax
  cmp byte [as_dused],0
  je .d
  add rax,4095
  and rax,-4096
  cmp rax,[as_dstart]
  je .end
  mov [as_dstart],rax
  mov byte [as_moved],1
.end:
  mov rax,[as_opos]
  mov [as_pos],rax
.d: ret

; ---- one line ----
as_line:
  mov rax,[as_pos]
  mov [as_here],rax
  call as_ws
  jz .r
  cmp al,'['                    ; [section .bss] and its like, from NASM's own preprocessor
  je .bracket
  cmp al,'%'
  je .macro
  call as_id
  jc .what
  mov [as_idp],rdi
  mov [as_idn],ecx
  call as_ws
  cmp al,':'
  je .label
  mov rdi,[as_idp]
  mov ecx,[as_idn]
  call as_find
  jnc as_do
  call as_ws                    ; a label without a colon, if something follows that makes it one
  jz .un
  push r13
  call as_id
  jc .un
  call as_low
  mov rcx,'equ'
  cmp rax,rcx
  je .equ
  call as_lookup
  jc .un
  pop r13
  call as_here_def
  jmp as_line
.equ:
  add rsp,8
  mov rax,[as_idp]
  mov [as_eqp],rax
  mov eax,[as_idn]
  mov [as_eqn],eax
  call as_num
  mov r8,rax
  mov r9,rdx
  mov rdi,[as_eqp]
  mov ecx,[as_eqn]
  call as_def
  jmp as_end
.label:
  inc r13
  call as_here_def
  jmp as_line
.bracket:
  inc r13
  call as_id
  jc .skip
  call as_low
  mov rcx,'section'
  cmp rax,rcx
  je as_h_section
.skip:
  call as_ws
  jz .r
  inc r13
  jmp .skip
.r: ret
.un:
  mov r13,[as_idp]
  aerr 'unknown instruction (AVX and rare ones: write the bytes with db)'
.what:
  aerr 'expected a label or an instruction'
.macro:
  aerr '% commands (macros) are not known here'

as_here_def:                    ; the name in as_idp is this place
  mov rdi,[as_idp]
  mov ecx,[as_idn]
  mov r8,[as_pos]
  mov r9d,1
  cmp byte [as_abs],0
  je .d
  mov r8,[as_apos]
  movzx r9d,byte [as_aa]
.d:
  call as_def
  mov rdi,[as_idp]
  cmp byte [rdi],'.'
  je .r
  mov [as_scp],rdi
  mov eax,[as_idn]
  mov [as_scn],eax
.r: ret

as_do:                          ; rbx = its row
  mov [as_row],rbx
  movzx eax,byte [rbx+11]
  lea rcx,[as_jump]
  movsxd rax,dword [rcx+rax*4]
  add rax,rcx
  jmp rax

as_end:                         ; nothing more on this line
  call as_ws
  jnz .bad
  ret
.bad:
  aerr 'something is left over at the end of the line'

; ---- reading ----
as_ws:                          ; blanks skipped: al = what is there, 0 (ZF) at the end of the line
  mov al,[r13]
  cmp al,' '
  je .n
  cmp al,9
  je .n
  cmp al,13
  je .n
  cmp al,10
  je .e
  cmp al,';'
  je .e
  test al,al
  ret
.n:
  inc r13
  jmp as_ws
.e:
  xor eax,eax
  ret

as_isid:                        ; al: may it be in a name? CF if not
  cmp al,'0'
  jb .low
  cmp al,'9'
  jbe .y
as_isid1:                       ; and at the beginning of one?
  cmp al,'?'
  jb as_isid.dot
  cmp al,'Z'
  jbe as_isid.y                 ; ? @ A..Z
  cmp al,'_'
  je as_isid.y
  cmp al,'a'
  jb as_isid.n
  cmp al,'z'
  jbe as_isid.y
  jmp as_isid.n
as_isid.low:
  cmp al,'$'
  je as_isid.y
  cmp al,'#'
  je as_isid.y
as_isid.dot:
  cmp al,'.'
  je as_isid.y
as_isid.n:
  stc
  ret
as_isid.y:
  clc
  ret

as_id:                          ; a name at r13 -> rdi, ecx; r13 after it. CF if there is none
  mov al,[r13]
  call as_isid1
  jc .r
  mov rdi,r13
.l:
  inc r13
  mov al,[r13]
  call as_isid
  jnc .l
  mov rcx,r13
  sub rcx,rdi
  clc
.r: ret

as_low:                         ; name rdi, ecx -> rax, rdx: in small letters, zeros after it. 0 if it is too long
  xor eax,eax
  mov [as_key],rax
  mov [as_key+8],rax
  cmp ecx,15
  ja .r
  xor edx,edx
.l:
  mov al,[rdi+rdx]
  cmp al,'A'
  jb .p
  cmp al,'Z'
  ja .p
  or al,0x20
.p:
  lea r8,[as_key]
  mov [r8+rdx],al
  inc edx
  cmp edx,ecx
  jb .l
.r:
  mov rax,[as_key]
  mov rdx,[as_key+8]
  ret

as_find:                        ; name rdi, ecx -> rbx = the row of that instruction. CF if there is none
  call as_low
as_lookup:                      ; [as_key]
  mov rax,[as_key]
  mov edx,[as_key+8]
  lea rbx,[as_table]
.l:
  cmp rax,[rbx]
  je .m
.n:
  add rbx,16
  cmp byte [rbx],0
  jne .l
  stc
  ret
.m:
  mov ecx,[rbx+8]
  and ecx,0xFFFFFF
  cmp ecx,edx
  jne .n
  clc
  ret

as_reg:                         ; [as_key] -> al = type, ah = bytes, dl = number, dh = O_F. CF if it is no register
  mov rax,[as_key]
  mov rcx,rax
  shr rcx,40
  jnz .no
  lea r8,[as_regs]
.l:
  mov rcx,[r8]
  mov rdx,rcx
  shl rcx,24
  shr rcx,24
  jz .no
  cmp rcx,rax
  je .y
  add r8,8
  jmp .l
.y:
  shr rdx,40
  mov eax,edx
  and eax,0xFFFF
  shr edx,16
  mov ecx,edx
  shr ecx,4
  and edx,15
  shl ecx,8
  or edx,ecx
  clc
  ret
.no:
  stc
  ret

; ---- labels ----
as_sym:                         ; name rdi, ecx -> rbx = its record, a new one if need be
  mov r8,rdi                    ; r8, r9d: the label before the dot. rdi, ecx: the rest
  xor r9d,r9d
  cmp byte [rdi],'.'
  jne .global
  cmp ecx,1
  je .split
  cmp byte [rdi+1],'.'
  je .split                     ; ..@name belongs to nothing
  mov r8,[as_scp]
  mov r9d,[as_scn]
  jmp .split
.global:
  xor edx,edx
.d:
  cmp byte [rdi+rdx],'.'
  je .has
  inc edx
  cmp edx,ecx
  jb .d
  jmp .split
.has:
  mov r9d,edx
  add rdi,rdx
  sub ecx,edx
.split:
  mov eax,2166136261
  xor edx,edx
.h1:
  cmp edx,r9d
  jae .h2
  movzx r10d,byte [r8+rdx]
  xor eax,r10d
  imul eax,eax,16777619
  inc edx
  jmp .h1
.h2:
  xor edx,edx
.h3:
  movzx r10d,byte [rdi+rdx]
  xor eax,r10d
  imul eax,eax,16777619
  inc edx
  cmp edx,ecx
  jb .h3
  mov r10d,eax
  shr eax,15
  xor eax,r10d
  and eax,AS_HASH-1
  mov r11,[as_mem]
  add r11,AS_SYMS*AS_REC
  lea r11,[r11+rax*4]
  mov eax,[r11]
.find:
  cmp eax,-1
  je .new
  imul ebx,eax,AS_REC
  add rbx,[as_mem]
  cmp [rbx+40],r10d
  jne .next
  cmp [rbx+8],ecx
  jne .next
  cmp [rbx+12],r9d
  jne .next
  push rsi
  push rdi
  push rcx
  mov rsi,[rbx]
  repe cmpsb
  jne .no
  mov ecx,r9d
  mov rsi,[rbx+16]
  mov rdi,r8
  cmp ecx,ecx
  repe cmpsb
.no:
  pop rcx
  pop rdi
  pop rsi
  je .r
.next:
  mov eax,[rbx+44]
  jmp .find
.new:
  mov eax,[as_nsym]
  cmp eax,AS_SYMS
  jae .full
  inc dword [as_nsym]
  imul ebx,eax,AS_REC
  add rbx,[as_mem]
  mov [rbx],rdi
  mov [rbx+8],ecx
  mov [rbx+12],r9d
  mov [rbx+16],r8
  mov [rbx+40],r10d
  mov ecx,[r11]
  mov [rbx+44],ecx
  mov [r11],eax
  xor eax,eax
  mov [rbx+24],rax
  mov [rbx+32],rax
.r: ret
.full:
  aerr 'too many labels'

as_def:                         ; name rdi, ecx = r8; r9: as as_expr gives it
  push r8
  push r9
  call as_sym
  pop r9
  pop r8
  mov eax,[as_pass]
  cmp [rbx+36],eax
  je .twice
  test r9d,0x100
  jnz .r                        ; from something not known yet
  mov rcx,r9
  shr rcx,16
  jnz .reg
  movsx r9d,r9b
  cmp dword [rbx+36],0
  je .move
  cmp [rbx+24],r8
  jne .move
  cmp [rbx+32],r9d
  je .same
.move:
  mov byte [as_moved],1
  cmp byte [as_final],0
  jne .phase
.same:
  mov [rbx+24],r8
  mov [rbx+32],r9d
  mov [rbx+36],eax
.r: ret
.twice:
  mov r13,[as_idp]
  aerr 'a label of this name exists already'
.reg:
  aerr 'a register is no value for equ'
.phase:
  aerr 'a label moved in the last pass'

; ---- expressions ----
; rax = the number. rdx: byte 0 how many addresses are in it (label 1, label-label 0), bit 8 not known yet,
; bytes 2-3 a register (number+1, 0x80 if multiplied) and its factor, bytes 4-5 a second one
as_num:                         ; an expression without registers
  call as_expr
  mov rcx,rdx
  shr rcx,16
  jnz .reg
  ret
.reg:
  aerr 'a number is expected here, not a register'

as_expr:
  xor ecx,ecx
as_prec:                        ; ecx = only operators that bind closer than this
  push rbx
  push r12
  push r14
  push r15
  mov ebx,ecx
  call as_unary
  mov r14,rax
  mov r15,rdx
.l:
  call as_ws
  jz .done
  mov ax,[r13]
  xor edx,edx
  mov ecx,1
  cmp al,'|'
  je .op
  inc ecx
  cmp al,'^'
  je .op
  inc ecx
  cmp al,'&'
  je .op
  inc ecx
  cmp ax,'<<'
  je .op2
  cmp ax,'>>'
  je .op2
  inc ecx
  cmp al,'+'
  je .op
  cmp al,'-'
  je .op
  inc ecx
  cmp al,'*'
  je .op
  cmp ax,'//'
  je .sdiv
  cmp al,'/'
  je .op
  cmp ax,'%%'
  je .smod
  cmp al,'%'
  je .op
.done:
  mov rax,r14
  mov rdx,r15
  pop r15
  pop r14
  pop r12
  pop rbx
  ret
.sdiv:
  mov al,'d'
  jmp .op2
.smod:
  mov al,'m'
.op2:
  inc edx
.op:
  cmp ecx,ebx
  jbe .done
  lea r13,[r13+rdx+1]
  movzx r12d,al
  call as_prec
  mov ecx,r12d
  call as_bin
  jmp .l

as_bin:                         ; r14, r15 = r14, r15 (operator ecx) rax, rdx
  mov r8,r15
  or r8,rdx
  and r8d,0x100
  jz .known
  or r15,r8                     ; not known yet: so neither is what kind of number it is
  xor r15b,r15b
  xor dl,dl
.known:
  cmp ecx,'+'
  je .add
  cmp ecx,'-'
  je .sub
  cmp ecx,'*'
  je .mul
  mov r8,r15
  or r8,rdx
  and r8,~0x100
  jnz .plain
  mov r8,rax
  mov rax,r14
  cmp ecx,'|'
  je .or
  cmp ecx,'^'
  je .xor
  cmp ecx,'&'
  je .and
  cmp ecx,'<'
  je .shl
  cmp ecx,'>'
  je .shr
  test r8,r8
  jz .zero
  xor edx,edx
  cmp ecx,'d'
  je .sdiv
  cmp ecx,'m'
  je .smod
  div r8
  cmp ecx,'/'
  je .set
  mov rax,rdx
.set:
  mov r14,rax
  ret
.sdiv:
  cqo
  idiv r8
  jmp .set
.smod:
  cqo
  idiv r8
  mov rax,rdx
  jmp .set
.or:
  or r14,r8
  ret
.xor:
  xor r14,r8
  ret
.and:
  and r14,r8
  ret
.shl:
  mov ecx,r8d
  cmp r8,63
  ja .out
  shl r14,cl
  ret
.shr:
  mov ecx,r8d
  cmp r8,63
  ja .out
  shr r14,cl
  ret
.out:
  xor r14d,r14d
  ret
.zero:
  test r15d,0x100
  jz .divz
  xor r14d,r14d
  ret
.add:
  add r14,rax
  add r15b,dl
  shr rdx,16
.regs:
  test edx,edx
  jz .r
  mov eax,edx                   ; one register of the right side
  and eax,0xFFFF
  shr edx,16
  mov rcx,r15
  shr rcx,16
  jz .first
  mov r8d,eax
  xor r8d,ecx
  test r8b,0x7F
  jz .same1
  shr ecx,16
  jz .second
  mov r8d,eax
  xor r8d,ecx
  test r8b,0x7F
  jnz .three
  mov cl,16
  jmp .fac
.same1:
  xor ecx,ecx
.fac:                           ; the same register again: its factors add up
  shr eax,8
  add ecx,24
  shl rax,cl
  add r15,rax
  jmp .regs
.first:
  shl rax,16
  or r15,rax
  jmp .regs
.second:
  shl rax,32
  or r15,rax
  jmp .regs
.sub:
  sub r14,rax
  sub r15b,dl
  shr rdx,16
  jnz .minus
.r: ret
.mul:
  mov r8,rdx
  and r8,~0x100
  jz .right
  mov r8,r15                    ; the number is on the left
  and r8,~0x100
  jnz .plain
  xchg rax,r14
  or rdx,r15
  mov r15,rdx
.right:                         ; r15 may have registers or addresses, times rax
  imul r14,rax
  mov rcx,r15
  shr rcx,16
  jz .noreg
  cmp rax,9
  ja .factor
  mov ecx,eax
  mov rdx,r15
  shr rdx,24
  movzx edx,dl
  imul edx,ecx
  mov r8,r15
  shr r8,40
  movzx r8d,r8b
  imul r8d,ecx
  shl rdx,24
  shl r8,40
  or rdx,r8
  mov r8,0xFFFF00FF00FFFFFF
  and r15,r8
  or r15,rdx
  or r15,0x800000
.noreg:
  test r15b,r15b
  jz .r
  cmp rax,1
  je .r
  test rax,rax
  jnz .plain
  xor r15b,r15b
  ret
.plain:
  aerr 'this works with plain numbers only, not with an address or a register'
.divz:
  aerr 'division by zero'
.three:
  aerr 'at most two registers in an address'
.minus:
  aerr 'a register cannot be subtracted'
.factor:
  aerr 'a register can be multiplied by 1, 2, 4 or 8 (or 3, 5, 9)'

as_unary:
  call as_ws
  jz .none
  cmp al,'-'
  je .neg
  cmp al,'+'
  je .pos
  cmp al,'~'
  je .not
  cmp al,'('
  je .par
  cmp al,'$'
  je .here
  cmp al,"'"
  je .str
  cmp al,'"'
  je .str
  cmp al,'`'
  je .str
  cmp al,'0'
  jb .n
  cmp al,'9'
  jbe as_number
.n:
  call as_id
  jc .none
  call as_low
  call as_reg
  jnc .reg
  mov rax,[as_key]
  mov rcx,'__float3'            ; __float32__(1.5), with ? too
  cmp rax,rcx
  je .f4
  mov rcx,'__float6'
  cmp rax,rcx
  je .f8
  mov rcx,'__?float'
  cmp rax,rcx
  jne .sym
  cmp byte [as_key+8],'3'
  je .f4
.f8:
  mov ecx,8
  jmp .float
.f4:
  mov ecx,4
.float:
  push qword [as_fs]
  mov [as_fs],rcx
  call as_ws
  cmp al,'('
  jne .none
  call as_unary.par
  pop qword [as_fs]
  ret
.sym:
  push rbx
  mov rcx,r13
  sub rcx,rdi
  call as_sym
  cmp dword [rbx+36],0
  je .undef
  mov rax,[rbx+24]
  movzx edx,byte [rbx+32]
  pop rbx
  ret
.undef:
  cmp dword [as_pass],1
  je .unk
  cmp byte [as_chk],0
  je .undefd
.unk:
  mov byte [as_moved],1
  xor eax,eax
  mov edx,0x100
  pop rbx
  ret
.undefd:
  mov r13,rdi
  aerr 'undefined label'
.reg:
  cmp ax,0x0801
  jne .reg64
  movzx edx,dl
  inc edx
  shl edx,16
  or edx,1<<24
  xor eax,eax
  ret
.reg64:
  aerr 'only 64-bit general registers can be part of an address or a sum'
.neg:
  inc r13
  mov byte [as_isf],0
  call as_unary
  mov rcx,rdx
  shr rcx,16
  jnz as_bin.minus
  cmp byte [as_isf],0
  jne .fneg
  neg rax
  neg dl
  ret
.fneg:
  mov byte [as_isf],0
  mov rcx,1<<63
  cmp qword [as_fs],8
  je .sign
  mov ecx,1<<31
.sign:
  xor rax,rcx
  ret
.pos:
  inc r13
  jmp as_unary
.not:
  inc r13
  call as_unary
  mov rcx,rdx
  and rcx,~0x100
  jnz as_bin.plain
  not rax
  ret
.par:
  inc r13
  call as_expr
  push rax
  call as_ws
  cmp al,')'
  jne .close
  inc r13
  pop rax
  ret
.close:
  aerr 'a ) is missing'
.here:
  inc r13
  mov edx,1
  cmp byte [r13],'$'
  je .start
  mov rax,[as_here]
  cmp byte [as_abs],0
  je .r
  mov rax,[as_apos]
  movzx edx,byte [as_aa]
.r: ret
.start:
  inc r13
  xor eax,eax
  cmp [as_sec],al
  je .r
  mov rax,[as_dstart]
  ret
.str:                           ; 'abcd' as a number: the first letter lowest
  push rbx
  push r12
  xor ebx,ebx
  xor r12d,r12d
  call as_str
.sc:
  call as_sch
  jc .se
  cmp r12d,64
  jae .long
  movzx eax,al
  mov ecx,r12d
  shl rax,cl
  or rbx,rax
  add r12d,8
  jmp .sc
.se:
  mov rax,rbx
  xor edx,edx
  pop r12
  pop rbx
  ret
.long:
  aerr 'a string longer than 8 bytes is no number'
.none:
  aerr 'a value is expected here'

as_number:                      ; 123, 0x7F, 7Fh, 0b101, 1_000; with a point a float, of [as_fs] bytes
  mov rdi,r13                   ; how far does it go, and is there a point?
  xor r9d,r9d
.scan:
  mov al,[r13]
  cmp al,'.'
  jne .nop
  mov r9d,1
.nop:
  cmp al,'$'
  je .se
  cmp al,'@'
  je .se
  cmp al,'?'
  je .se
  cmp al,'#'
  je .se
  call as_isid
  jc .se
  inc r13
  jmp .scan
.se:
  test r9d,r9d
  jnz as_float
  mov ecx,10
  mov rsi,rdi
  mov r8,r13
  mov ax,[rdi]
  or ah,0x20
  cmp ax,'0x'
  je .hex2
  cmp ax,'0b'
  je .bin2
  mov al,[r8-1]
  or al,0x20
  cmp al,'h'
  je .hexh
  cmp al,'b'
  jne .conv
  mov ecx,2
  dec r8
  jmp .conv
.hexh:
  mov ecx,16
  dec r8
  jmp .conv
.hex2:
  mov ecx,16
  add rsi,2
  jmp .conv
.bin2:
  lea rax,[rdi+2]               ; 0b1h would be hexadecimal; nobody writes that
  mov rsi,rax
  mov ecx,2
.conv:
  cmp rsi,r8
  jae .bad
  xor eax,eax
.d:
  movzx edx,byte [rsi]
  inc rsi
  cmp dl,'_'
  je .next
  sub edx,'0'
  cmp edx,9
  jbe .dig
  or edx,0x20
  sub edx,'a'-'0'
  cmp edx,5
  ja .bad
  add edx,10
.dig:
  cmp edx,ecx
  jae .bad
  push rdx
  mul rcx
  test rdx,rdx
  pop rdx
  jnz .big
  add rax,rdx
  jc .big
.next:
  cmp rsi,r8
  jb .d
  xor edx,edx
  ret
.bad:
  cmp edx,14                    ; 1e10
  jne .nan
  cmp ecx,10
  jne .nan
  cmp qword [as_fs],0
  jne as_float
.nan:
  mov r13,rdi
  aerr 'not a number'
.big:
  mov r13,rdi
  aerr 'the number has more than 64 bits'

as_float:                       ; rdi = its start: digits . digits [e [-+] digits]. Right to the last bit up to 15 digits
  mov r13,rdi
  xor eax,eax                   ; the digits
  xor ecx,ecx                   ; digits after the point, minus the exponent
  xor r8d,r8d                   ; after the point?
.l:
  movzx edx,byte [r13]
  cmp dl,'_'
  je .n
  cmp dl,'.'
  je .point
  sub edx,'0'
  cmp edx,9
  ja .e
  mov r9,100000000000000000
  cmp rax,r9
  jae .drop
  lea rax,[rax+rax*4]
  lea rax,[rdx+rax*2]
  add ecx,r8d
  jmp .n
.drop:                          ; more digits than count
  dec ecx
  add ecx,r8d
  jmp .n
.point:
  mov r8d,1
.n:
  inc r13
  jmp .l
.e:
  mov byte [as_isf],1
  cvtsi2sd xmm0,rax
  mov al,[r13]
  or al,0x20
  cmp al,'e'
  jne .scale
  inc r13
  xor r8d,r8d
  xor r9d,r9d
  mov al,[r13]
  cmp al,'-'
  jne .plus
  inc r8d
  inc r13
  jmp .ed
.plus:
  cmp al,'+'
  jne .ed
  inc r13
.ed:
  movzx edx,byte [r13]
  sub edx,'0'
  cmp edx,9
  ja .edone
  imul r9d,r9d,10
  add r9d,edx
  cmp r9d,400
  ja .range
  inc r13
  jmp .ed
.edone:
  test r8d,r8d
  jz .epos
  add ecx,r9d
  jmp .scale
.epos:
  sub ecx,r9d
.scale:
  mov eax,10
  cvtsi2sd xmm1,rax
  mov eax,1
  cvtsi2sd xmm2,rax             ; 10 to the power of |ecx|
  mov edx,ecx
  test ecx,ecx
  jns .pow
  neg ecx
.pow:
  test ecx,ecx
  jz .apply
  test ecx,1
  jz .sq
  mulsd xmm2,xmm1
.sq:
  mulsd xmm1,xmm1
  shr ecx,1
  jmp .pow
.apply:
  test edx,edx
  js .times
  divsd xmm0,xmm2
  jmp .got
.times:
  mulsd xmm0,xmm2
.got:
  xor edx,edx
  cmp qword [as_fs],8
  je .f8
  cmp qword [as_fs],4
  jne .where
  cvtsd2ss xmm0,xmm0
  movd eax,xmm0
  ret
.f8:
  movq rax,xmm0
  ret
.where:
  mov r13,rdi
  aerr 'a number with a point: only in dd and dq, or as __float32__(1.5)'
.range:
  aerr 'the exponent is too large'

; ---- strings ----
as_str:                         ; at a quote: the text comes from as_sch
  mov al,[r13]
  mov [as_q],al
  inc r13
  ret
as_sch:                         ; -> al, the next byte of it. CF at its end, r13 then after the quote. Keeps the rest
  mov al,[r13]
  cmp al,10
  je .un
  test al,al
  jz .un
  inc r13
  cmp al,[as_q]
  je .end
  cmp al,'\'
  jne .y
  cmp byte [as_q],'`'
  jne .y
  mov al,[r13]
  inc r13
  cmp al,'n'
  je .nl
  cmp al,'r'
  je .cr
  cmp al,'t'
  je .tab
  cmp al,'0'
  je .nul
  cmp al,'e'
  je .esc
  cmp al,'x'
  jne .y                        ; \\ \' \" \`
  push rcx
  xor ecx,ecx
.hx:
  mov al,[r13]
  sub al,'0'
  cmp al,9
  jbe .hd
  or al,0x20
  sub al,'a'-'0'
  cmp al,5
  ja .hdone
  add al,10
.hd:
  shl ecx,4
  or cl,al
  inc r13
  add ecx,0x10000
  cmp ecx,0x1000000
  jb .hx1
.hdone:
  mov al,cl
  pop rcx
.y:
  clc
  ret
.hx1:
  test ecx,0x20000              ; two digits at most: the first one's mark has moved up by now
  jz .hx
  jmp .hdone
.nl:
  mov al,10
  jmp .y
.cr:
  mov al,13
  jmp .y
.tab:
  mov al,9
  jmp .y
.nul:
  xor eax,eax
  jmp .y
.esc:
  mov al,27
  jmp .y
.end:
  stc
  ret
.un:
  aerr 'the string does not end on this line'

; ---- writing ----
as_put:                         ; al. Keeps everything
  push rax
  push rcx
  cmp byte [as_abs],0
  jne .abs
  mov rcx,[as_pos]
  cmp rcx,[as_room]
  jae .full
  cmp byte [as_final],0
  je .c
  add rcx,[as_out]
  mov [rcx],al
.c:
  inc qword [as_pos]
  pop rcx
  pop rax
  ret
.full:
  aerr 'the program is too large'
.abs:
  aerr 'only resb and its like after absolute'

as_putn:                        ; rax, the lowest ecx bytes
  test ecx,ecx
  jz .r
.l:
  call as_put
  shr rax,8
  dec ecx
  jnz .l
.r: ret

as_addr:                        ; rax, rdx (from as_expr) -> rax with the program's address in it, for ecx bytes
  test dl,dl
  jz .r
  test edx,0x100
  jnz .r
  cmp dl,1
  jne .bad
  cmp qword [as_base],0
  je .r
  cmp ecx,8
  jne .small
  add rax,[as_base]
.r: ret
.bad:
  aerr 'a sum of addresses means nothing'
.small:
  aerr 'an address needs 8 bytes: dq, or lea with [label]'

as_fits:                        ; does rax go into ecx bytes, signed or not?
  cmp ecx,8
  jae .r
  push rdx
  push rcx
  shl ecx,3
  mov rdx,rax
  shr rdx,cl
  jz .ok
  dec ecx
  mov rdx,rax
  sar rdx,cl
  inc rdx
  jz .ok
  aerr 'the number does not fit'
.ok:
  pop rcx
  pop rdx
.r: ret

; ---- what is not an instruction ----
as_h_data:                      ; db dw dd dq
  movzx ebx,byte [rbx+12]
  mov [as_fs],rbx
.item:
  call as_ws
  jz .none
  mov [as_item],r13
  cmp al,"'"
  je .str
  cmp al,'"'
  je .str
  cmp al,'`'
  je .str
  cmp al,'?'
  je .maybe
  cmp al,'_'
  je .utf
.expr:
  mov r13,[as_item]
  call as_num
  mov ecx,ebx
  call as_addr
  call as_fits
.put:
  mov ecx,ebx
  call as_putn
.next:
  call as_ws
  jz .r
  cmp al,','
  jne as_end.bad
  inc r13
  jmp .item
.r:
  mov qword [as_fs],0
  ret
.none:
  aerr 'a value is expected here'
.maybe:
  mov al,[r13+1]
  call as_isid
  jnc .expr
  inc r13
  xor eax,eax
  jmp .put
.str:                           ; a string by itself, or part of an expression?
  call as_str
.s1:
  call as_sch
  jnc .s1
  call as_ws
  jz .text
  cmp al,','
  jne .expr
.text:
  mov r13,[as_item]
  call as_str
  xor r12d,r12d
.s2:
  call as_sch
  jc .pad
  call as_put
  inc r12d
  jmp .s2
.pad:                           ; up to whole elements
  lea eax,[rbx-1]
  test r12d,eax
  jz .next
  xor eax,eax
  call as_put
  inc r12d
  jmp .pad
.utf:                           ; __utf16__('text')
  call as_id
  call as_low
  mov rcx,'__utf16_'
  cmp rax,rcx
  je .u16
  mov rcx,'__?utf16'
  cmp rax,rcx
  jne .expr
.u16:
  call as_ws
  mov r12d,eax
  cmp al,'('
  jne .u
  inc r13
  call as_ws
.u:
  call as_str
.uc:
  call as_sch
  jc .ue
  movzx edx,al
  cmp edx,0x80
  jb .uput
  cmp edx,0xE0
  jae .u3
  and edx,0x1F
  jmp .u1
.u3:
  and edx,15
  call .more
.u1:
  call .more
.uput:
  mov eax,edx
  mov ecx,2
  call as_putn
  jmp .uc
.ue:
  cmp r12b,'('
  jne .next
  call as_ws
  cmp al,')'
  jne as_unary.close
  inc r13
  jmp .next
.more:
  call as_sch
  jc .urare
  and eax,0x3F
  shl edx,6
  or edx,eax
  ret
.urare:
  aerr 'not a character of UTF-8'

as_h_res:                       ; resb resw resd resq
  movzx ebx,byte [rbx+12]
  call as_num
  test edx,0xFF
  jnz .bad
  imul rax,rbx
  cmp byte [as_abs],0
  je .zeros
  add [as_apos],rax
  jmp as_end
.zeros:
  cmp rax,[as_room]
  ja as_put.full
  mov rbx,rax
.z:
  test rbx,rbx
  jz as_end
  xor eax,eax
  call as_put
  dec rbx
  jmp .z
.bad:
  aerr 'a number is expected here'

as_h_abs:
  call as_num
  mov [as_apos],rax
  mov [as_aa],dl
  mov byte [as_abs],1
  jmp as_end

as_h_section:                   ; .bss: in an image (at 0) only a place after it, on a page of its own; in a program zeros like any
  call as_ws
  call as_id
  jc as_line.skip
  call as_low
  mov byte [as_abs],0
  cmp qword [as_base],0
  jne .prog
  cmp eax,'.bss'
  jne as_line.skip
  mov rax,[as_pos]
  add rax,4095
  and rax,-4096
  mov [as_apos],rax
  mov byte [as_aa],1
  mov byte [as_abs],1
  jmp as_line.skip

.prog:                          ; a program: .text, then the rest from the next page on, so that one can be locked
  cmp eax,'.tex'
  je .text
  cmp eax,'.dat'
  je .data
  cmp eax,'.bss'
  je .data
  cmp eax,'.rod'
  je .data
  aerr 'the sections here are .text, .data and .bss'
.text:
  call as_text
  jmp as_line.skip
.data:
  mov byte [as_dused],1
  cmp byte [as_sec],0
  jne as_line.skip
  call as_swap
  jmp as_line.skip

as_text:                        ; back to .text
  cmp byte [as_sec],0
  je as_swap.r
as_swap:
  mov rax,[as_pos]
  xchg rax,[as_opos]
  mov [as_pos],rax
  xor byte [as_sec],1
.r: ret

as_h_align:                     ; align 16   align 16, db 0
  call as_num
  mov rbx,rax
  lea rcx,[rax-1]
  test rax,rcx
  jnz .bad
  test rax,rax
  jz .bad
  mov r12d,0x90
  call as_ws
  cmp al,','
  jne .go
  inc r13
  call as_ws
  call as_id
  jc .bad
  cmp ecx,2
  jne .bad
  call as_num
  mov r12d,eax
.go:
  cmp byte [as_abs],0
  jne .abs
.l:
  lea rcx,[rbx-1]
  test [as_pos],rcx
  jz as_end
  mov eax,r12d
  call as_put
  jmp .l
.abs:
  lea rcx,[rbx-1]
  add [as_apos],rcx
  neg rbx
  and [as_apos],rbx
  jmp as_end
.bad:
  aerr 'align takes a power of two, and then db and a byte'

as_h_times:
  call as_num
  test edx,0x100
  jnz .skip
  test dl,dl
  jnz as_h_res.bad
  test rax,rax
  js .neg
  mov rbx,rax
  mov r12,r13
.l:
  test rbx,rbx
  jz .skip
  mov r13,r12
  push rbx
  push r12
  mov rax,[as_pos]
  mov [as_here],rax
  call as_ws
  jz .what
  call as_id
  jc .what
  call as_find
  jc .what
  call as_do
  pop r12
  pop rbx
  dec rbx
  jmp .l
.skip:
  jmp as_line.skip
.neg:
  aerr 'times a negative number: something before it is too long'
.what:
  aerr 'an instruction or data is expected after times'

as_h_incbin:
  cmp qword [as_inc],0
  je .no
  call as_ws
  cmp al,'"'
  je .q
  cmp al,"'"
  jne .no
.q:
  call as_str
  mov rdi,r13
.l:
  call as_sch
  jnc .l
  lea rcx,[r13-1]
  sub rcx,rdi
  mov [as_tmp],rdi
  mov [as_item],rcx
  xor r12d,r12d                 ; , skip so many bytes, and take so many
  or rbx,-1
  call as_ws
  jz .get
  inc r13
  call as_num
  mov r12,rax
  call as_ws
  jz .get
  inc r13
  call as_num
  mov rbx,rax
.get:
  mov rdi,[as_tmp]
  mov rcx,[as_item]
  call [as_inc]
  jc .no
  sub rcx,r12
  jb .no
  add rsi,r12
  cmp rcx,rbx
  jae .c
  mov rbx,rcx
.c:
  test rbx,rbx
  jz as_end
  mov al,[rsi]
  inc rsi
  call as_put
  dec rbx
  jmp .c
.no:
  aerr 'there is no such file to include'

as_h_mode:                      ; bits 64, default rel, asm, and what means nothing here
  movzx eax,byte [rbx+12]
  test eax,eax
  jz as_line.skip
  cmp eax,2                     ; asm: another part begins, with code
  jne .m
  call as_text
  jmp as_line.skip
.m:
  call as_ws
  call as_id
  jc .bits
  call as_low
  cmp eax,'rel'
  je .rel
  cmp eax,'abs'
  jne .bad
  mov byte [as_rel],0
  jmp as_end
.rel:
  mov byte [as_rel],1
  jmp as_end
.bits:
  call as_num
  cmp rax,64
  je as_end
.bad:
  aerr 'only bits 64, default rel and default abs'

as_h_pre:                       ; rep, lock: a byte, and the instruction
  mov al,[rbx+12]
  call as_put
  call as_ws
  jz .r
  call as_id
  jc as_h_times.what
  call as_find
  jc as_line.un
  jmp as_do
.r: ret

; ---- operands ----
as_ops:                         ; all of them -> as_o1.., [as_n]; the instruction's parts emptied. rbx = as_o1, r12 = as_o2
  xor eax,eax
  lea rdi,[as_o1]
  mov ecx,(O_LEN*3+AS_PARTS)/8
  rep stosq
  mov [as_n],eax
  lea rbx,[as_o1]
.l:
  call as_ws
  jz .done
  cmp dword [as_n],3
  jae .many
  inc dword [as_n]
  call as_operand
  add rbx,O_LEN
  call as_ws
  jz .done
  cmp al,','
  jne as_end.bad
  inc r13
  call as_ws
  jnz .l
  jmp as_unary.none
.done:
  lea rbx,[as_o1]
  lea r12,[as_o2]
  mov eax,[as_n]
  ret
.many:
  aerr 'too many operands'

as_operand:                     ; -> [rbx]
  call as_ws
  jz as_unary.none
  cmp al,'['
  je .mem
  mov rdx,r13
  push rdx
  call as_id
  jc .expr
  call as_low
  mov rcx,'byte'
  cmp rax,rcx
  je .s1
  mov rcx,'word'
  cmp rax,rcx
  je .s2
  mov rcx,'dword'
  cmp rax,rcx
  je .s4
  mov rcx,'qword'
  cmp rax,rcx
  je .s8
  mov rcx,'oword'
  cmp rax,rcx
  je .s16
  mov rcx,'strict'
  cmp rax,rcx
  je .strict
  mov rcx,'short'
  cmp rax,rcx
  je .short
  mov rcx,'near'
  cmp rax,rcx
  je .near
  mov rcx,'ptr'
  cmp rax,rcx
  je .again
  call as_reg
  jc .expr
  mov [rbx+O_T],ax
  mov [rbx+O_R],dx
  add rsp,8
  ret
.s1:
  mov byte [rbx+O_S],1
  jmp .again
.s2:
  mov byte [rbx+O_S],2
  jmp .again
.s4:
  mov byte [rbx+O_S],4
  jmp .again
.s8:
  mov byte [rbx+O_S],8
  jmp .again
.s16:
  mov byte [rbx+O_S],16
  jmp .again
.strict:
  or byte [rbx+O_F],4
  jmp .again
.short:
  or byte [rbx+O_F],8
  jmp .again
.near:
  or byte [rbx+O_F],16
.again:
  add rsp,8
  jmp as_operand
.expr:
  pop r13
  mov byte [rbx+O_T],3
  call as_num
  mov [rbx+O_V],rax
  mov [rbx+O_A],dx              ; and O_U
  ret
.mem:
  inc r13
  mov byte [rbx+O_T],2
  mov al,[as_rel]
  mov [rbx+O_M],al
.kw:
  call as_ws
  mov rdx,r13
  push rdx
  call as_id
  jc .nokw
  call as_low
  mov rcx,'rel'
  cmp rax,rcx
  je .rel
  mov rcx,'abs'
  cmp rax,rcx
  je .abs
  call as_reg
  jc .nokw
  cmp al,5
  jne .nokw
  mov cl,0x64                   ; fs, gs: from their own start, so not relative
  cmp dl,4
  je .seg
  mov cl,0x65
  cmp dl,5
  jne .nokw
.seg:
  mov [rbx+O_G],cl
  mov byte [rbx+O_M],0
  call as_ws
  cmp al,':'
  jne .close
  inc r13
  add rsp,8
  jmp .kw
.rel:
  mov byte [rbx+O_M],1
  add rsp,8
  jmp .kw
.abs:
  mov byte [rbx+O_M],0
  add rsp,8
  jmp .kw
.nokw:
  pop r13
  call as_expr
  mov [rbx+O_V],rax
  mov [rbx+O_A],dx
  mov [as_tmp],rdx
  call as_ws
  cmp al,']'
  jne .close
  inc r13
  mov rdx,[as_tmp]
  mov word [rbx+O_B],0xFFFF
  mov byte [rbx+O_C],1
  shr rdx,16
  jz .r
  mov byte [rbx+O_M],0
  cmp byte [rbx+O_A],0
  jne .label
  mov eax,edx                   ; al = the first, ah = its factor; cl, ch = the second
  mov ecx,edx
  shr ecx,16
  jz .one
  cmp ah,1
  jne .swap
  test al,0x80
  jz .two
  cmp ch,1
  jne .two
.swap:                          ; the second is the base
  xchg eax,ecx
  cmp ah,1
  jne .scale
.two:                           ; ax = base, cx = index and scale
  and eax,0x7F
  dec eax
  mov [rbx+O_B],al
  mov al,cl
  and al,0x7F
  dec al
  mov [rbx+O_I],al
  mov [rbx+O_C],ch
  cmp al,4                      ; rsp cannot be an index
  jne .chk
  cmp ch,1
  jne .rsp
  mov cl,[rbx+O_B]
  mov [rbx+O_I],cl
  mov [rbx+O_B],al
  cmp cl,4
  je .rsp
.chk:
  mov al,[rbx+O_C]
  cmp al,1
  je .r
  cmp al,2
  je .r
  cmp al,4
  je .r
  cmp al,8
  jne .scale
.r: ret
.one:
  mov cl,al
  and cl,0x7F
  dec cl
  mov al,ah
  cmp al,1
  je .base
  cmp cl,4
  je .rsp
  mov [rbx+O_I],cl
  mov [rbx+O_C],al
  cmp al,4
  je .r
  cmp al,8
  je .r
  dec al                        ; 2, 3, 5, 9: the same register is the base too
  mov [rbx+O_C],al
.base:
  mov [rbx+O_B],cl
  jmp .chk
.close:
  aerr 'a ] is missing'
.scale:
  aerr 'a register in an address can have the factor 1, 2, 4 or 8'
.rsp:
  aerr 'rsp cannot be multiplied'
.label:
  aerr 'a label together with a register does not reach: lea the label into a register first'

; ---- putting an instruction together ----
as_size:                        ; al = operand size: its prefix
  cmp al,2
  je .w
  cmp al,8
  je .q
  test al,al
  jz .none
  ret
.w:
  mov byte [as_66],0x66
  ret
.q:
  or byte [as_rex],0x48
  ret
.none:
  aerr 'how many bytes? Write byte, word, dword or qword before the ['

as_regf:                        ; rsi = a register operand: what it needs of the REX prefix
  mov cl,[rsi+O_F]
  test cl,1
  jz .s
  mov byte [as_norex],1
.s:
  test cl,2
  jz .r
  or byte [as_rex],0x40
.r: ret

as_op1:                         ; al = opcode byte
  push rcx
  push rdx
  movzx ecx,byte [as_opn]
  lea rdx,[as_opc]
  mov [rdx+rcx],al
  inc byte [as_opn]
  pop rdx
  pop rcx
  ret
as_0f:                          ; 0F al
  push rax
  mov al,0x0F
  call as_op1
  pop rax
  jmp as_op1

as_rm_reg:                      ; rsi = register or memory, rdi = the register beside it
  xchg rsi,rdi
  call as_regf
  xchg rsi,rdi
  movzx eax,byte [rdi+O_R]
as_rm:                          ; rsi = register or memory, eax = register number or /digit beside it
  push rbx
  test al,8
  jz .nr
  or byte [as_rex],0x44
.nr:
  and al,7
  shl al,3
  mov bl,al                     ; bl = the ModRM byte
  mov al,[rsi+O_T]
  cmp al,2
  je .mem
  cmp al,1
  jne .reg
  call as_regf
.reg:
  mov al,[rsi+O_R]
  test al,8
  jz .nb
  or byte [as_rex],0x41
.nb:
  and al,7
  or al,0xC0
  or al,bl
  mov [as_ea],al
  mov byte [as_ean],1
  pop rbx
  ret
.mem:
  mov al,[rsi+O_G]
  mov [as_seg],al
  mov rax,[rsi+O_V]
  mov [as_disp],rax
  mov al,[rsi+O_A]
  mov [as_da],al
  mov al,[rsi+O_U]
  mov [as_du],al
  mov cl,[rsi+O_B]
  mov ch,[rsi+O_I]
  cmp cx,0xFFFF
  jne .regs
  mov byte [as_dn],4
  cmp byte [rsi+O_M],0
  je .abs
  cmp word [rsi+O_A],0          ; a plain number is no distance
  je .abs
  or bl,5
  mov [as_ea],bl
  mov byte [as_ean],1
  mov byte [as_dr],1
  pop rbx
  ret
.abs:
  or bl,4
  mov bh,0x25
.sib:
  mov [as_ea],bx
  mov byte [as_ean],2
  pop rbx
  ret
.regs:
  cmp cl,0xFF
  je .nobase
  test cl,8
  jz .b1
  or byte [as_rex],0x41
.b1:
  mov rax,[as_disp]             ; how long is the displacement?
  test rax,rax
  jnz .d
  mov dl,cl
  and dl,7
  cmp dl,5
  je .d8                        ; rbp and r13 always have one
  jmp .dset
.d:
  movsx rdx,al
  cmp rdx,rax
  je .d8
  or bl,0x80
  mov byte [as_dn],4
  jmp .dset
.d8:
  or bl,0x40
  mov byte [as_dn],1
.dset:
  cmp ch,0xFF
  jne .index
  mov al,cl
  and al,7
  cmp al,4
  je .rsp
  or bl,al
  mov [as_ea],bl
  mov byte [as_ean],1
  pop rbx
  ret
.rsp:
  or bl,4
  mov bh,0x24
  jmp .sib
.nobase:
  mov byte [as_dn],4
  mov cl,5
.index:
  test ch,8
  jz .x1
  or byte [as_rex],0x42
.x1:
  or bl,4
  mov bh,ch
  and bh,7
  shl bh,3
  and cl,7
  or bh,cl
  mov al,[rsi+O_C]
  cmp al,2
  jb .sib
  je .x2
  cmp al,4
  je .x4
  or bh,0x80
.x4:
  xor bh,0x80                   ; 4: 80, 8: C0
  cmp al,8
  jne .sib
  or bh,0xC0
  jmp .sib
.x2:
  or bh,0x40
  jmp .sib

as_imm:                         ; rsi = a number operand, cl = bytes: it comes last
  mov [as_imn],cl
  mov rax,[rsi+O_V]
  movzx edx,word [rsi+O_A]
  movzx ecx,cl
  call as_addr
  mov [as_im],rax
  jmp as_fits

as_emit:                        ; all the parts, in order
  mov al,[as_seg]
  call .some
  mov al,[as_66]
  call .some
  mov al,[as_rep]
  call .some
  mov al,[as_rex]
  test al,al
  jz .op
  cmp byte [as_norex],0
  jne .high
  call as_put
.op:
  mov eax,[as_opc]
  movzx ecx,byte [as_opn]
  call as_putn
  mov eax,[as_ea]
  movzx ecx,byte [as_ean]
  call as_putn
  movzx ecx,byte [as_dn]
  test ecx,ecx
  jz .imm
  mov rax,[as_disp]
  cmp byte [as_dr],0
  je .plain
  cmp byte [as_da],0            ; from the end of this instruction
  jne .own
  sub rax,[as_base]
.own:
  sub rax,[as_pos]
  sub rax,4
  movzx edx,byte [as_imn]
  sub rax,rdx
.plain:
  cmp byte [as_final],0
  je .dput
  movsxd rdx,eax
  cmp rdx,rax
  jne .far
.dput:
  call as_putn
.imm:
  mov rax,[as_im]
  movzx ecx,byte [as_imn]
  jmp as_putn
.some:
  test al,al
  jnz as_put
  ret
.high:
  aerr 'ah, bh, ch and dh cannot be used together with r8-r15, 64-bit registers, sil, dil, bpl or spl'
.far:
  aerr 'the address is too far away'

as_bad:
  mov r13,[as_idp]
  aerr 'these operands do not go with this instruction'
as_sizes:
  aerr 'the operands have different sizes'

as_two:                         ; rbx, r12: both sizes the same -> al, from the one that says it
  mov al,[rbx+O_S]
  mov cl,[r12+O_S]
  test al,al
  jz .c
  test cl,cl
  jz .r
  cmp al,cl
  jne as_sizes
.r: ret
.c:
  mov al,cl
  ret

as_isrm:                        ; [rsi]: register or memory? else as_bad
  mov al,[rsi+O_T]
  dec al
  cmp al,1
  ja as_bad
  ret

as_short:                       ; r12 = a number, al = operand size: does a sign-extended byte do? CF if not
  test byte [r12+O_F],4
  jnz .no
  cmp byte [r12+O_A],0
  jne .no
  mov rdx,[r12+O_V]
  cmp al,8
  je .c
  cmp al,4
  je .d
  movsx rcx,dx                  ; as a word, if that is what it is
  mov r8,rdx
  shr r8,16
  jnz .c
  mov rdx,rcx
  jmp .c
.d:
  mov r8,rdx
  shr r8,32
  jnz .c
  movsxd rdx,edx
.c:
  movsx rcx,dl
  cmp rcx,rdx
  jne .no
  clc
  ret
.no:
  stc
  ret

as_immz:                        ; r12 = a number beside an operand of al bytes: at most 4 of them, sign-extended
  mov cl,al
  cmp al,8
  jne .i
  mov cl,4
  mov rdx,[r12+O_V]
  movsxd r8,edx
  cmp r8,rdx
  jne .far
.i:
  mov rsi,r12
  jmp as_imm
.far:
  aerr 'only mov takes a number of more than 32 bits (signed) with a 64-bit register'

; ---- the instructions, by kind. rbx = the row on entry; its bytes 12.. are the parameters ----
%macro ap 1                     ; al = parameter %1
  mov rax,[as_row]
  mov al,[rax+12+%1]
%endmacro

as_h_none:                      ; nothing but bytes
  movzx ecx,byte [rbx+12]
  mov eax,[rbx+13]
  call as_putn
  jmp as_end

as_h_alu:                       ; add or adc sbb and sub xor cmp
  call as_ops
  cmp eax,2
  jne as_bad
  cmp byte [r12+O_T],3
  je .imm
  call as_two
  mov [as_sz],al
  call as_size
  ap 0
  shl al,3
  mov dl,al
  cmp byte [r12+O_T],2
  je .load
  mov rsi,rbx
  mov rdi,r12
  jmp .rr
.load:
  add dl,2
  mov rsi,r12
  mov rdi,rbx
.rr:
  cmp byte [as_sz],1
  je .b
  inc dl
.b:
  mov al,dl
  call as_op1
  cmp byte [rdi+O_T],1
  jne as_bad
  call as_isrm
  call as_rm_reg
  jmp as_emit
.imm:
  mov rsi,rbx
  call as_isrm
  mov al,[rbx+O_S]
  call as_size
  mov al,[rbx+O_S]
  cmp al,1
  je .i8
  cmp byte [r12+O_S],1
  je .sh
  call as_short
  jc .long
.sh:
  mov al,0x83
  call as_op1
  mov byte [as_imn],1
  mov rax,[r12+O_V]
  mov [as_im],rax
  jmp .digit
.long:
  mov al,[rbx+O_S]
  call as_immz
  call .acc
  je .al
  mov al,0x81
  call as_op1
.digit:
  ap 0
  movzx eax,al
  mov rsi,rbx
  call as_rm
  jmp as_emit
.al:                            ; the short form for al, ax, eax, rax
  ap 0
  shl al,3
  add al,5
  call as_op1
  jmp as_emit
.i8:
  call as_immz
  call .acc
  jne .m8
  ap 0
  shl al,3
  add al,4
  call as_op1
  jmp as_emit
.m8:
  mov al,0x80
  call as_op1
  jmp .digit
.acc:                           ; ZF if rbx is al, ax, eax or rax
  cmp byte [rbx+O_T],1
  jne .ar
  cmp byte [rbx+O_R],0
.ar: ret

as_wide:                        ; al = opcode for bytes, one more for the rest; size in [as_sz]
  cmp byte [as_sz],1
  je as_op1
  inc al
  jmp as_op1

as_h_test:
  call as_ops
  cmp eax,2
  jne as_bad
  cmp byte [r12+O_T],3
  je .imm
  cmp byte [r12+O_T],1
  je .o
  xchg rbx,r12                  ; memory comes second as well
.o:
  cmp byte [r12+O_T],1
  jne as_bad
  call as_two
  mov [as_sz],al
  call as_size
  mov al,0x84
  call as_wide
.rr:
  mov rsi,rbx
  call as_isrm
  mov rdi,r12
  call as_rm_reg
  jmp as_emit
.imm:
  mov rsi,rbx
  call as_isrm
  mov al,[rbx+O_S]
  mov [as_sz],al
  call as_size
  mov al,[as_sz]
  call as_immz
  call as_h_alu.acc
  jne .m
  mov al,0xA8
  call as_wide
  jmp as_emit
.m:
  mov al,0xF6
  call as_wide
  xor eax,eax
  mov rsi,rbx
  call as_rm
  jmp as_emit

as_h_mov:
  call as_ops
  cmp eax,2
  jne as_bad
  mov al,[rbx+O_T]
  mov cl,[r12+O_T]
  mov ah,cl
  cmp ah,3
  je .imm
  cmp al,5
  je .toseg
  cmp ah,5
  je .fromseg
  cmp al,6
  jae .tocr
  cmp ah,6
  jae .fromcr
  cmp ah,2
  je .load
  cmp ah,1
  jne as_bad
  call as_two
  mov [as_sz],al
  call as_size
  mov al,0x88
  call as_wide
  jmp as_h_test.rr
.load:
  cmp al,1
  jne as_bad
  call as_two
  mov [as_sz],al
  call as_size
  mov al,0x8A
  call as_wide
  mov rsi,r12
  mov rdi,rbx
  call as_rm_reg
  jmp as_emit
.toseg:
  mov al,0x8E
  mov rsi,r12
  mov rdi,rbx
  jmp .seg
.fromseg:
  mov al,0x8C
  mov rsi,rbx
  mov rdi,r12
  cmp byte [rbx+O_T],1
  jne .seg
  push rax
  cmp byte [rbx+O_S],8          ; 8 bytes need no prefix
  je .seg8
  mov al,[rbx+O_S]
  call as_size
.seg8:
  pop rax
.seg:
  call as_op1
  call as_isrm
  movzx eax,byte [rdi+O_R]
  call as_rm
  jmp as_emit
.tocr:                          ; mov cr0,rax
  cmp ah,1
  jne as_bad
  mov ah,0x22-6
  mov rsi,r12
  mov rdi,rbx
  jmp .cr
.fromcr:
  xchg al,ah
  cmp ah,1
  jne as_bad
  mov ah,0x20-6
  mov rsi,rbx
  mov rdi,r12
.cr:
  cmp al,7
  ja as_bad
  add al,ah
  call as_0f
  movzx eax,byte [rdi+O_R]
  call as_rm
  jmp as_emit
.imm:
  mov rsi,rbx
  call as_isrm
  mov al,[rbx+O_S]
  mov [as_sz],al
  cmp byte [rbx+O_T],2
  je .mem
  cmp al,8
  je .i64
.rimm:                          ; B0 or B8 + register
  mov al,[as_sz]
  call as_size
.rimm2:
  mov rsi,r12
  mov cl,[as_sz]
  call as_imm
  mov al,0xB0
  cmp byte [as_sz],1
  je .plus
  mov al,0xB8
.plus:                          ; al + register rbx
  mov rsi,rbx
  call as_plus
  jmp as_emit
.i64:
  cmp byte [r12+O_A],0
  jne .rimm                     ; an address: all 8 bytes
  mov rax,[r12+O_V]
  test byte [r12+O_F],4
  jz .weak
  cmp byte [r12+O_S],8
  je .rimm
  jmp .i32
.weak:
  mov rdx,rax
  shr rdx,32
  jnz .i32
  mov byte [as_sz],4            ; the upper half becomes zero by itself
  jmp .rimm2
.i32:
  movsxd rdx,eax
  cmp rdx,rax
  jne .rimm
.mem:
  mov al,[as_sz]
  call as_size
  mov al,[as_sz]
  call as_immz
  mov al,0xC6
  call as_wide
  xor eax,eax
  mov rsi,rbx
  call as_rm
  jmp as_emit

as_plus:                        ; opcode al + register [rsi]
  push rax
  call as_regf
  pop rax
  mov cl,[rsi+O_R]
  test cl,8
  jz .l
  or byte [as_rex],0x41
.l:
  and cl,7
  add al,cl
  jmp as_op1

as_h_movx:                      ; movzx movsx: /r after 0F, for a byte; one more for a word
  call as_ops
  cmp eax,2
  jne as_bad
  cmp byte [rbx+O_T],1
  jne as_bad
  mov rsi,r12
  call as_isrm
  mov al,[rbx+O_S]
  call as_size
  mov al,[r12+O_S]
  test al,al
  jz as_size.none
  mov [as_sz],al
  cmp al,2
  ja as_bad
  cmp al,[rbx+O_S]
  jae as_bad
  ap 0
  cmp byte [as_sz],1
  je .o
  inc al
.o:
  call as_0f
as_g_e:                         ; register rbx, register or memory r12
  mov rsi,r12
  mov rdi,rbx
  call as_isrm
  call as_rm_reg
  jmp as_emit

as_h_sxd:
  call as_ops
  cmp eax,2
  jne as_bad
  cmp word [rbx+O_T],0x0801
  jne as_bad
  mov al,[r12+O_S]
  and al,~4
  jnz as_bad
  mov al,8
  call as_size
  mov al,0x63
  call as_op1
  jmp as_g_e

as_h_lea:
  call as_ops
  cmp eax,2
  jne as_bad
  cmp byte [rbx+O_T],1
  jne as_bad
  cmp byte [r12+O_T],2
  jne as_bad
  mov al,[rbx+O_S]
  cmp al,1
  je as_bad
  call as_size
  mov al,0x8D
  call as_op1
  jmp as_g_e

as_h_gr:                        ; register, register or memory, after 0F: cmovcc bsf bsr popcnt tzcnt lzcnt
  call as_ops
  cmp eax,2
  jne as_bad
  cmp byte [rbx+O_T],1
  jne as_bad
  call as_two
  cmp al,1
  je as_bad
  call as_size
  ap 1
  mov [as_rep],al
  ap 0
  call as_0f
  jmp as_g_e

as_h_un:                        ; F6 or FE /digit: not neg mul div idiv inc dec
  call as_ops
  cmp eax,1
  jne as_bad
.one:
  mov rsi,rbx
  call as_isrm
  mov al,[rbx+O_S]
  mov [as_sz],al
  call as_size
  ap 0
  call as_wide
  ap 1
  movzx eax,al
  mov rsi,rbx
  call as_rm
  jmp as_emit

as_h_imul:
  call as_ops
  cmp eax,1
  je as_h_un.one
  cmp eax,2
  jb as_bad
  cmp byte [rbx+O_T],1
  jne as_bad
  cmp byte [rbx+O_S],1
  je as_bad
  cmp eax,3
  je .three
  cmp byte [r12+O_T],3
  je .same
  call as_two
  call as_size
  mov al,0xAF
  call as_0f
  jmp as_g_e
.same:                          ; imul rax,10 is imul rax,rax,10
  mov rdi,rbx
  jmp .num
.three:
  mov rdi,r12
  call as_two
  add r12,O_LEN
  cmp byte [r12+O_T],3
  jne as_bad
.num:
  push rdi
  mov al,[rbx+O_S]
  call as_size
  mov al,[rbx+O_S]
  call as_short
  jc .long
  mov al,0x6B
  call as_op1
  mov byte [as_imn],1
  mov rax,[r12+O_V]
  mov [as_im],rax
  jmp .e
.long:
  mov al,[rbx+O_S]
  call as_immz
  mov al,0x69
  call as_op1
.e:
  pop r12
  jmp as_g_e

as_h_sh:                        ; rol ror rcl rcr shl shr sar
  call as_ops
  cmp eax,2
  jne as_bad
  mov rsi,rbx
  call as_isrm
  mov al,[rbx+O_S]
  mov [as_sz],al
  call as_size
  mov al,0xD2
  cmp byte [r12+O_T],1
  je .cl
  cmp byte [r12+O_T],3
  jne as_bad
  mov al,0xD0
  cmp qword [r12+O_V],1
  je .op
  mov cl,1
  mov rsi,r12
  call as_imm
  mov al,0xC0
  jmp .op
.cl:
  cmp dword [r12],0x00010101    ; cl
  jne as_bad
.op:
  call as_wide
  ap 0
  movzx eax,al
  mov rsi,rbx
  call as_rm
  jmp as_emit

as_h_shd:                       ; shld shrd
  call as_ops
  cmp eax,3
  jne as_bad
  call as_two
  call as_size
  lea rsi,[as_o3]
  ap 0
  cmp byte [rsi+O_T],3
  jne .cl
  push rax
  mov cl,1
  call as_imm
  pop rax
  jmp .op
.cl:
  cmp dword [rsi],0x00010101
  jne as_bad
  inc al
.op:
  call as_0f
  cmp byte [r12+O_T],1
  jne as_bad
  jmp as_h_test.rr

as_h_bt:                        ; bt bts btr btc
  call as_ops
  cmp eax,2
  jne as_bad
  mov rsi,rbx
  call as_isrm
  cmp byte [r12+O_T],3
  je .imm
  cmp byte [r12+O_T],1
  jne as_bad
  call as_two
  cmp al,1
  je as_bad
  call as_size
  ap 0
  shl al,3
  add al,0x83
  call as_0f
  jmp as_h_test.rr
.imm:
  mov al,[rbx+O_S]
  cmp al,1
  je as_bad
  call as_size
  mov cl,1
  mov rsi,r12
  call as_imm
  mov al,0xBA
  call as_0f
  ap 0
  movzx eax,al
  mov rsi,rbx
  call as_rm
  jmp as_emit

as_h_eg:                        ; register or memory, register, after 0F: xadd cmpxchg
  call as_ops
  cmp eax,2
  jne as_bad
  cmp byte [r12+O_T],1
  jne as_bad
  call as_two
  mov [as_sz],al
  call as_size
  ap 0
  cmp byte [as_sz],1
  je .o
  inc al
.o:
  call as_0f
  jmp as_h_test.rr

as_h_xchg:
  call as_ops
  cmp eax,2
  jne as_bad
  call as_two
  mov [as_sz],al
  call as_size
  mov al,[as_sz]
  cmp al,1
  je .rm
  mov ax,[rbx+O_T]
  mov cx,[r12+O_T]
  cmp al,1
  jne .rm
  cmp cl,1
  jne .rm
  mov al,[rbx+O_R]
  mov cl,[r12+O_R]
  test al,al
  jnz .second
  test cl,cl
  jnz .first
  cmp byte [as_sz],4            ; xchg eax,eax is not nop here: it clears the upper half
  je .rm
.first:
  mov rsi,r12
  jmp .nine
.second:
  test cl,cl
  jnz .rm
  mov rsi,rbx
.nine:
  mov al,0x90
  call as_plus
  jmp as_emit
.rm:
  mov al,0x86
  call as_wide
  cmp byte [r12+O_T],2
  jne .mr
  cmp byte [rbx+O_T],1
  jne as_bad
  jmp as_g_e
.mr:
  cmp byte [r12+O_T],1
  jne as_bad
  jmp as_h_test.rr

as_h_push:
  call as_ops
  cmp eax,1
  jne as_bad
  mov al,[rbx+O_T]
  cmp al,3
  je .imm
  cmp al,5
  je .seg
  mov rsi,rbx
  cmp al,2
  je .mem
  cmp al,1
  jne as_bad
  call .size
  mov al,0x50
  call as_plus
  jmp as_emit
.size:                          ; 8 bytes without a prefix, or 2
  mov al,[rbx+O_S]
  cmp al,8
  je .sr
  cmp al,2
  jne .s64
  mov byte [as_66],0x66
.sr: ret
.s64:
  aerr 'push and pop take 64-bit registers, or qword before the ['
.mem:
  call .size
  mov al,0xFF
  call as_op1
  mov eax,6
  call as_rm
  jmp as_emit
.imm:
  mov r12,rbx
  mov al,8
  call as_short
  jc .long
  mov al,0x6A
  call as_op1
  mov byte [as_imn],1
  mov rax,[r12+O_V]
  mov [as_im],rax
  jmp as_emit
.long:
  mov al,8
  call as_immz
  mov al,0x68
  call as_op1
  jmp as_emit
.seg:
  mov al,0xA0
.fsgs:
  mov cl,[rbx+O_R]
  sub cl,4
  jb as_bad
  shl cl,3
  add al,cl
  call as_0f
  jmp as_emit

as_h_pop:
  call as_ops
  cmp eax,1
  jne as_bad
  mov al,0xA1
  cmp byte [rbx+O_T],5
  je as_h_push.fsgs
  mov rsi,rbx
  call as_isrm
  call as_h_push.size
  cmp byte [rbx+O_T],2
  je .mem
  mov al,0x58
  call as_plus
  jmp as_emit
.mem:
  mov al,0x8F
  call as_op1
  xor eax,eax
  call as_rm
  jmp as_emit

as_dist:                        ; rax = from an instruction of ecx bytes here to the place rbx. CF: more than a byte
  mov rax,[rbx+O_V]
  cmp byte [rbx+O_A],0
  jne .o
  sub rax,[as_base]
.o:
  sub rax,[as_pos]
  sub rax,rcx
  movsx rdx,al
  cmp rdx,rax
  jne .no
  clc
  ret
.no:
  stc
  ret

as_h_jcc:
  call as_ops
  cmp eax,1
  jne as_bad
  cmp byte [rbx+O_T],3
  jne as_bad
  call as_near
  jc .long
  ap 0
  add al,0x70
  jmp as_rel8
.long:
  ap 0
  add al,0x80
  call as_0f
  mov ecx,6
as_rel32:
  call as_dist
  movsxd rdx,eax
  cmp rdx,rax
  je .ok
  cmp byte [as_final],0
  jne as_emit.far
.ok:
  mov [as_im],rax
  mov byte [as_imn],4
  jmp as_emit
as_near:                        ; is the jump to rbx a short one? CF if not
  mov al,[rbx+O_F]
  test al,8
  jnz .y
  test al,20                    ; near, strict
  jnz .n
  cmp byte [rbx+O_U],0
  jne .y
  mov ecx,2
  jmp as_dist
.y:
  clc
  ret
.n:
  stc
  ret
as_rel8:                        ; al = opcode
  call as_op1
  mov ecx,2
  call as_dist
  jnc .ok
  cmp byte [as_final],0
  jne .far
.ok:
  mov [as_im],rax
  mov byte [as_imn],1
  jmp as_emit
.far:
  aerr 'too far for a short jump'

as_h_loop:                      ; loop loope loopne jrcxz: short only
  call as_ops
  cmp eax,1
  jne as_bad
  cmp byte [rbx+O_T],3
  jne as_bad
  ap 0
  jmp as_rel8

as_h_jmp:                       ; jmp: EB, E9, FF /4. call: E8, FF /2
  call as_ops
  cmp eax,1
  jne as_bad
  cmp byte [rbx+O_T],3
  jne .ind
  ap 0
  cmp al,0xE8
  je .long
  call as_near
  jc .long
  mov al,0xEB
  jmp as_rel8
.long:
  ap 0
  call as_op1
  mov ecx,5
  jmp as_rel32
.ind:
  mov rsi,rbx
  call as_isrm
  mov al,[rbx+O_S]
  and al,~8
  jnz as_bad
  mov al,0xFF
  call as_op1
  ap 1
  movzx eax,al
  call as_rm
  jmp as_emit

as_h_ret:
  call as_ops
  test eax,eax
  jnz .n
  mov al,0xC3
  jmp as_put
.n:
  cmp eax,1
  jne as_bad
  cmp byte [rbx+O_T],3
  jne as_bad
  mov al,0xC2
  call as_op1
  mov cl,2
.imm:
  mov rsi,rbx
  call as_imm
  jmp as_emit

as_h_int:
  call as_ops
  cmp eax,1
  jne as_bad
  cmp byte [rbx+O_T],3
  jne as_bad
  mov al,0xCD
  call as_op1
  mov cl,1
  jmp as_h_ret.imm

as_h_set:
  call as_ops
  cmp eax,1
  jne as_bad
  mov rsi,rbx
  call as_isrm
  mov al,[rbx+O_S]
  and al,~1
  jnz as_bad
  ap 0
  call as_0f
  xor eax,eax
  call as_rm
  jmp as_emit

as_h_bswap:
  call as_ops
  cmp eax,1
  jne as_bad
  cmp byte [rbx+O_T],1
  jne as_bad
  mov al,[rbx+O_S]
  cmp al,4
  jb as_bad
  call as_size
  mov al,0x0F
  call as_op1
  mov al,0xC8
  mov rsi,rbx
  call as_plus
  jmp as_emit

as_h_grp:                       ; 0F op /digit, memory (or a register if parameter 2 allows, with its size if 2)
  call as_ops
  cmp eax,1
  jne as_bad
  mov rsi,rbx
  call as_isrm
  cmp byte [rbx+O_T],2
  je .o
  ap 2
  test al,al
  jz as_bad
  mov cl,al
  mov al,[rbx+O_S]
  cmp cl,2
  jb .o
  je .sized
  cmp al,8                      ; sldt: 8 bytes need no prefix
  je .o
.sized:
  call as_size
.o:
  ap 3
  test al,al
  jz .p
  mov al,8
  call as_size
.p:
  ap 0
  call as_0f
  ap 1
  movzx eax,al
  call as_rm
  jmp as_emit

as_h_in:                        ; in al/ax/eax, dx or number; out the other way round
  call as_ops
  cmp eax,2
  jne as_bad
  ap 0
  test al,2
  jz .o
  xchg rbx,r12
.o:
  cmp byte [rbx+O_T],1
  jne as_bad
  cmp byte [rbx+O_R],0
  jne as_bad
  mov al,[rbx+O_S]
  mov [as_sz],al
  cmp al,8
  je as_bad
  call as_size
  cmp byte [r12+O_T],3
  je .imm
  cmp dword [r12],0x00020201    ; dx
  jne as_bad
  ap 0
  call as_wide
  jmp as_emit
.imm:
  ap 0
  sub al,8
  call as_wide
  mov cl,1
  mov rsi,r12
  call as_imm
  jmp as_emit

; SSE. Parameters: prefix; opcode; opcode to store, or 0; how: 1 a number follows, 2 the target is a general register,
; 4 the source is one or memory, 16 opcode after 0F 38, 32 after 0F 3A
as_h_sse:
  call as_ops
  ap 3
  mov [as_how],al
  mov ecx,2
  test al,1
  jz .n
  inc ecx
  lea rsi,[as_o3]
  cmp byte [rsi+O_T],3
  jne as_bad
  push rcx
  mov cl,1
  call as_imm
  pop rcx
.n:
  cmp [as_n],ecx
  jne as_bad
  ap 0
  mov [as_rep],al
  cmp byte [rbx+O_T],2
  je .store
  mov dl,4
  test byte [as_how],2
  jz .t
  mov dl,1
  mov al,[rbx+O_S]
  call .gsize
.t:
  cmp [rbx+O_T],dl
  jne as_bad
  mov dl,4
  test byte [as_how],4
  jz .s
  mov dl,1
  mov al,[r12+O_S]
  call .gsize
.s:
  mov al,[r12+O_T]
  mov cl,64                     ; 64: no memory, 8: only memory
  cmp al,2
  je .load
  cmp al,dl
  jne as_bad
  mov cl,8
.load:
  test [as_how],cl
  jnz as_bad
  test byte [as_how],128        ; 128: into 4 bytes only
  jz .open
  cmp byte [rbx+O_S],4
  jne as_bad
.open:
  test byte [as_how],16+32
  jnz .map
  ap 1
  test al,al                    ; none: this one only stores
  jz as_bad
  call as_0f
  jmp .rm
.map:
  mov al,0x38
  test byte [as_how],16
  jnz .m38
  mov al,0x3A
.m38:
  call as_0f
  ap 1
  call as_op1
.rm:
  mov rsi,r12
  mov rdi,rbx
  call as_rm_reg
  jmp as_emit
.store:
  ap 2
  test al,al
  jz as_bad
  cmp byte [r12+O_T],4
  jne as_bad
  call as_0f
  mov rsi,rbx
  mov rdi,r12
  call as_rm_reg
  jmp as_emit
.gsize:                         ; 8 bytes: REX.W. Less than 4 cannot be
  cmp al,8
  je as_size.q
  test al,3
  jnz as_bad
  ret

as_h_ssesh:                     ; psllw and so on: by a register, or by a number (opcode 2, /digit)
  call as_ops
  cmp eax,2
  jne as_bad
  cmp byte [rbx+O_T],4
  jne as_bad
  mov byte [as_66],0x66
  cmp byte [r12+O_T],3
  je .imm
  ap 1
  test al,al
  jz as_bad
  call as_0f
  mov byte [as_how],0
  mov al,[r12+O_T]
  cmp al,2
  je as_h_sse.rm
  cmp al,4
  jne as_bad
  jmp as_h_sse.rm
.imm:
  mov cl,1
  mov rsi,r12
  call as_imm
  ap 2
  call as_0f
  ap 3
  movzx eax,al
  mov rsi,rbx
  call as_rm
  jmp as_emit

as_h_movd:                      ; movd, movq between xmm and general registers or memory
  call as_ops
  cmp eax,2
  jne as_bad
  mov al,0x6E
  mov rsi,r12
  mov rdi,rbx
  cmp byte [rbx+O_T],4
  je .d
  mov al,0x7E
  mov rsi,rbx
  mov rdi,r12
.d:
  mov [as_tmp],al
  cmp byte [rdi+O_T],4
  jne as_bad
  ap 0
  cmp al,8
  je .q
  test byte [rsi+O_S],~4
  jnz as_bad
.go:
  mov byte [as_66],0x66
  mov al,[as_tmp]
  call as_0f
  call as_isrm
  call as_rm_reg
  jmp as_emit
.w:
  call as_size
  jmp .go
.q:
  cmp byte [rsi+O_T],1
  jne .x
  cmp byte [rsi+O_S],8
  jne as_bad
  mov al,8
  jmp .w
.x:                             ; xmm and memory have their own
  cmp byte [as_tmp],0x6E
  jne .st
  test byte [rsi+O_S],7
  jnz as_bad
  mov byte [as_rep],0xF3
  mov al,0x7E
  jmp .xe
.st:
  mov byte [as_66],0x66
  mov al,0xD6
.xe:
  call as_0f
  call as_rm_reg
  jmp as_emit

as_h_dual:                      ; movsd, cmpsd: string instructions without operands
  push r13
  call as_ws
  pop r13
  jnz .sse
  ap 2
  call as_put
  ret
.sse:
  add rbx,16                    ; the next row is the other one
  mov [as_row],rbx
  jmp as_h_sse

as_h_x87:                       ; memory: opcode and /digit for dword, for qword. st: parameters of the next row
  call as_ops
  cmp eax,1
  jne as_bad
  cmp byte [rbx+O_T],8
  je .st
  cmp byte [rbx+O_T],2
  jne as_bad
  mov rcx,[as_row]
  mov al,[rbx+O_S]
  cmp al,4
  je .m
  add rcx,2
  cmp al,8
  je .m
  cmp al,2
  jne as_size.none
  add rcx,14                    ; word: the next row, too
.m:
  mov ax,[rcx+12]
  test al,al
  jz as_bad
  push rax
  call as_op1
  pop rax
  movzx eax,ah
  mov rsi,rbx
  call as_rm
  jmp as_emit
.st:
  mov rcx,[as_row]
  mov ax,[rcx+30]
  test al,al
  jz as_bad
  call as_put
  mov al,ah
  add al,[rbx+O_R]
  jmp as_put

; ---- tables ----
as_jump:
%assign AN 0
%macro an 1
  %assign AH_%1 AN
  dd as_h_%1-as_jump
  %assign AN AN+1
%endmacro
  an none
  an data
  an res
  an abs
  an align
  an section
  an times
  an incbin
  an mode
  an pre
  an alu
  an test
  an mov
  an movx
  an sxd
  an lea
  an gr
  an un
  an imul
  an sh
  an shd
  an bt
  an eg
  an xchg
  an push
  an pop
  an jcc
  an jmp
  an loop
  an ret
  an int
  an set
  an bswap
  an grp
  an in
  an sse
  an ssesh
  an movd
  an dual
  an x87

%macro ai 2-6 0,0,0,0           ; name, kind, parameters
%%a:
  db %1
  times 11-($-%%a) db 0
  db %2,%3,%4,%5,%6
%endmacro
%macro acc 2                    ; a condition: jump, set, move
  %strcat _a 'j',%1
  ai _a,AH_jcc,%2
  %strcat _a 'set',%1
  ai _a,AH_set,0x90+%2
  %strcat _a 'cmov',%1
  ai _a,AH_gr,0x40+%2
%endmacro
%macro a4 2                     ; an SSE operation on packed and single floats, of both sizes
  %strcat _a %1,'ps'
  ai _a,AH_sse,0,%2
  %strcat _a %1,'pd'
  ai _a,AH_sse,0x66,%2
  %strcat _a %1,'ss'
  ai _a,AH_sse,0xF3,%2
  %strcat _a %1,'sd'
  ai _a,AH_sse,0xF2,%2
%endmacro
%macro asx 2                     ; an integer one
  ai %1,AH_sse,0x66,%2
%endmacro
as_table:
  ai 'mov',AH_mov
  ai 'call',AH_jmp,0xE8,2
  ai 'pop',AH_pop
  ai 'db',AH_data,1
  ai 'cmp',AH_alu,7
  ai 'push',AH_push
  ai 'lea',AH_lea
  ai 'jmp',AH_jmp,0xE9,4
  ai 'ret',AH_ret
  ai 'sub',AH_alu,5
  ai 'add',AH_alu,0
  ai 'test',AH_test
  ai 'and',AH_alu,4
  ai 'xor',AH_alu,6
  ai 'or',AH_alu,1
  ai 'inc',AH_un,0xFE,0
  ai 'dec',AH_un,0xFE,1
  ai 'adc',AH_alu,2
  ai 'sbb',AH_alu,3
  ai 'dw',AH_data,2
  ai 'dd',AH_data,4
  ai 'dq',AH_data,8
  ai 'resb',AH_res,1
  ai 'resw',AH_res,2
  ai 'resd',AH_res,4
  ai 'resq',AH_res,8
  ai 'times',AH_times
  ai 'align',AH_align
  ai 'absolute',AH_abs
  ai 'incbin',AH_incbin
  ai 'bits',AH_mode,1
  ai 'default',AH_mode,1
  ai 'asm',AH_mode,2
  ai 'section',AH_section
  ai 'global',AH_mode
  ai 'rep',AH_pre,0xF3
  ai 'repe',AH_pre,0xF3
  ai 'repz',AH_pre,0xF3
  ai 'repne',AH_pre,0xF2
  ai 'repnz',AH_pre,0xF2
  ai 'lock',AH_pre,0xF0
  acc 'o',0
  acc 'no',1
  acc 'b',2
  acc 'c',2
  acc 'nae',2
  acc 'ae',3
  acc 'nb',3
  acc 'nc',3
  acc 'e',4
  acc 'z',4
  acc 'ne',5
  acc 'nz',5
  acc 'be',6
  acc 'na',6
  acc 'a',7
  acc 'nbe',7
  acc 's',8
  acc 'ns',9
  acc 'p',10
  acc 'pe',10
  acc 'np',11
  acc 'po',11
  acc 'l',12
  acc 'nge',12
  acc 'ge',13
  acc 'nl',13
  acc 'le',14
  acc 'ng',14
  acc 'g',15
  acc 'nle',15
  ai 'movzx',AH_movx,0xB6
  ai 'movsx',AH_movx,0xBE
  ai 'movsxd',AH_sxd
  ai 'not',AH_un,0xF6,2
  ai 'neg',AH_un,0xF6,3
  ai 'mul',AH_un,0xF6,4
  ai 'imul',AH_imul,0xF6,5
  ai 'div',AH_un,0xF6,6
  ai 'idiv',AH_un,0xF6,7
  ai 'rol',AH_sh,0
  ai 'ror',AH_sh,1
  ai 'rcl',AH_sh,2
  ai 'rcr',AH_sh,3
  ai 'shl',AH_sh,4
  ai 'sal',AH_sh,4
  ai 'shr',AH_sh,5
  ai 'sar',AH_sh,7
  ai 'shld',AH_shd,0xA4
  ai 'shrd',AH_shd,0xAC
  ai 'bt',AH_bt,4
  ai 'bts',AH_bt,5
  ai 'btr',AH_bt,6
  ai 'btc',AH_bt,7
  ai 'bsf',AH_gr,0xBC
  ai 'bsr',AH_gr,0xBD
  ai 'popcnt',AH_gr,0xB8,0xF3
  ai 'tzcnt',AH_gr,0xBC,0xF3
  ai 'lzcnt',AH_gr,0xBD,0xF3
  ai 'bswap',AH_bswap
  ai 'xchg',AH_xchg
  ai 'xadd',AH_eg,0xC0
  ai 'cmpxchg',AH_eg,0xB0
  ai 'cmpxchg16b',AH_grp,0xC7,1,0,1
  ai 'loop',AH_loop,0xE2
  ai 'loope',AH_loop,0xE1
  ai 'loopz',AH_loop,0xE1
  ai 'loopne',AH_loop,0xE0
  ai 'loopnz',AH_loop,0xE0
  ai 'jrcxz',AH_loop,0xE3
  ai 'int',AH_int
  ai 'in',AH_in,0xEC
  ai 'out',AH_in,0xEE
  ai 'sldt',AH_grp,0,0,3
  ai 'str',AH_grp,0,1,2
  ai 'lldt',AH_grp,0,2,1
  ai 'ltr',AH_grp,0,3,1
  ai 'sgdt',AH_grp,1,0
  ai 'sidt',AH_grp,1,1
  ai 'lgdt',AH_grp,1,2
  ai 'lidt',AH_grp,1,3
  ai 'invlpg',AH_grp,1,7
  ai 'fxsave',AH_grp,0xAE,0
  ai 'fxrstor',AH_grp,0xAE,1
  ai 'ldmxcsr',AH_grp,0xAE,2
  ai 'stmxcsr',AH_grp,0xAE,3
  ai 'clflush',AH_grp,0xAE,7
  ai 'prefetchnta',AH_grp,0x18,0
  ai 'prefetcht0',AH_grp,0x18,1
  ai 'rdrand',AH_grp,0xC7,6,2
  ai 'rdseed',AH_grp,0xC7,7,2
%macro a0 2+                    ; name, its bytes
%%a:
  db %1
  times 11-($-%%a) db 0
  db AH_none,%%e-%%b
%%b:
  db %2
%%e:
  times 3-($-%%b) db 0
%endmacro
  a0 'nop',0x90
  a0 'clc',0xF8
  a0 'stc',0xF9
  a0 'cmc',0xF5
  a0 'cld',0xFC
  a0 'std',0xFD
  a0 'cli',0xFA
  a0 'sti',0xFB
  a0 'hlt',0xF4
  a0 'int3',0xCC
  a0 'leave',0xC9
  a0 'iretq',0x48,0xCF
  a0 'syscall',0x0F,0x05
  a0 'ud2',0x0F,0x0B
  a0 'cpuid',0x0F,0xA2
  a0 'rdtsc',0x0F,0x31
  a0 'rdtscp',0x0F,0x01,0xF9
  a0 'rdmsr',0x0F,0x32
  a0 'wrmsr',0x0F,0x30
  a0 'wbinvd',0x0F,0x09
  a0 'xgetbv',0x0F,0x01,0xD0
  a0 'swapgs',0x0F,0x01,0xF8
  a0 'pause',0xF3,0x90
  a0 'mfence',0x0F,0xAE,0xF0
  a0 'lfence',0x0F,0xAE,0xE8
  a0 'sfence',0x0F,0xAE,0xF8
  a0 'pushf',0x9C
  a0 'pushfq',0x9C
  a0 'popf',0x9D
  a0 'popfq',0x9D
  a0 'lahf',0x9F
  a0 'sahf',0x9E
  a0 'cbw',0x66,0x98
  a0 'cwde',0x98
  a0 'cdqe',0x48,0x98
  a0 'cwd',0x66,0x99
  a0 'cdq',0x99
  a0 'cqo',0x48,0x99
  a0 'movsb',0xA4
  a0 'movsw',0x66,0xA5
  a0 'movsq',0x48,0xA5
  a0 'cmpsb',0xA6
  a0 'cmpsw',0x66,0xA7
  a0 'cmpsq',0x48,0xA7
  a0 'stosb',0xAA
  a0 'stosw',0x66,0xAB
  a0 'stosd',0xAB
  a0 'stosq',0x48,0xAB
  a0 'lodsb',0xAC
  a0 'lodsw',0x66,0xAD
  a0 'lodsd',0xAD
  a0 'lodsq',0x48,0xAD
  a0 'scasb',0xAE
  a0 'scasw',0x66,0xAF
  a0 'scasd',0xAF
  a0 'scasq',0x48,0xAF
  ai 'movsd',AH_dual,0,0,0xA5
  ai '-',AH_sse,0xF2,0x10,0x11
  ai 'cmpsd',AH_dual,0,0,0xA7
  ai '-',AH_sse,0xF2,0xC2,0,1
  ai 'movss',AH_sse,0xF3,0x10,0x11
  ai 'movups',AH_sse,0,0x10,0x11
  ai 'movupd',AH_sse,0x66,0x10,0x11
  ai 'movaps',AH_sse,0,0x28,0x29
  ai 'movapd',AH_sse,0x66,0x28,0x29
  ai 'movdqa',AH_sse,0x66,0x6F,0x7F
  ai 'movdqu',AH_sse,0xF3,0x6F,0x7F
  ai 'movlps',AH_sse,0,0x12,0x13,8
  ai 'movhps',AH_sse,0,0x16,0x17,8
  ai 'movlpd',AH_sse,0x66,0x12,0x13,8
  ai 'movhpd',AH_sse,0x66,0x16,0x17,8
  ai 'movhlps',AH_sse,0,0x12,0,64
  ai 'movlhps',AH_sse,0,0x16,0,64
  ai 'movd',AH_movd,4
  ai 'movq',AH_movd,8
  a4 'add',0x58
  a4 'mul',0x59
  a4 'sub',0x5C
  a4 'min',0x5D
  a4 'div',0x5E
  a4 'max',0x5F
  a4 'sqrt',0x51
  ai 'rcpps',AH_sse,0,0x53
  ai 'rcpss',AH_sse,0xF3,0x53
  ai 'rsqrtps',AH_sse,0,0x52
  ai 'rsqrtss',AH_sse,0xF3,0x52
  ai 'andps',AH_sse,0,0x54
  ai 'andpd',AH_sse,0x66,0x54
  ai 'andnps',AH_sse,0,0x55
  ai 'andnpd',AH_sse,0x66,0x55
  ai 'orps',AH_sse,0,0x56
  ai 'orpd',AH_sse,0x66,0x56
  ai 'xorps',AH_sse,0,0x57
  ai 'xorpd',AH_sse,0x66,0x57
  ai 'unpcklps',AH_sse,0,0x14
  ai 'unpckhps',AH_sse,0,0x15
  ai 'unpcklpd',AH_sse,0x66,0x14
  ai 'unpckhpd',AH_sse,0x66,0x15
  ai 'shufps',AH_sse,0,0xC6,0,1
  ai 'shufpd',AH_sse,0x66,0xC6,0,1
  ai 'cmpps',AH_sse,0,0xC2,0,1
  ai 'cmppd',AH_sse,0x66,0xC2,0,1
  ai 'cmpss',AH_sse,0xF3,0xC2,0,1
  ai 'comiss',AH_sse,0,0x2F
  ai 'comisd',AH_sse,0x66,0x2F
  ai 'ucomiss',AH_sse,0,0x2E
  ai 'ucomisd',AH_sse,0x66,0x2E
  ai 'cvtss2sd',AH_sse,0xF3,0x5A
  ai 'cvtsd2ss',AH_sse,0xF2,0x5A
  ai 'cvtps2pd',AH_sse,0,0x5A
  ai 'cvtpd2ps',AH_sse,0x66,0x5A
  ai 'cvtdq2ps',AH_sse,0,0x5B
  ai 'cvtps2dq',AH_sse,0x66,0x5B
  ai 'cvttps2dq',AH_sse,0xF3,0x5B
  ai 'cvtdq2pd',AH_sse,0xF3,0xE6
  ai 'cvttpd2dq',AH_sse,0x66,0xE6
  ai 'cvtsi2ss',AH_sse,0xF3,0x2A,0,4
  ai 'cvtsi2sd',AH_sse,0xF2,0x2A,0,4
  ai 'cvtss2si',AH_sse,0xF3,0x2D,0,2
  ai 'cvtsd2si',AH_sse,0xF2,0x2D,0,2
  ai 'cvttss2si',AH_sse,0xF3,0x2C,0,2
  ai 'cvttsd2si',AH_sse,0xF2,0x2C,0,2
  ai 'movmskps',AH_sse,0,0x50,0,66
  ai 'movmskpd',AH_sse,0x66,0x50,0,66
  ai 'pmovmskb',AH_sse,0x66,0xD7,0,194
  ai 'pshufd',AH_sse,0x66,0x70,0,1
  ai 'pshufhw',AH_sse,0xF3,0x70,0,1
  ai 'pshuflw',AH_sse,0xF2,0x70,0,1
  ai 'movntps',AH_sse,0,0,0x2B
  ai 'movntdq',AH_sse,0x66,0,0xE7
  asx 'punpcklbw',0x60
  asx 'punpcklwd',0x61
  asx 'punpckldq',0x62
  asx 'packsswb',0x63
  asx 'pcmpgtb',0x64
  asx 'pcmpgtw',0x65
  asx 'pcmpgtd',0x66
  asx 'packuswb',0x67
  asx 'punpckhbw',0x68
  asx 'punpckhwd',0x69
  asx 'punpckhdq',0x6A
  asx 'packssdw',0x6B
  asx 'punpcklqdq',0x6C
  asx 'punpckhqdq',0x6D
  asx 'pcmpeqb',0x74
  asx 'pcmpeqw',0x75
  asx 'pcmpeqd',0x76
  asx 'paddq',0xD4
  asx 'pmullw',0xD5
  asx 'psubusb',0xD8
  asx 'psubusw',0xD9
  asx 'pminub',0xDA
  asx 'pand',0xDB
  asx 'paddusb',0xDC
  asx 'paddusw',0xDD
  asx 'pmaxub',0xDE
  asx 'pandn',0xDF
  asx 'pavgb',0xE0
  asx 'pavgw',0xE3
  asx 'pmulhuw',0xE4
  asx 'pmulhw',0xE5
  asx 'psubsb',0xE8
  asx 'psubsw',0xE9
  asx 'pminsw',0xEA
  asx 'por',0xEB
  asx 'paddsb',0xEC
  asx 'paddsw',0xED
  asx 'pmaxsw',0xEE
  asx 'pxor',0xEF
  asx 'pmuludq',0xF4
  asx 'pmaddwd',0xF5
  asx 'psadbw',0xF6
  asx 'psubb',0xF8
  asx 'psubw',0xF9
  asx 'psubd',0xFA
  asx 'psubq',0xFB
  asx 'paddb',0xFC
  asx 'paddw',0xFD
  asx 'paddd',0xFE
  ai 'psllw',AH_ssesh,0,0xF1,0x71,6
  ai 'pslld',AH_ssesh,0,0xF2,0x72,6
  ai 'psllq',AH_ssesh,0,0xF3,0x73,6
  ai 'psrlw',AH_ssesh,0,0xD1,0x71,2
  ai 'psrld',AH_ssesh,0,0xD2,0x72,2
  ai 'psrlq',AH_ssesh,0,0xD3,0x73,2
  ai 'psraw',AH_ssesh,0,0xE1,0x71,4
  ai 'psrad',AH_ssesh,0,0xE2,0x72,4
  ai 'pslldq',AH_ssesh,0,0,0x73,7
  ai 'psrldq',AH_ssesh,0,0,0x73,3
  ai 'pshufb',AH_sse,0x66,0x00,0,16
  ai 'pmulld',AH_sse,0x66,0x40,0,16
  ai 'pminsd',AH_sse,0x66,0x39,0,16
  ai 'pmaxsd',AH_sse,0x66,0x3D,0,16
  ai 'roundps',AH_sse,0x66,0x08,0,33
  ai 'roundss',AH_sse,0x66,0x0A,0,33
  ai 'roundsd',AH_sse,0x66,0x0B,0,33
  a0 'fninit',0xDB,0xE3
  a0 'fsin',0xD9,0xFE
  a0 'fcos',0xD9,0xFF
  a0 'fsincos',0xD9,0xFB
  a0 'fptan',0xD9,0xF2
  a0 'fpatan',0xD9,0xF3
  a0 'fsqrt',0xD9,0xFA
  a0 'fabs',0xD9,0xE1
  a0 'fchs',0xD9,0xE0
  a0 'fldpi',0xD9,0xEB
  a0 'fld1',0xD9,0xE8
  a0 'fldz',0xD9,0xEE
  a0 'fldl2e',0xD9,0xEA
  a0 'fyl2x',0xD9,0xF1
  a0 'f2xm1',0xD9,0xF0
  a0 'fscale',0xD9,0xFD
  a0 'fprem',0xD9,0xF8
  a0 'frndint',0xD9,0xFC
  a0 'faddp',0xDE,0xC1
  a0 'fmulp',0xDE,0xC9
  a0 'fsubrp',0xDE,0xE1
  a0 'fsubp',0xDE,0xE9
  a0 'fdivrp',0xDE,0xF1
  a0 'fdivp',0xDE,0xF9
  ai 'fld',AH_x87,0xD9,0,0xDD,0
  ai '-',0,0,0,0xD9,0xC0        ; word (0: there is none); st
  ai 'fst',AH_x87,0xD9,2,0xDD,2
  ai '-',0,0,0,0xDD,0xD0
  ai 'fstp',AH_x87,0xD9,3,0xDD,3
  ai '-',0,0,0,0xDD,0xD8
  ai 'fxch',AH_x87,0,0,0,0
  ai '-',0,0,0,0xD9,0xC8
  ai 'fild',AH_x87,0xDB,0,0xDF,5
  ai '-',0,0xDF,0,0,0
  ai 'fistp',AH_x87,0xDB,3,0xDF,7
  ai '-',0,0xDF,3,0,0
  ai 'fadd',AH_x87,0xD8,0,0xDC,0
  ai '-',0,0,0,0xD8,0xC0
  ai 'fmul',AH_x87,0xD8,1,0xDC,1
  ai '-',0,0,0,0xD8,0xC8
  ai 'fsub',AH_x87,0xD8,4,0xDC,4
  ai '-',0,0,0,0xD8,0xE0
  ai 'fdiv',AH_x87,0xD8,6,0xDC,6
  ai '-',0,0,0,0xD8,0xF0
  db 0

%macro ar 4                     ; register: name, kind, bytes, number (and O_F, times 16)
%%a:
  db %1
  times 5-($-%%a) db 0
  db %2,%3,%4
%endmacro
as_regs:
  ar 'rax',1,8,0
  ar 'rcx',1,8,1
  ar 'rdx',1,8,2
  ar 'rbx',1,8,3
  ar 'rsp',1,8,4
  ar 'rbp',1,8,5
  ar 'rsi',1,8,6
  ar 'rdi',1,8,7
  ar 'eax',1,4,0
  ar 'ecx',1,4,1
  ar 'edx',1,4,2
  ar 'ebx',1,4,3
  ar 'esp',1,4,4
  ar 'ebp',1,4,5
  ar 'esi',1,4,6
  ar 'edi',1,4,7
  ar 'ax',1,2,0
  ar 'cx',1,2,1
  ar 'dx',1,2,2
  ar 'bx',1,2,3
  ar 'sp',1,2,4
  ar 'bp',1,2,5
  ar 'si',1,2,6
  ar 'di',1,2,7
  ar 'al',1,1,0
  ar 'cl',1,1,1
  ar 'dl',1,1,2
  ar 'bl',1,1,3
  ar 'ah',1,1,0x14
  ar 'ch',1,1,0x15
  ar 'dh',1,1,0x16
  ar 'bh',1,1,0x17
  ar 'spl',1,1,0x24
  ar 'bpl',1,1,0x25
  ar 'sil',1,1,0x26
  ar 'dil',1,1,0x27
%assign _i 8
%rep 8
  %defstr _n _i
  %strcat _a 'r',_n
  ar _a,1,8,_i
  %strcat _a 'r',_n,'d'
  ar _a,1,4,_i
  %strcat _a 'r',_n,'w'
  ar _a,1,2,_i
  %strcat _a 'r',_n,'b'
  ar _a,1,1,_i
  %assign _i _i+1
%endrep
%assign _i 0
%rep 16
  %defstr _n _i
  %strcat _a 'xmm',_n
  ar _a,4,0,_i
  %assign _i _i+1
%endrep
  ar 'es',5,2,0
  ar 'cs',5,2,1
  ar 'ss',5,2,2
  ar 'ds',5,2,3
  ar 'fs',5,2,4
  ar 'gs',5,2,5
  ar 'cr0',6,8,0
  ar 'cr2',6,8,2
  ar 'cr3',6,8,3
  ar 'cr4',6,8,4
  ar 'cr8',6,8,8
  ar 'dr0',7,8,0
  ar 'dr1',7,8,1
  ar 'dr2',7,8,2
  ar 'dr3',7,8,3
  ar 'dr6',7,8,6
  ar 'dr7',7,8,7
%assign _i 0
%rep 8
  %defstr _n _i
  %strcat _a 'st',_n
  ar _a,8,0,_i
  %assign _i _i+1
%endrep
  dq 0
