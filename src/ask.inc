; ---- asking first: a program gets a document or a host when the person at the keyboard says so ----
; What was allowed for good is in \fumeos\allow, a line each:
;   SHA-256 of the program's source, kind, object, the app's name when it was asked
; Kinds: r read a document, w replace one, l see their names, n contact a host, and o: the program
; made this document, which needs no asking. A changed program has another hash: it is asked again.
; Answers for this run only are in [ses]. Programs have no way to either.
ALW_SIZE  equ 16384
SES_SIZE  equ 8192
ASK_ROWS  equ 8                 ; lines of the screen the question takes while it stands

ask_start:                      ; a program is about to run: who is it?
  mov qword [sesn],0
  mov dword [okip],0
  mov rsi,[XBUF]
  mov rcx,[xsrcn]
  lea rdi,[xid]
  jmp sha256

doc_obj:                        ; the document in [apath] -> rsi = its name as compared: FAT knows neither
  lea rsi,[apath+6]             ; case nor dots at the end
  lea rdi,[objb]
.c:
  lodsb
  cmp al,'A'
  jb .k
  cmp al,'Z'
  ja .k
  or al,0x20
.k:
  stosb
  test al,al
  jnz .c
  dec rdi
.d:
  cmp byte [rdi-1],'.'
  jne .r
  dec rdi
  mov byte [rdi],0
  jmp .d
.r:
  lea rsi,[objb]
  ret

doc_there:                      ; [apath]: CF if there is no such document; ZF too if that is certain
  lea rsi,[apath]
  mov edx,1
  xor r8d,r8d
  call fopen
  jc .no
  proto FileClose,[fh]
  or eax,1                      ; NC, NZ
  ret
.no:
  mov rax,0x800000000000000E    ; EFI_NOT_FOUND
  cmp [fstat],rax
  stc
  ret

svc_perm:                       ; perm, for a service not yet in the firmware's own world
  call net_in
  call perm
  setc [askr]
  call net_out
  cmp byte [askr],1
  cmc
  ret

perm:                           ; al = kind, rsi = object: CF if refused. Preserves rbx rsi rdi r12-r15
  push rbx
  push rsi
  push rdi
  push r12
  push r13
  push r14
  mov [askk],al
  mov [asko],rsi
  lea rbx,[ses]                 ; answered in this run already? entries: answer, kind, object, 0
  mov r12,[sesn]
  add r12,rbx
.s:
  cmp rbx,r12
  jae .kept
  mov r13b,[rbx]
  mov r14b,[rbx+1]
  add rbx,2
  mov rdi,rbx
.z:                             ; the next entry
  inc rbx
  cmp byte [rbx-1],0
  jne .z
  cmp r14b,[askk]
  jne .s
  mov rsi,[asko]
  mov rcx,rbx
  sub rcx,rdi
  repe cmpsb
  jne .s
  cmp r13b,1                    ; 0 no, 1 yes
  jmp .out
.kept:
  call alw_load
  mov al,[askk]
  call alw_has
  jnc .out
  mov al,[askk]
  cmp al,'r'
  je .own
  cmp al,'w'
  jne .ask
.own:
  mov al,'o'
  call alw_has
  jnc .out
.ask:
  call ask_user
  mov r13d,eax
  cmp eax,2
  jne .note
  mov al,[askk]
  call alw_add
  mov r13d,1
.note:                          ; and not again in this run. No room left: then it is asked again
  mov rsi,[asko]
  xor ecx,ecx
.len:
  inc ecx
  cmp byte [rsi+rcx-1],0
  jne .len
  mov rdi,[sesn]
  lea rax,[rdi+rcx+2]
  cmp rax,SES_SIZE
  ja .full
  mov [sesn],rax
  lea rax,[ses]
  add rdi,rax
  mov [rdi],r13b
  mov al,[askk]
  mov [rdi+1],al
  add rdi,2
  rep movsb
.full:
  cmp r13b,1
.out:
  pop r14
  pop r13
  pop r12
  pop rdi
  pop rsi
  pop rbx
  ret

alw_line:                       ; al = kind, [asko] -> [askl] = "HASH k OBJECT ", rcx = its length
  push rax
  lea rsi,[xid]
  lea rdi,[askl]
  lea rdx,[hexdig]
  mov ecx,32
