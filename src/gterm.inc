; ---- graphics terminal: the console drawn in pixels, for fumeos, programs and the firmware ----
; A Mac shows either firmware text or graphics, never both. FumeOS draws its own text instead,
; with DejaVu Sans Mono rendered to bitmaps (fonts/term.bin, tools/mkfont.swift), and installs
; its own text-output protocol as the system table's ConOut, so every caller lands here.
; A serial port, when there is one, gets the same text (as a terminal would, with escape codes).
%ifndef ARM
GT_CONP   equ 512               ; our protocol and its mode, inside svct's page: programs may read it
GT_MODE   equ 600
GT_NFN    equ 9                 ; its functions
FONT_GLYPHS equ 191             ; code points 32-126 and 160-255

gt_init:                        ; CF if there is no framebuffer to draw on: the firmware's console stays
  push rbx
  push r12
  call gt_geom
  jc .r
  cmp qword [ccp],0             ; a Mac: graphics, for good
  je .nocc
  proto CCSetMode,[ccp],1
.nocc:
  mov qword [gt_ser],0
  bs LocateProtocol,@g_serial,0,@gt_ser
  test rax,rax
  jz .ser
  mov qword [gt_ser],0
.ser:
  lea rdi,[svct+GT_CONP]        ; the protocol: function table, then the mode it points to
  lea rax,[co_reset]
  stosq
  lea rax,[co_output]
  stosq
  lea rax,[co_test]
  stosq
  lea rax,[co_query]
  stosq
  lea rax,[co_setmode]
  stosq
  lea rax,[co_setattr]
  stosq
  lea rax,[co_clear]
  stosq
  lea rax,[co_setpos]
  stosq
  lea rax,[co_enacur]
  stosq
  lea rax,[svct+GT_MODE]
  stosq
  lea rdi,[svct+GT_MODE]
  mov dword [rdi],1             ; MaxMode
  mov dword [rdi+4],0           ; Mode
  mov dword [rdi+8],7           ; Attribute
  mov byte [rdi+20],1           ; CursorVisible
  mov qword [gt_attr],7
  mov qword [gt_cur],1
  mov rax,[CONOUT]
  mov [ocon],rax
  lea rax,[svct+GT_CONP]
  mov [CONOUT],rax
  mov rbx,[ST]                  ; and the system table's ConOut, for programs and the firmware
  mov rax,cr0
  mov r12,rax
  btr rax,16                    ; the table may sit in read-only memory
  mov cr0,rax
  lea rax,[svct+GT_CONP]
  mov [rbx+64],rax
  mov dword [rbx+16],0
  mov cr0,r12
  mov edx,[rbx+12]
  ecall K_BS,344,rbx,rdx,@gt_crc     ; CalculateCrc32 over the header
  mov rax,cr0
  btr rax,16
  mov cr0,rax
  mov eax,[gt_crc]
  mov [rbx+16],eax
  mov cr0,r12
  mov byte [gt_on],1
%ifndef NOWC
  call gt_fast
%endif
  call gt_clearall
  clc
.r:
  pop r12
  pop rbx
  ret

gt_off:                         ; the firmware's console back, for a version started from this one
  cmp qword [gt_on],0
  je .r
  push rbx
  push r12
  mov rax,[ocon]
  mov [CONOUT],rax
  mov rbx,[ST]
  mov rax,cr0
  mov r12,rax
  btr rax,16
  mov cr0,rax
  mov rax,[ocon]
  mov [rbx+64],rax
  mov dword [rbx+16],0
  mov cr0,r12
  mov edx,[rbx+12]
  ecall K_BS,344,rbx,rdx,@gt_crc
  mov rax,cr0
  btr rax,16
  mov cr0,rax
  mov eax,[gt_crc]
  mov [rbx+16],eax
  mov cr0,r12
  mov qword [gt_on],0
  pop r12
  pop rbx
.r: ret

