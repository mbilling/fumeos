; ---- /fumefs: the encrypted area on the stick, for reading only (docs/fumefs.md) ----
; It is the file \fumeos\area, made with tools/fumefs.py. The file is open only while a command runs, and never for
; writing: blk.inc knows one file at a time, and /disk needs it too. The keys stay until /fumefs close.
; What files say and what they are called goes to the screen but not into the log, which can go to another computer.
FC_PASS equ 264                 ; room for what is typed: more than fs_open takes, so that too long is not just wrong
FC_SHOW equ 16000               ; bytes of a file that are shown
FC_TELL equ 20                  ; findings that are shown
FC_FITS equ 1/(FS_SIZE/FF_END)  ; division by zero: FS_SIZE is less than fs.inc needs

cmd_fumefs:                     ; rsi = what comes after /fumefs
  push rbx
  push r12
  lea rax,[fc_say]
  mov [fssay],rax
  mov qword [fctell],0
  or qword [fclog],-1
  call skipsp
  mov rbx,rsi
  cmp byte [rsi],0
  je .open
  lea rdi,[fcw_ls]
  call fc_word
  jnc .ls
  lea rdi,[fcw_cat]
  call fc_word
  jnc .cat
  lea rdi,[fcw_check]
  call fc_word
  jc .c
  cmp byte [rsi],0
  je .check
.c:
  lea rdi,[fcw_close]
  call fc_word
  jc .usage
  cmp byte [rsi],0
  je .close
.usage:
  print `/fumefs opens the encrypted area on the stick, for reading. Then: /fumefs ls [PATH], /fumefs cat PATH,\n/fumefs check, /fumefs close\n`
  jmp .r

.open:
  cmp qword [ff_up],0
  jne .info
  call fc_in                    ; is there one at all? Then the question
  jc .r
  call blk_close
  print `Passphrase of the encrypted area (only Enter: leave it closed): `
  lea rdi,[fcpass]
  mov ecx,FC_PASS
  mov edx,1
  call fc_hide                  ; a star for each character: how long it is, is nobody's business either
  call readline
  mov r12,rax
  call fc_hidden
  test r12,r12
  jz .never
  call fc_in
  jc .forget
  print `working out the key; Esc stops\n`
  lea rsi,[fcpass]
  mov rcx,r12
  call fs_open
  jc .no
  call fc_count
.no:
  setc bl
  call blk_close
  jmp .forget
.never:
  or qword [bkn],-1
.forget:                        ; also what was typed and taken back
  lea rdi,[fcpass]
  xor eax,eax
  mov ecx,(FC_PASS+8)/8
  rep stosq
  cmp qword [ff_up],0
  je .shut
  test bl,bl
  jz .info
  call fs_close
.shut:
  cmp qword [bkn],-1            ; fc_in has said why
  je .r
  print `not opened: `
  jmp .why
.info:
  print `open, for reading only: `
  mov rax,[ff_blks]
  test eax,255
  jnz .kb
  shr eax,8
  call putdec
  print ` MB, `
  jmp .n
.kb:
  shl eax,2
  call putdec
  print ` KB, `
.n:
  mov eax,[fcfiles]
  call putdec
  print ` files, `
  mov eax,[fcdirs]
  call putdec
  print ` folders, notes: `
  mov eax,[fsnotes]
  call putdec
  print `\n`
  jmp .r

.ls:
  mov r12,rsi
  call fc_need
  jc .r
  call fc_in
  jc .r
  call fc_hide
  mov qword [fcseen],1
  mov qword [fcany],0
  mov qword [fcstop],0
  mov rsi,r12
  lea rdi,[fc_entry]
  call fs_list
  setc bl
  call blk_close
  call fc_hidden
  test bl,bl
  jnz .fail
  cmp qword [fcstop],0
  jne .stopped
  cmp qword [fcany],0
  jne .r
  print `(empty)\n`
  jmp .r
.stopped:
  print `[stopped]\n`
  jmp .r