.h:
  movzx eax,byte [rsi]
  inc rsi
  mov r8d,eax
  shr eax,4
  mov al,[rdx+rax]
  stosb
  and r8d,15
  mov al,[rdx+r8]
  stosb
  dec ecx
  jnz .h
  mov al,' '
  stosb
  pop rax
  stosb
  mov al,' '
  stosb
  mov rsi,[asko]
.o:
  lodsb
  test al,al
  jz .e
  stosb
  jmp .o
.e:
  mov al,' '
  stosb
  lea rcx,[askl]
  sub rdi,rcx
  mov rcx,rdi
  ret

alw_has:                        ; al = kind, for [asko] and this program: CF if there is no such line
  push rbx
  push r12
  call alw_line
  mov r12,rcx
  lea rbx,[alw]
.l:
  mov rax,[alwn]
  lea rdx,[alw]
  add rax,rdx
  sub rax,rbx                   ; what is left
  cmp rax,r12
  jb .no
  mov rsi,rbx
  lea rdi,[askl]
  mov rcx,r12
  repe cmpsb
  je .yes
.n:                             ; every line ends in one
  inc rbx
  cmp byte [rbx-1],10
  jne .n
  jmp .l
.no:
  stc
  jmp .r
.yes:
  clc
.r:
  pop r12
  pop rbx
  ret

alw_add:                        ; al = kind, for [asko] and this program: remembered. No room: not
  call alw_line
  lea rsi,[xname]
  cmp byte [rsi],0
  jne .n
  lea rsi,[noname]
.n:
  lea rdi,[askl]                ; the name goes after the line so far
  add rdi,rcx
.c:
  lodsb
  test al,al
  jz .e
  stosb
  jmp .c
.e:
  mov al,10
  stosb
  lea rsi,[askl]
  mov rcx,rdi
  sub rcx,rsi
  mov rdi,[alwn]
  lea rax,[rdi+rcx]
  cmp rax,ALW_SIZE
  ja .r
  mov [alwn],rax
  lea rax,[alw]
  add rdi,rax
  rep movsb
  jmp alw_save
.r: ret

alw_load:                       ; once; after that nobody but us changes it
  cmp byte [alwld],0
  jne .r
  mov byte [alwld],1
  mov qword [alwn],0
  lea rsi,[p_allow]
  lea rdi,[alw]
  mov ecx,ALW_SIZE
  call fread
  jc .r
  lea rcx,[alw]                 ; whole lines only
.t:
  test rax,rax
  jz .r
  cmp byte [rcx+rax-1],10
  je .ok
  dec rax
  jmp .t
.ok:
  mov [alwn],rax
.r: ret

alw_save:
  lea rsi,[p_fume]
  call mkdir
  lea rsi,[p_allow]
  lea rdi,[alw]
  mov rcx,[alwn]
  jmp fwrite

alw_disown:                     ; rsi = document: whoever made it before, it is something else now
  push rbx
  push r12
  push r13
  mov r12,rsi
  call alw_load
  xor r13d,r13d
  lea rbx,[alw]
.l:
  lea rdx,[alw]
  add rdx,[alwn]
  cmp rbx,rdx
  jae .done
  cmp byte [rbx+65],'o'
  jne .n
  lea rdi,[rbx+67]
  mov rsi,r12
.c:
  lodsb
  test al,al
  jz .end
  cmp al,[rdi]
  jne .n
  inc rdi
  jmp .c
.end:
  cmp byte [rdi],' '
  jne .n
  mov rsi,rbx                   ; this line: out
.f:
  inc rsi
  cmp byte [rsi-1],10
  jne .f
  mov rcx,rdx
  sub rcx,rsi
  sub rsi,rbx
  sub [alwn],rsi
  add rsi,rbx
  mov rdi,rbx
  rep movsb
  inc r13d
  jmp .l
.n:
  inc rbx
  cmp byte [rbx-1],10
  jne .n
  jmp .l
.done:
  test r13d,r13d
  jz .r
  call alw_save
.r:
  pop r13
  pop r12
  pop rbx
  ret

doc_made:                       ; the program made the document in [apath]: it is the program's own
  call doc_obj
  mov [asko],rsi
  call alw_disown
  mov al,'o'
  jmp alw_add