; ---- a fast screen: the framebuffer write-combining ----
; Firmware leaves screen memory uncached, so every pixel is its own trip over the bus. PAT entry 4
; (normally a second write-back) becomes write-combining on every core, and the framebuffer's
; pages select it: in the firmware's map (large pages split where only part is the screen) and,
; through map_range, in the program's.
gt_fast:
  push rbx
  mov eax,1
  cpuid
  bt edx,16                     ; PAT
  jnc .r
  mov ecx,0x277
  rdmsr
  and edx,0xFFFFFF00
  or edx,1                      ; PA4 = WC
  mov [gt_pat],eax
  mov [gt_pat+4],edx
  lea rcx,[gt_pat]
  call gt_patap
  bs LocateProtocol,@g_mp,0,@mpp    ; the other cores too
  test rax,rax
  jnz .one
  lea rbx,[gt_patap]
  proto 0x10,[mpp],rbx,0,0,2000000,@gt_pat,0
.one:
  mov rax,[gop]
  mov rax,[rax+24]
  mov rsi,[rax+24]              ; FrameBufferBase
  mov rdi,[rax+32]              ; FrameBufferSize
  add rdi,rsi
  pushfq
  cli
  call wc_fw
  popfq
  mov byte [gt_wc],1
  mov qword [gt_jump],1         ; scrolling is cheap now: a line at a time
.r:
  pop rbx
  ret

gt_patap:                       ; rcx = the PAT value: load it here (also run on the other cores)
  mov eax,[rcx]
  mov edx,[rcx+4]
  mov ecx,0x277
  wbinvd
  wrmsr
  wbinvd
  mov rax,cr4                   ; and forget cached translations
  mov rcx,rax
  btr rax,7
  mov cr4,rax
  mov cr4,rcx
  mov rax,cr3                   ; without global pages that forgets nothing, but this does
  mov cr3,rax
  ret

wc_fw:                          ; [rsi, rdi) write-combining in the firmware's own map. Interrupts off
  push rbx
  push r12
  push r13
  push r14
  mov r13,ADDRM
  and rsi,-4096
  mov rax,cr0
  mov r14,rax
  btr rax,16                    ; its tables may be read-only
  mov cr0,rax
.l:
  cmp rsi,rdi
  jae .done
  mov rbx,cr3
  and rbx,r13
  mov r12d,39
.lvl:                           ; rbx = this level's table: find the entry for rsi
  mov ecx,r12d
  mov rax,rsi
  shr rax,cl
  and eax,511
  lea rbx,[rbx+rax*8]
  mov rax,[rbx]
  test al,1
  jz .next                      ; not mapped
  cmp r12d,12
  je .pte
  cmp r12d,39
  je .down
  test al,0x80
  jz .down
  mov edx,1                     ; a large page: all screen, or only partly?
  shl rdx,cl
  lea r8,[rdx-1]
  test rsi,r8
  jnz .split
  lea r8,[rsi+rdx]
  cmp r8,rdi
  ja .split
  bts rax,12                    ; PAT bit of a large page
  and rax,~0x18                 ; PWT, PCD off: entry 4
  mov [rbx],rax
  add rsi,rdx
  jmp .l
.split:
  call wc_split
  jc .done
  jmp .l                        ; and walk again
.down:
  and rax,r13
  mov rbx,rax
  sub r12d,9
  jmp .lvl
.pte:
  or rax,0x80                   ; PAT bit of a 4K page
  and rax,~0x18
  mov [rbx],rax
.next:
  add rsi,4096
  jmp .l
.done:
  mov cr0,r14
  mov rax,cr4
  mov rcx,rax
  btr rax,7
  mov cr4,rax
  mov cr4,rcx
  mov rax,cr3                   ; without global pages that forgets nothing, but this does
  mov cr3,rax
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