.cat:
  cmp byte [rsi],0
  je .usage
  mov r12,rsi
  call fc_need
  jc .r
  call fc_in
  jc .r
  mov rsi,r12
  mov rdi,[RESP]
  mov ecx,RESP_SIZE-8
  call fs_load
  setc bl
  mov r12,rax
  call blk_close
  test bl,bl
  jnz .fail
  test r12,r12
  jz .none
  mov rdi,[RESP]                ; text?
  mov rcx,r12
  xor eax,eax
  repne scasb
  je .bin
  mov rax,r12
  cmp rax,FC_SHOW
  jbe .fits
  mov eax,FC_SHOW
.fits:
  mov rsi,[RESP]
  mov bl,[rsi+rax]
  mov byte [rsi+rax],0
  call fc_hide
  mov qword [fcseen],1
  mov edx,1
  call fc_text
  print `\n`
  call fc_hidden
  cmp r12,FC_SHOW
  jbe .wipe
  print `[the first 16000 of `
  mov eax,r12d
  call putdec
  print ` bytes]\n`
  jmp .wipe
.bin:
  print `[not text: `
  mov eax,r12d
  call putdec
  print ` bytes]\n`
.wipe:
  mov rdi,[RESP]
  mov rcx,r12
  xor eax,eax
  rep stosb
  jmp .r
.none:
  print `(empty)\n`
  jmp .r

.check:
  call fc_need
  jc .r
  call fc_in
  jc .r
  print `reading and checking all of it; this cannot be stopped\n`
  call fs_check
  setc bl
  call blk_close
  test bl,bl
  jnz .fail
  cmp qword [fsbad],0
  jne .wrong
  print `all is well\n`
  jmp .r
.wrong:
  print `DAMAGED: `
  mov eax,[fsbad]
  call putdec
  print ` things are wrong\n`
  jmp .r

.close:
  call fc_need
  jc .r
  call fs_close
  call fc_blank
  print `closed; the keys are gone from memory\n`
  jmp .r

.fail:
  print `failed: `
.why:
  mov rsi,[fserr]
  call puts
  print `\n`
.r:
  call flush
  call fc_wipe
  pop r12
  pop rbx
  ret

fc_wipe:                        ; what was shown last stays neither here nor in what our console sent to the serial port
  xor eax,eax
  lea rdi,[fcname]
  mov ecx,264/8
  rep stosq
  lea rdi,[fcnum]
  mov ecx,24/8
  rep stosq
%ifndef ARM
  cmp qword [gt_sn],0           ; not yet sent: never here, after flush
  jne .r
  lea rdi,[gt_sbuf]
  mov ecx,256/8
  rep stosq
.r:
%endif
  ret

fc_word:                        ; rbx = the line, rdi = asciz word: is that its first? Then rsi = what follows it, else CF
  mov rsi,rbx
.l:
  mov al,[rdi]
  inc rdi
  test al,al
  jz .e
  cmp al,[rsi]
  jne .no
  inc rsi
  jmp .l
.e:
  cmp byte [rsi],0
  je .y
  cmp byte [rsi],' '
  jne .no
  call skipsp
.y:
  clc
  ret
.no:
  stc
  ret

fc_need:                        ; CF, and said so, if no area is open
  cmp qword [ff_up],0
  jne .y
  print `the encrypted area is not open: /fumefs opens it\n`
  stc
  ret
.y:
  clc
  ret

fc_in:                          ; the area's file, for the command that runs. CF: said why, [bkn] = -1
  lea rsi,[p_area]
  call blk_openr
  jnc .r
  or qword [bkn],-1
  mov rax,ERR|14                ; not found
  cmp rax,[fstat]
  je .none
  cmp qword [fstat],0
  je .short
  print `the stick does not let \\fumeos\\area be read\n`
  stc
  ret
.short:
  print `\\fumeos\\area is empty: no fumefs there\n`
  stc
  ret