; ---- the question ----
ask_user:                       ; [askk], [asko] -> eax = 0 no, 1 yes, 2 always. In the firmware's own world
  push rbx
  push r12
  push r13
  push r14
  mov byte [muted],0
  call flush
  mov rax,[xdeadline]           ; a minute to answer, which does not count as the program's time
  mov [askd],rax
  mov rax,[xdead2]
  mov [askd+8],rax
  call .now
  mov [askt],rax
  mov rcx,[tschz]
  imul rcx,rcx,60
  add rax,rcx
  mov [xdeadline],rax
  or qword [xdead2],-1
  call pan_open
  cmp byte [xname],0
  je .new
  print `The app `
  lea rsi,[xname]
  call puts
  jmp .who
.new:
  cmp qword [secs],0
  je .app
  print `A program the model is testing`
  jmp .who
.app:
  print `The new app`
.who:
  mov al,[askk]
  cmp al,'r'
  je .read
  cmp al,'w'
  je .write
  cmp al,'l'
  je .list
  print ` wants to contact `
  mov rsi,[asko]
  call puts
  print ` over the network.\n`
  jmp .keys
.read:
  print ` wants to read your document `
  jmp .doc
.write:
  print ` wants to replace your document `
.doc:
  mov rsi,[asko]
  call puts
  print `\n`
  cmp byte [askk],'r'
  je .sees
  jmp .keys
.list:
  print ` wants to see the names of all your documents.\n`
.sees:
  cmp byte [xname],0
  jne .keys
  cmp qword [secs],0
  je .keys
  print `The model gets to see what the program does with it.\n`
.keys:
  print `Allow it?  y: yes, while it runs   `
  cmp byte [xname],0            ; only an app that was kept will be back
  je .two
  print `a: always, for this app   `
.two:
  print `n: no  `
  call flush
  call .now
  mov r12,rax                   ; an answer counts after 0.7 s without any key: one held or tapped for
  mov rax,[tschz]               ; the program is none
  imul rax,rax,7
  xor edx,edx
  mov ecx,10
  div rcx
  mov r13,rax
.l:
  call lim_live
  jc .no
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .key
  bs Stall,1000
  jmp .l
.key:
  call .now
  mov rcx,rax
  sub rcx,r12
  mov r12,rax
  cmp rcx,r13
  jb .l
  cmp word [keystroke],0x17     ; Esc
  je .no
  movzx eax,word [keystroke+2]
  cmp eax,27
  je .no
  or eax,0x20
  cmp eax,'n'
  je .no
  cmp eax,'y'
  je .yes
  cmp eax,'a'
  jne .l
  cmp byte [xname],0
  je .l
  print `always\n`
  mov ebx,2
  jmp .done
.yes:
  print `yes\n`
  mov ebx,1
  jmp .done
.no:
  print `no\n`
  xor ebx,ebx
.done:
  call flush
  call pan_close
  mov byte [muted],1
  call .now
  sub rax,[askt]
  mov rcx,[askd]
  add rcx,rax
  jnc .d1
  or rcx,-1                     ; (no limit stays none)
.d1:
  mov [xdeadline],rcx
  mov rcx,[askd+8]
  add rcx,rax
  jnc .d2
  or rcx,-1
.d2:
  mov [xdead2],rcx
  mov eax,ebx
  pop r14
  pop r13
  pop r12
  pop rbx
  ret
.now:
  rdtsc
  shl rdx,32
  or rax,rdx
  ret

; The question stands at the top of the screen, over whatever the program drew, and leaves it as it was
pan_open:
  push rbx
  push rsi
  push rdi
  mov qword [panp],0
  cmp byte [gt_on],0
  je .line
  mov rbx,[gt_chh]              ; the pixels, then the cells
  imul rbx,rbx,ASK_ROWS
  add rbx,[gt_oy]
  imul rbx,[gt_pitch]
  mov [pann],rbx
  mov rax,[gt_cols]
  imul rax,rax,ASK_ROWS*4
  add rbx,rax
  bs AllocatePool,2,rbx,@panp
  test rax,rax
  jnz .none
  mov rax,[gt_shown]            ; no cursor meanwhile, and none drawn or taken away in the picture
  mov [pans+24],rax
  mov byte [gt_shown],0
  mov rax,[gt_cur]
  mov [pans+32],rax
  mov qword [gt_cur],0
  mov rax,[gt_cx]
  mov [pans],rax
  mov rax,[gt_cy]
  mov [pans+8],rax
  mov rax,[gt_attr]
  mov [pans+16],rax
  mov rsi,[gt_fb]
  mov rdi,[panp]
  mov rcx,[pann]
  shr rcx,3
  rep movsq
  mov rsi,[gt_grid]
  mov rcx,[gt_cols]
  imul rcx,rcx,ASK_ROWS
  rep movsd
  proto SetAttribute,[CONOUT],0x1F
  xor edx,edx