wc_split:                       ; rbx = a large entry, r12d = its level (30 or 21): 512 smaller ones
  push rsi
  push rdi
  bs AllocatePages,0,4,1,@gt_pg     ; EfiBootServicesData: the firmware's map keeps it
  test rax,rax
  jnz .no
  mov rax,[rbx]
  mov rdi,[gt_pg]
  mov ecx,r12d
  sub ecx,9
  mov edx,1
  shl rdx,cl                    ; the smaller size
  cmp r12d,30
  je .g2m
  mov r8,rax                    ; 2 MB -> 4K: address, flags, PAT moves from bit 12 to bit 7
  mov r9,0x000FFFFFFFE00000
  and r8,r9
  mov r9,rax
  mov r10,0x8000000000000FFF
  and r9,r10
  btr r9,7
  bt rax,12
  jnc .f
  bts r9,7
.f:
  or r8,r9
  jmp .fill
.g2m:
  mov r8,rax                    ; 1 GB -> 2 MB: the same entry, stepping
.fill:
  xor ecx,ecx
.s:
  mov [rdi+rcx*8],r8
  add r8,rdx
  inc ecx
  cmp ecx,512
  jb .s
  mov rdx,0x8000000000000007    ; the entry now points at the table, keeping access and no-execute
  and rax,rdx
  or rax,rdi
  mov [rbx],rax
  mov rax,cr4
  mov rcx,rax
  btr rax,7
  mov cr4,rax
  mov cr4,rcx
  mov rax,cr3                   ; without global pages that forgets nothing, but this does
  mov cr3,rax
  clc
  pop rdi
  pop rsi
  ret
.no:
  stc
  pop rdi
  pop rsi
  ret

gt_geom:                        ; read the screen's mode and lay the cells out. CF if unusable
  push rbx
  bs LocateProtocol,@g_gop,0,@gop
  test rax,rax
  jnz .no
  mov rax,[gop]
  mov rax,[rax+24]              ; Mode
  mov rbx,[rax+8]               ; Info
  mov rcx,[rax+24]              ; FrameBufferBase
  test rcx,rcx
  jz .no
  mov edx,[rbx+12]              ; PixelFormat: 0 RGBX, 1 BGRX, else no framebuffer to write
  cmp edx,1
  ja .no
  mov [gt_fb],rcx
  mov [gt_fmt],rdx
  mov eax,[rbx+4]
  mov [gt_w],rax
  mov eax,[rbx+8]
  mov [gt_h],rax
  mov eax,[rbx+32]
  shl rax,2
  mov [gt_pitch],rax
  lea rax,[font]
  mov qword [gt_cw],8
  mov qword [gt_chh],16
  mov qword [gt_gsz],64