.none:
  print `there is no encrypted area on this stick. To make one, on the development computer:\n  python3 tools/fumefs.py create area 4M\nand copy the file it makes to \\fumeos\\area on the stick\n`
  stc
.r: ret

fc_count:                       ; -> [fcfiles], [fcdirs] but for the top one. CF: damaged. fs_open has walked this tree,
  push rbx                      ; so it ends; and files come first in it, so most of it is not looked at
  push rbp
  push r12
  mov qword [fcfiles],0
  mov qword [fcdirs],0
  xor ebx,ebx
  call ff_count
  lea rsi,[ff_root]
.down:
  call ff_step
  jc .r
  call ff_node
  jc .r
  call ff_frame
  mov rbp,rdi
  mov ecx,512
  rep movsq
  lea rdi,[ff_idx]
  mov qword [rdi+rbx*8],0
.next:
  lea rdi,[ff_idx]
  mov r12,[rdi+rbx*8]
  movzx eax,word [rbp+2]
  cmp r12d,eax
  jae .up
  inc qword [rdi+rbx*8]
  mov rsi,rbp
  mov eax,r12d
  call ff_entry
  cmp byte [rbp],0
  je .leaf
  mov rsi,rdi
  inc ebx
  cmp ebx,FF_LEVELS
  jb .down
  ffail 'the tree is too deep'
  jmp .r
.leaf:
  cmp byte [rsi],1
  jne .ok
  cmp edx,32
  jne .next
  cmp dword [rdi+24],2
  je .dir
  inc qword [fcfiles]
  jmp .next
.dir:
  inc qword [fcdirs]
  jmp .next
.up:
  dec ebx
  js .ok
  call ff_frame
  mov rbp,rdi
  jmp .next
.ok:
  cmp qword [fcdirs],0
  je .top
  dec qword [fcdirs]
.top:
  clc
.r:
  pop r12
  pop rbp
  pop rbx
  ret

pb_poll:                        ; while the passphrase is worked on: our own Wi-Fi driver goes on; CF if Esc was pressed
%ifndef ARM
  cmp byte [ownbcm],0
  je .esc
  call bcm_idle
.esc:
%endif
  jmp dk_esc

fc_say:                         ; rsi = asciz: a note, or something wrong
  inc qword [fctell]
  cmp qword [fctell],FC_TELL
  ja .more
  push rbx
  xor ebx,ebx
  cmp qword [fclog],-1
  je .in
  call fc_unlog                 ; in the middle of ls: this goes into the log, the names around it do not
  or qword [fclog],-1
  inc ebx
.in:
  push rsi
  print `  `
  pop rsi
  xor edx,edx
  call fc_text
  print `\n`
  test ebx,ebx
  jz .out
  call fc_hide
.out:
  pop rbx
  ret
.more:
  cmp qword [fctell],FC_TELL+1
  jne .r
  print `  and more\n`
.r: ret

fc_entry:                       ; one line of ls: rsi,rcx = name, and what fs_list says of it. After Esc, silent
  push rbx
  cmp qword [fcstop],0
  jne .r
  inc qword [fcany]
  mov rbx,rcx
  cmp rcx,255
  jbe .name
  mov ecx,255
.name:
  lea rdi,[fcname]
  rep movsb
  mov byte [rdi],0
  cmp qword [fskind],2
  je .folder
  mov rax,[fssize]
  call fc_size
  jmp .put
.folder:
  print `            `
.put:
  print `  `
  lea rsi,[fcname]
  xor edx,edx
  call fc_text
  cmp rbx,255
  jbe .whole
  print `...`
.whole:
  cmp qword [fskind],2
  jne .end
  print `/`
.end:
  print `\n`
  call fc_unlog
  call dk_esc
  jnc .r
  mov qword [fcstop],1
.r:
  pop rbx
  ret

fc_size:                        ; rax, to the right in 12 places
  push rax
  lea rdi,[fcnum]
  mov al,' '
  mov ecx,23
  rep stosb
  mov byte [rdi],0
  pop rax
  mov ecx,10