.row:
  xor ecx,ecx
.col:
  mov rax,rdx
  imul rax,[gt_cols]
  add rax,rcx
  mov rdi,[gt_grid]
  mov dword [rdi+rax*4],0x001F0020
  call gt_cell
  inc rcx
  cmp rcx,[gt_cols]
  jb .col
  inc edx
  cmp edx,ASK_ROWS
  jb .row
  proto SetCursorPosition,[CONOUT],0,1
  jmp .r
.none:
  mov qword [panp],0
.line:
  print `\n`
.r:
  pop rdi
  pop rsi
  pop rbx
  ret

pan_close:
  push rsi
  push rdi
  cmp qword [panp],0
  je .r
  proto SetAttribute,[CONOUT],[pans+16]
  mov rsi,[panp]
  mov rdi,[gt_fb]
  mov rcx,[pann]
  shr rcx,3
  rep movsq
  mov rdi,[gt_grid]
  mov rcx,[gt_cols]
  imul rcx,rcx,ASK_ROWS
  rep movsd
  proto SetCursorPosition,[CONOUT],[pans],[pans+8]
  mov rax,[pans+32]
  mov [gt_cur],rax
  mov al,[pans+24]
  mov [gt_shown],al
  bs FreePool,[panp]
.r:
  pop rdi
  pop rsi
  ret

cmd_allowed:                    ; /allowed: what was allowed for good; /allowed reset: nothing any more
  push rbx
  push r12
  call alw_load
  mov eax,[inbuf+9]
  cmp eax,'rese'
  jne .show
  mov qword [alwn],0
  lea rsi,[p_allow]
  call fdelete
  print `forgotten: every app asks again\n`
  jmp .r
.show:
  lea rbx,[alw]
  mov r12,[alwn]
  add r12,rbx
  cmp rbx,r12
  jae .none
.l:
  cmp rbx,r12
  jae .end
  lea rsi,[rbx+67]              ; the app's name is after the object
.o:
  inc rsi
  cmp byte [rsi-1],' '
  jne .o
  cmp word [rsi],0x0A2D         ; "-": it was not kept yet
  jne .name
  print `  a program`
  jmp .kind
.name:
  push rsi
  print `  `
  pop rsi
  call .word
.kind:
  mov al,[rbx+65]
  cmp al,'o'
  je .own
  cmp al,'r'
  je .read
  cmp al,'w'
  je .write
  cmp al,'l'
  je .list
  print ` may contact `
  jmp .obj
.own:
  print ` made `
  jmp .obj
.read:
  print ` may read `
  jmp .obj
.write:
  print ` may replace `
.obj:
  lea rsi,[rbx+67]
  call .word
  jmp .nl
.list:
  print ` may see the names of your documents`
.nl:
  print `\n`
.n:
  inc rbx
  cmp byte [rbx-1],10
  jne .n
  jmp .l
.none:
  print `no app has been given anything for good\n`
  jmp .r
.end:
  print `/allowed reset takes all of this back\n`
.r:
  pop r12
  pop rbx
  ret
.word:                          ; rsi: up to a space or the line's end
  movzx eax,byte [rsi]
  inc rsi
  cmp al,' '
  jbe .wr
  call outc
  jmp .word
.wr: ret

ip_obj:                         ; eax = IPv4 address -> rsi = it as text
  push rbx
  mov ebx,eax
  lea rdi,[objb+20]
  mov byte [rdi],0
  mov r8d,4
.b:
  rol ebx,8                     ; the last part first
  movzx eax,bl
  mov ecx,10
.d:
  xor edx,edx
  div ecx
  add dl,'0'
  dec rdi
  mov [rdi],dl
  test eax,eax
  jnz .d
  dec r8d
  jz .r
  dec rdi
  mov byte [rdi],'.'
  jmp .b
.r:
  mov rsi,rdi
  pop rbx
  ret
noname:  db '-',0
allobj:  db '*',0
p_allow: db '\fumeos\allow',0
p_fume:  db '\fumeos',0