%ifndef BIGFONT                 ; (tests: the larger font on QEMU's screen)
  cmp qword [gt_h],25*32        ; the larger font wherever it still fits 80x25 (a Mac's screen)
  jb .f
%endif
%ifndef BIGFONT
  cmp qword [gt_w],80*16
  jb .f
%endif
  add rax,FONT_GLYPHS*64
  mov qword [gt_cw],16
  mov qword [gt_chh],32
  mov qword [gt_gsz],256
.f:
  mov [gt_font],rax
  mov rax,[gt_w]
  xor edx,edx
  mov rcx,[gt_cw]
  div rcx
  mov [gt_cols],rax
  imul rax,rcx
  mov rdx,[gt_w]
  sub rdx,rax
  shr rdx,1
  mov [gt_ox],rdx
  mov rax,[gt_h]
  xor edx,edx
  mov rcx,[gt_chh]
  div rcx
  mov [gt_rows],rax
  imul rax,rcx
  mov rdx,[gt_h]
  sub rdx,rax
  shr rdx,1
  mov [gt_oy],rdx
  cmp qword [gt_cols],20
  jb .no
  cmp qword [gt_rows],8
  jb .no
  mov eax,1                     ; scrolling redraws everything: uncached, a few lines at a time
  cmp byte [gt_wc],0
  jne .j
  mov rax,[gt_rows]
  shr rax,3
  jnz .j
  inc eax
.j:
  mov [gt_jump],rax
  mov rax,[gt_cols]
  imul rax,[gt_rows]
  cmp rax,[gt_cap]
  jbe .have
  mov [gt_cap],rax
  shl rax,2
  bs AllocatePool,2,rax,@gt_grid
  test rax,rax
  jnz .no
.have:
  mov qword [gt_bkey],-1
  mov rax,[gt_cx]               ; keep the cursor on the screen
  cmp rax,[gt_cols]
  jb .cx
  mov qword [gt_cx],0
.cx:
  mov rax,[gt_cy]
  cmp rax,[gt_rows]
  jb .cy
  mov rax,[gt_rows]
  dec rax
  mov [gt_cy],rax
.cy:
  clc
  pop rbx
  ret
.no:
  stc
  pop rbx
  ret

gt_after:                       ; a program had the screen: the mode may have changed, the text is gone
  cmp byte [gt_on],0
  je .r
  push qword [gt_cols]
  push qword [gt_rows]
  call gt_geom
  pop rdx
  pop rcx
  jc .r
  cmp rcx,[gt_cols]
  jne .clr
  cmp rdx,[gt_rows]
  jne .clr
  cmp qword [ccp],0
  je .nocc
  proto CCSetMode,[ccp],1
.nocc:
  jmp gt_redraw
.clr:
  jmp gt_clearall               ; another layout: start afresh
.r: ret

; ---- the protocol: EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL, Microsoft x64 convention ----
co_reset:
  call gt_clearall
  xor eax,eax
  ret
co_test:
  xor eax,eax
  ret
co_query:                       ; rdx = mode, r8 = *columns, r9 = *rows
  test rdx,rdx
  jnz co_unsup
  mov rax,[gt_cols]
  mov [r8],rax
  mov rax,[gt_rows]
  mov [r9],rax
  xor eax,eax
  ret
co_setmode:
  test rdx,rdx
  jnz co_unsup
  call gt_clearall
  xor eax,eax
  ret
co_unsup:
  mov rax,0x8000000000000003
  ret
co_setattr:                     ; rdx = attribute
  and edx,0x7F
  mov [gt_attr],rdx
  mov [svct+GT_MODE+8],edx
  cmp qword [gt_ser],0          ; and for the serial terminal: ESC[0m, bold if bright, ESC[3xm, ESC[4ym
  je .r
  push rbx
  push rsi
  mov ebx,edx
  push rsi
  call .reset
  db 27,'[0m',0
.reset:
  pop rsi
  call gt_serstr
  pop rsi
  test bl,8
  jz .nb
  push rsi
  call .bold
  db 27,'[1m',0
.bold:
  pop rsi
  call gt_serstr
  pop rsi
.nb:
  lea rsi,[gt_ansi]
  mov al,27
  call gt_serb
  mov al,'['
  call gt_serb
  mov al,'3'
  call gt_serb
  mov eax,ebx
  and eax,7
  mov al,[rsi+rax]
  call gt_serb
  mov al,'m'
  call gt_serb
  mov eax,ebx
  shr eax,4
  and eax,7
  jz .nbg
  push rax
  mov al,27
  call gt_serb
  mov al,'['
  call gt_serb
  mov al,'4'
  call gt_serb
  pop rax
  mov al,[rsi+rax]
  call gt_serb
  mov al,'m'
  call gt_serb
.nbg:
  call gt_serflush
  pop rsi
  pop rbx
.r:
  xor eax,eax
  ret
gt_ansi: db '04261537'          ; EFI colour -> ANSI colour digit
co_clear:
  call gt_clearall
  push rsi
  call .esc
  db 27,'[2J',27,'[1;1H',0
.esc:
  pop rsi
  call gt_serstr
  pop rsi
  xor eax,eax
  ret
co_enacur:                      ; rdx = visible
  call gt_curoff
  and edx,1
  mov [gt_cur],rdx
  mov [svct+GT_MODE+20],dl
  call gt_curon
  xor eax,eax
  ret
co_setpos:                      ; rdx = column, r8 = row
  cmp rdx,[gt_cols]
  jae co_unsup
  cmp r8,[gt_rows]
  jae co_unsup
  call gt_curoff
  mov [gt_cx],rdx
  mov [gt_cy],r8
  call gt_curon
  push rax                      ; and the serial terminal: ESC [ row ; column H
  push rdx
  push r8
  mov al,27
  call gt_serb
  mov al,'['
  call gt_serb
  lea eax,[r8+1]
  call gt_serdec
  mov al,';'
  call gt_serb
  lea eax,[rdx+1]
  call gt_serdec
  mov al,'H'
  call gt_serb
  call gt_serflush
  pop r8
  pop rdx
  pop rax
  xor eax,eax
  ret
co_output:                      ; rdx = UTF-16 string
  push rbx
  push rsi
  mov rsi,rdx
  call gt_curoff
.l:
  movzx eax,word [rsi]
  test eax,eax
  jz .e
  add rsi,2
  push rax
  call gt_serc
  pop rax
  call log_c
  call gt_putc
  jmp .l
.e:
  call gt_curon
  call gt_serflush
  pop rsi
  pop rbx
  xor eax,eax
  ret

; ---- drawing ----
gt_putc:                        ; eax = UTF-16 unit. Preserves all but rax
  push rcx
  push rdx
  cmp eax,13
  je .cr
  cmp eax,10
  je .lf
  cmp eax,8
  je .bs
  mov rcx,[gt_cx]
  mov rdx,[gt_cy]
  push rax
  mov rax,rdx
  imul rax,[gt_cols]
  add rax,rcx
  shl rax,2
  add rax,[gt_grid]
  mov rdx,[gt_attr]
  shl edx,16
  or edx,[rsp]
  mov [rax],edx
  pop rax
  mov rdx,[gt_cy]
  call gt_cell
  inc qword [gt_cx]
  mov rax,[gt_cx]
  cmp rax,[gt_cols]
  jb .r
  mov qword [gt_cx],0           ; the line is full: carry on below
  jmp .down
.cr:
  mov qword [gt_cx],0
  jmp .r
.bs:
  cmp qword [gt_cx],0
  je .r
  dec qword [gt_cx]
  jmp .r
.lf:
.down:
  inc qword [gt_cy]
  mov rax,[gt_cy]
  cmp rax,[gt_rows]
  jb .r
  call gt_scroll
.r:
  pop rdx
  pop rcx
  ret

gt_scroll:                      ; the cursor fell off the bottom: move the text up gt_jump lines
  push rcx
  push rsi
  push rdi
  mov rax,[gt_cy]
  sub rax,[gt_rows]
  inc rax
  cmp rax,[gt_jump]
  jae .n
  mov rax,[gt_jump]
.n:
  cmp rax,[gt_rows]
  jbe .n2
  mov rax,[gt_rows]
.n2:
  sub [gt_cy],rax
  mov rcx,[gt_rows]
  sub rcx,rax
  imul rcx,[gt_cols]            ; cells that stay
  imul rax,[gt_cols]
  mov rdi,[gt_grid]
  lea rsi,[rdi+rax*4]
  rep movsd
  mov rcx,rax                   ; the new lines: blank
  mov eax,0x00070020
  rep stosd
  pop rdi
  pop rsi
  pop rcx
  jmp gt_redraw

gt_clearall:                    ; blank cells in the current background, cursor home
  push rcx
  push rdi
  call gt_curoff
  mov rcx,[gt_cols]
  imul rcx,[gt_rows]
  mov rdi,[gt_grid]
  mov eax,[gt_attr]
  and eax,0x70
  shl eax,16
  or eax,' '
  rep stosd
  mov qword [gt_cx],0
  mov qword [gt_cy],0
  mov dword [svct+GT_MODE+12],0
  mov dword [svct+GT_MODE+16],0
  pop rdi
  pop rcx
  call gt_redraw
  jmp gt_curon

gt_redraw:                      ; every cell and the margins. Preserves all
  push rax
  push rcx
  push rdx
  push r8
  push r9
  xor r8d,r8d                   ; the margins, black
  xor r9d,r9d
  mov rcx,[gt_w]
  mov rdx,[gt_oy]
  call gt_fill                  ; top
  mov r9,[gt_rows]
  imul r9,[gt_chh]
  add r9,[gt_oy]
  mov rdx,[gt_h]
  sub rdx,r9
  mov rcx,[gt_w]
  call gt_fill                  ; bottom
  mov r9,[gt_oy]
  mov rdx,[gt_rows]
  imul rdx,[gt_chh]
  mov rcx,[gt_ox]
  call gt_fill                  ; left
  mov r8,[gt_cols]
  imul r8,[gt_cw]
  add r8,[gt_ox]
  mov rcx,[gt_w]
  sub rcx,r8
  call gt_fill                  ; right
  xor edx,edx
.row:
  cmp rdx,[gt_rows]
  jae .done
  xor ecx,ecx
.col:
  cmp rcx,[gt_cols]
  jae .nr
  call gt_cell
  inc rcx
  jmp .col
.nr:
  inc rdx
  jmp .row
.done:
  call snd_draw                 ; the microphone sign stays on top
  mov byte [gt_shown],0
  pop r9
  pop r8
  pop rdx
  pop rcx
  pop rax
  ret

gt_fill:                        ; r8 = x, r9 = y, rcx = width, rdx = height: black. Preserves all
  cmp byte [uion],0             ; the opening picture has the screen
  jne gt_curoff.r
  push rax
  push rcx
  push rdx
  push rdi
  push r10
  test rcx,rcx
  jz .r
  test rdx,rdx
  jz .r
  mov r10,r9
  imul r10,[gt_pitch]
  add r10,[gt_fb]
  lea r10,[r10+r8*4]
.y:
  push rcx
  mov rdi,r10
  xor eax,eax
  rep stosd
  pop rcx
  add r10,[gt_pitch]
  dec rdx
  jnz .y
.r:
  pop r10
  pop rdi
  pop rdx
  pop rcx
  pop rax
  ret

gt_cell:                        ; rcx = column, rdx = row: draw it from the grid. Preserves all
  cmp byte [uion],0
  jne gt_curoff.r
  push rax
  push rbx
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  push r10
  mov rax,rdx
  imul rax,[gt_cols]
  add rax,rcx
  mov rbx,[gt_grid]
  mov ebx,[rbx+rax*4]
  mov eax,ebx
  shr eax,16                    ; the attribute
  call gt_blendfor
  movzx eax,bx                  ; the character -> its glyph
  sub eax,32
  jb .blank
  cmp eax,126-32
  jbe .g
  sub eax,160-32-95
  cmp eax,95
  jb .q
  cmp eax,FONT_GLYPHS-1
  jbe .g
  movzx eax,bx                  ; a few common others, drawn as their nearest
  cmp eax,0x2500                ; box drawing: lines
  je .dash
  cmp eax,0x2502
  je .bar
  cmp eax,0x2022                ; bullet
  je .dot
  cmp eax,0x2014                ; dashes
  je .dash
  cmp eax,0x2013
  je .dash
  cmp eax,0x2018                ; quotes
  je .apo
  cmp eax,0x2019
  je .apo
  cmp eax,0x201C
  je .quo
  cmp eax,0x201D
  je .quo
  cmp eax,0x2026                ; ellipsis
  je .dot
.q:
  mov eax,'?'-32
  jmp .g
.blank:
  xor eax,eax
  jmp .g
.dash:
  mov eax,'-'-32
  jmp .g
.bar:
  mov eax,'|'-32
  jmp .g
.dot:
  mov eax,'.'-32
  jmp .g
.apo:
  mov eax,39-32
  jmp .g
.quo:
  mov eax,'"'-32
.g:
  imul rax,[gt_gsz]
  mov rsi,[gt_font]
  add rsi,rax
  mov rdi,rdx                   ; where: (oy + row*ch) * pitch + (ox + col*cw) * 4
  imul rdi,[gt_chh]
  add rdi,[gt_oy]
  imul rdi,[gt_pitch]
  mov rax,rcx
  imul rax,[gt_cw]
  add rax,[gt_ox]
  lea rdi,[rdi+rax*4]
  add rdi,[gt_fb]
  lea rbx,[gt_blend]
  mov r9,[gt_chh]
.y:
  mov r10,rdi
  mov r8,[gt_cw]
  shr r8,1
.x:
  movzx eax,byte [rsi]
  inc rsi
  mov edx,eax
  and eax,15
  shr edx,4
  mov eax,[rbx+rax*4]
  mov edx,[rbx+rdx*4]
  mov [r10],eax
  mov [r10+4],edx
  add r10,8
  dec r8
  jnz .x
  add rdi,[gt_pitch]
  dec r9
  jnz .y
  pop r10
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rbx
  pop rax
  ret

gt_blendfor:                    ; eax = attribute: gt_blend = its 16 shades from background to text
  cmp eax,[gt_bkey]
  je .r
  push rbx
  push rcx
  push rdx
  push rsi
  push rdi
  push r8
  push r9
  mov [gt_bkey],eax
  lea rsi,[gt_pal]
  mov ecx,eax
  and ecx,15
  mov r8d,[rsi+rcx*4]           ; text colour
  mov ecx,eax
  shr ecx,4
  and ecx,7
  mov r9d,[rsi+rcx*4]           ; background
  lea rdi,[gt_blend]
  xor ebx,ebx                   ; coverage 0..15
.a:
  xor esi,esi                   ; the shade being built
  xor ecx,ecx                   ; channel shift
.ch:
  mov eax,r8d
  shr eax,cl
  and eax,255
  imul eax,ebx
  mov edx,r9d
  shr edx,cl
  and edx,255
  push rcx
  mov ecx,15
  sub ecx,ebx
  imul edx,ecx
  add eax,edx
  xor edx,edx
  mov ecx,15
  div ecx
  pop rcx
  shl eax,cl
  or esi,eax
  add ecx,8
  cmp ecx,24
  jb .ch
  cmp qword [gt_fmt],0          ; red first in memory: swap red and blue
  jne .st
  mov eax,esi
  mov edx,esi
  shr eax,16
  and eax,255
  shl edx,16
  and edx,0xFF0000
  and esi,0x00FF00
  or esi,eax
  or esi,edx
.st:
  mov [rdi+rbx*4],esi
  inc ebx
  cmp ebx,16
  jb .a
  pop r9
  pop r8
  pop rdi
  pop rsi
  pop rdx
  pop rcx
  pop rbx
.r: ret

gt_curoff:                      ; take the cursor away. Preserves all
  cmp byte [gt_shown],0
  je .r
  mov byte [gt_shown],0
  push rcx
  push rdx
  mov rcx,[gt_scx]
  mov rdx,[gt_scy]
  call gt_cell
  pop rdx
  pop rcx
.r: ret

gt_curon:                       ; draw it: a bar under the cell, in the text colour. Preserves all
  push rax
  mov eax,[gt_cx]
  mov [svct+GT_MODE+12],eax
  mov eax,[gt_cy]
  mov [svct+GT_MODE+16],eax
  pop rax
  cmp byte [uion],0
  jne .r
  cmp qword [gt_cur],0
  je .r
  cmp byte [gt_shown],0
  jne .r
  push rax
  push rcx
  push rdx
  push rdi
  push r8
  mov rcx,[gt_cx]
  mov rdx,[gt_cy]
  mov [gt_scx],rcx
  mov [gt_scy],rdx
  mov byte [gt_shown],1
  mov eax,[gt_attr]
  call gt_blendfor
  mov rdi,rdx                   ; the cell's last rows
  inc rdi
  imul rdi,[gt_chh]
  add rdi,[gt_oy]
  mov rax,[gt_chh]
  shr rax,3
  sub rdi,rax
  imul rdi,[gt_pitch]
  imul rcx,[gt_cw]
  add rcx,[gt_ox]
  lea rdi,[rdi+rcx*4]
  add rdi,[gt_fb]
  mov r8,[gt_chh]
  shr r8,4
  inc r8
  mov eax,[gt_blend+15*4]
.y:
  push rdi
  mov rcx,[gt_cw]
  rep stosd
  pop rdi
  add rdi,[gt_pitch]
  dec r8
  jnz .y
  pop r8
  pop rdi
  pop rdx
  pop rcx
  pop rax
.r: ret

; ---- the serial port: the same text, for a terminal on the other end ----
gt_serc:                        ; eax = UTF-16 unit -> UTF-8 out. Preserves all but rax
  cmp qword [gt_ser],0
  je .r
  cmp eax,0x80
  jb gt_serb
  push rax
  cmp eax,0x800
  jb .two
  shr eax,12
  or al,0xE0
  call gt_serb
  mov eax,[rsp]
  shr eax,6
  and al,0x3F
  or al,0x80
  call gt_serb
  jmp .last
.two:
  shr eax,6
  or al,0xC0
  call gt_serb
.last:
  pop rax
  and al,0x3F
  or al,0x80
  jmp gt_serb
.r: ret

gt_serb:                        ; al -> the serial buffer. Preserves all
  cmp qword [gt_ser],0
  je .r
  push rcx
  push rdx
  mov rcx,[gt_sn]
  lea rdx,[gt_sbuf]
  mov [rdx+rcx],al
  inc rcx
  mov [gt_sn],rcx
  pop rdx
  pop rcx
  cmp qword [gt_sn],240
  jae gt_serflush
.r: ret

gt_serstr:                      ; rsi = asciz. Preserves all
  push rax
  push rsi
.l:
  lodsb
  test al,al
  jz .e
  call gt_serb
  jmp .l
.e:
  call gt_serflush
  pop rsi
  pop rax
  ret

gt_serdec:                      ; eax -> decimal digits. Preserves all
  push rax
  push rcx
  push rdx
  mov ecx,10
  xor edx,edx
  div ecx
  test eax,eax
  jz .d
  call gt_serdec
.d:
  lea eax,[rdx+'0']
  call gt_serb
  pop rdx
  pop rcx
  pop rax
  ret

gt_serflush:                    ; write what is buffered. Preserves all
  cmp qword [gt_sn],0
  je .r
  push rax
  push rcx
  push rdx
  push r8
  push r9
  push r10
  push r11
  mov rcx,[gt_ser]
  ecall K_PROTO,40,rcx,@gt_sn,@gt_sbuf     ; SerialIo Write(This, *BufferSize, Buffer)
  mov qword [gt_sn],0
  pop r11
  pop r10
  pop r9
  pop r8
  pop rdx
  pop rcx
  pop rax
.r: ret

gt_pal:                         ; the sixteen console colours, 0x00RRGGBB
  dd 0x000000, 0x3B6FE0, 0x2EAA4F, 0x2FB3C4, 0xC8102E, 0xA24FC0, 0xB0843A, 0xC8C8C8
  dd 0x6E6E6E, 0x6F9BFF, 0x5CDD7E, 0x6AE3F0, 0xFF3B30, 0xD98AF0, 0xF2D35B, 0xFFFFFF
font:
  incbin "../fonts/term.bin"
%endif
%ifdef ARM
gt_off:                         ; no console of our own to give back
  ret
%endif