.d:
  xor edx,edx
  div rcx
  add edx,'0'
  dec rdi
  mov [rdi],dl
  test rax,rax
  jnz .d
  lea rsi,[fcnum+11]
  cmp rdi,rsi
  jae .p
  mov rsi,rdi
.p:
  jmp puts

fc_text:                        ; rsi = asciz UTF-8, edx = 1 if it may have lines. Nothing in it gets to steer the console:
  push rbx                      ; looked at after decoding, since controls can be spelled in more than one way
  push r12
  mov r12d,edx
  mov ebx,256
.c:
  cmp byte [rsi],0
  je .e
  call uchar
  cmp eax,' '
  jb .low
  cmp eax,0x7F
  jb .o
  cmp eax,0xA0
  jb .odd
  cmp eax,0xD800                ; halves of UTF-16
  jb .o
  cmp eax,0xE000
  jae .o
.odd:
  mov eax,'?'
.o:
  call outc
  dec ebx
  jnz .c
  call fc_unlog
  mov ebx,256
  jmp .c
.low:
  test r12d,r12d
  jz .odd
  cmp eax,10
  je .o
  cmp eax,13
  je .c
  cmp eax,9
  jne .odd
  mov eax,' '
  jmp .o
.e:
  pop r12
  pop rbx
  ret

fc_hide:                        ; from here on, what is shown is taken out of the log again
  call flush
  mov rax,[lpos]
  mov [fclog],rax
  ret

fc_unlog:                       ; often enough that the log is not filled in between. Preserves rsi
  cmp qword [fclog],-1
  je .r
  call flush
  lea rdi,[ob]
  xor eax,eax
  mov ecx,132*2/8
  rep stosq
  mov rax,[fclog]
  mov rcx,[lpos]
  cmp rcx,rax
  jae .same
  sub rax,LOG_ROOM/2            ; it was full and has moved down by half: what was behind may be there twice
  mov [fclog],rax
  mov ecx,LOG_ROOM
.same:
  mov [lpos],rax
  sub rcx,rax
  lea rdi,[lbuf]
  add rdi,rax
  xor eax,eax
  rep stosb
.r: ret

fc_hidden:                      ; the end of that. Preserves rsi
  push rsi
  call fc_unlog
  or qword [fclog],-1
  mov byte [muted],1            ; only for the log
  print `[shown on the screen only]\n`
  mov byte [muted],0
  pop rsi
  ret

fc_apart:                       ; a program is about to run. Where nothing keeps it from our memory, nothing may be open;
%ifndef ARM                     ; and the screen it may read anywhere
  cmp byte [xprot],0
  jne fc_blank
%endif
  call fc_blank
  cmp qword [ff_up],0
  je .r
  call fs_close
  print `\n[the encrypted area is closed: this machine cannot keep programs away from it]\n`
.r: ret

fc_blank:                       ; if files or names of the area were shown since the last time: off the screen with them
  cmp qword [fcseen],0
  je .r
  mov qword [fcseen],0
  call flush
  proto ClearScreen,[CONOUT]
  print `[screen cleared: it showed something from the encrypted area]\n`
  call flush
.r: ret

fc_shut:                        ; the machine restarts, or another version takes over in the same memory
  call fc_blank
  cmp qword [ff_up],0
  je .r
  call fs_close
  print `[the encrypted area is closed]\n`
.r:
  call snd_off                  ; an orderly end for the T2 and its microphone, three seconds at most. After the
  clc                           ; keys: a chip that does not answer must not keep them in memory
  ret

%ifdef ARM
xrun:                           ; there programs run in arm/exec.s
  call fc_apart
  jmp xrun_arm
%endif

fcw_ls:    db 'ls',0
fcw_cat:   db 'cat',0
fcw_check: db 'check',0
fcw_close: db 'close',0
p_area:    db '\fumeos\area',0
