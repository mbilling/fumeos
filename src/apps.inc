; ---- apps: parts joined into one source, launched, kept on the stick if the user likes them ----

; CBUF -> XBUF with every <name replaced by that part. CF on error: [xerrmsg], rsi.
expand:
  push rbx
  push r12
  mov rsi,[CBUF]
  mov rdi,[XBUF]
  lea r12,[rdi+XBUF_SIZE-24]
  mov byte [xloose],0           ; written now: its code gets locked
.n:
  mov rbx,rsi
  lodsb
  cmp al,'<'
  jne .plain
  cmp byte [rsi],'<'            ; << in assembly
  jne .part
  cmp rdi,r12
  jae .big
  stosb
  lodsb
.plain:
  cmp rdi,r12
  jae .big
  stosb
  test al,al
  jz .end
  cmp al,';'
  je .com
  cmp al,'#'
  je .com
  cmp al,'"'
  je .str
  cmp al,'`'
  je .str
  cmp al,"'"
  jne .n
.str:
  mov dl,al
.s:
  cmp rdi,r12
  jae .big
  lodsb
  stosb
  test al,al
  jz .end
  cmp al,dl
  jne .s
  jmp .n
.com:
  cmp rdi,r12
  jae .big
  lodsb
  stosb
  test al,al
  jz .end
  cmp al,10
  jne .com
  jmp .n
.part:
  push rdi
  call assemble.ident           ; rdi start, rcx length
  mov rdx,rdi
  pop rdi
  call part_find
  jc .none
  push rsi
  mov rsi,[rax+PT_PTR]
  mov rcx,[rax+PT_LEN]
  lea rdx,[rdi+rcx]
  cmp rdx,r12
  jae .big1
  rep movsb
  mov al,10
  stosb
%ifndef ARM
  mov byte [rdi],0
  call is_asm
  jne .hex
  mov eax,0x0A6D7361            ; "asm": what follows the part is code again, whatever the part ended with
  stosd
.hex:
%endif
  pop rsi
  jmp .n
.end:
  mov byte [rdi],0
  dec rdi
  sub rdi,[XBUF]
  mov [xsrcn],rdi
  clc
  jmp .out
.none:
  str_rsi 'no part with this name'
  jmp .err
.big1:
  pop rsi
.big:
  str_rsi 'source too large'
.err:
  mov [xerrmsg],rsi
  mov rsi,rbx
  stc
.out:
  pop r12
  pop rbx
  ret

part_find:                      ; rdx, rcx = name -> rax entry, CF if absent. Preserves rsi rdi rcx rdx.
  push rsi
  push rdi
  push rbx
  lea rax,[parts]
  mov ebx,[nparts]
.l:
  test ebx,ebx
  jz .no
  cmp [rax+PT_NLEN],rcx
  jne .x
  push rcx
  mov rsi,rdx
  lea rdi,[rax+PT_NAME]
  repe cmpsb
  pop rcx
  je .yes
.x:
  add rax,PT_SIZE
  dec ebx
  jmp .l
.no:
  stc
  jmp .r
.yes:
  clc
.r:
  pop rbx
  pop rdi
  pop rsi
  ret

part_put:                       ; store XBUF as the part called tname. CF if out of room.
  lea rdx,[tname]
  mov rcx,[tnlen]
  call part_find
  jnc .have
  mov eax,[nparts]
  cmp eax,MAXPART
  jae .full
  inc dword [nparts]
  imul eax,PT_SIZE
  lea rdi,[parts]
  add rax,rdi
  mov [rax+PT_NLEN],rcx
  mov rsi,rdx
  lea rdi,[rax+PT_NAME]
  rep movsb
.have:
  mov rcx,[xsrcn]
  mov rdi,[ppos]
  lea rdx,[rdi+rcx]
  mov rsi,[PBUF]
  add rsi,PBUF_SIZE
  cmp rdx,rsi
  jae .full
  mov [ppos],rdx
  mov [rax+PT_PTR],rdi
  mov [rax+PT_LEN],rcx
  mov rsi,[XBUF]
  rep movsb
  clc
  ret
.full:
  stc
  ret

parts_reset:
  mov dword [nparts],0
  mov rax,[PBUF]
  mov [ppos],rax
  ret

jname:                          ; JSON string at rsi -> tname, tnlen. CF unless it is a valid name.
  cmp byte [rsi],'"'
  jne .bad
  inc rsi
  lea rdi,[tname]
  mov ecx,41
.l:
  lodsb
  test al,al
  jz .bad
  cmp al,'"'
  je .e
  stosb
  dec ecx
  jnz .l
.bad:
  stc
  ret
.e:
  mov byte [rdi],0
  lea rsi,[tname]
  sub rdi,rsi
  mov [tnlen],rdi
  jmp mkapp                     ; same alphabet

app_launch:                     ; run the assembled app until it returns or is stopped
  call log_sync                 ; what led here, in case it takes the machine down
  print `\n[starting, Ctrl+Q force-quits]\n`
  call flush
  mov qword [secs],0
  call xrun
  call wifi_after
  proto SetAttribute,[CONOUT],7
  proto EnableCursor,[CONOUT],1
.drain:                         ; keys meant for the app must not answer our questions
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .drain
  ret

keep_ask:                       ; offer to keep XBUF. CF if not kept; tname = its name.
  print `\nKeep this app? Type a name to keep it, or just Enter to discard it: `
  lea rdi,[inbuf]
  mov ecx,64
  xor edx,edx
  call readline
  test rax,rax
  jz .no
  lea rsi,[inbuf]
  call mkapp
  jnc .named
  print `use letters, digits, - and _ only\n`
  jmp keep_ask
.named:
  mov edx,1
  xor r8d,r8d
  call fopen
  jc .write
  proto FileClose,[fh]
  print `There is already an app with that name. Replace it? (y/n) `
  lea rdi,[inbuf+64]
  mov ecx,16
  xor edx,edx
  call readline
  mov al,[inbuf+64]
  or al,0x20
  cmp al,'y'
  jne keep_ask
.write:
  lea rsi,[p_apps]
  call mkdir
  lea rsi,[apath]
  mov rdi,[XBUF]
  mov rcx,[xsrcn]
  call fwrite
  jc .fail
  lea rsi,[inbuf]
  lea rdi,[tname]
  mov ecx,41
  rep movsb
  print `kept. Run it any time with /run `
  lea rsi,[tname]
  call puts
  mov eax,10
  call outc
  call flush
  clc
  ret
.fail:
  print `could not write it to the stick\n`
  jmp keep_ask
.no:
  stc
  ret

app_load:                       ; rsi = name -> XBUF, xsrcn. CF if there is no such app.
  push rsi
  call mkapp
  pop rsi
  jc .r
  lea rdi,[xname]               ; what questions call it
.nm:
  lodsb
  stosb
  test al,al
  jnz .nm
  lea rsi,[apath]
  mov rdi,[XBUF]
  mov ecx,XBUF_SIZE-16
  call fread
  jc .r
  mov [xsrcn],rax
  mov rdi,[XBUF]
  mov byte [rdi+rax],0
  mov byte [xloose],1           ; it may be from before code was locked
.r: ret

cmd_run:                        ; rsi = name: run a kept app without involving the model
  call app_load
  jc cmd_none
  call assemble
  jc .bad
  call app_launch
  cmp dword [xhow],1
  jne .r
  print `\n[the app crashed]\n`
%ifndef ARM
  call run_why
%endif
.r: ret
.bad:
  print `that app no longer loads\n`
  ret
%ifndef ARM
run_why:                        ; where and at what: nobody else sees this one, so into the log
  push rbx
  print `[fault `
  mov rax,[xvec]
  call putdec
  print `, error `
  mov rax,[xerr]
  call puthex64
  print `, cr2 `
  mov rax,[xcr2]
  call puthex64
  print `, rip `
  mov rax,[xrip]
  call puthex64
  mov rbx,[xrip]
  sub rbx,[xbase]
  cmp rbx,[xsize]
  jae .out                      ; not in the app: what is there may not even be memory
  print ` (base+`
  mov rax,rbx
  call puthex64
  print `), code`
  xor ebx,ebx
.b:
  mov rax,[xrip]
  add rax,rbx
  mov rcx,rax
  sub rcx,[xbase]
  cmp rcx,[xsize]
  jae .out
  movzx eax,byte [rax]
  push rax
  print ` `
  pop rax
  call puthexb
  inc ebx
  cmp ebx,16
  jb .b
.out:
  print `]\n[rax rcx rdx rbx rsp rbp rsi rdi r8-r15:`
  xor ebx,ebx
.g:
  print ` `
  lea rax,[xregs]
  mov rax,[rax+rbx*8]
  call puthex64
  inc ebx
  cmp ebx,16
  jb .g
  print `]\n[interrupt stack `
  mov rax,[irqtop]
  call puthex64
  print `; in our task segment `
  mov rax,[xtss]
  call puthex64
  print `, in the firmware's at `
  mov rax,[xtss+8]
  call puthex64
  print ` `
  mov rax,[xtss+16]
  call puthex64
  print `]\n`
  pop rbx
  ret
%endif
cmd_none:
  print `no such app; /apps lists them\n`
  ret

cmd_keep:                       ; rsi = name: keep the last app the model started
  push rbx
  mov rbx,rsi
  call .go
  pop rbx
  ret
.go:
  push rsi
  lea rsi,[p_last]
  mov rdi,[XBUF]
  mov ecx,XBUF_SIZE-16
  call fread
  pop rsi
  jc .none
  mov [xsrcn],rax
  call mkapp
  jc .bad
  mov edx,1
  xor r8d,r8d
  call fopen
  jc .new
  proto FileClose,[fh]
  print `there is already an app with that name; /drop it first or pick another\n`
  ret
.new:
  lea rsi,[p_apps]
  call mkdir
  lea rsi,[apath]
  mov rdi,[XBUF]
  mov rcx,[xsrcn]
  call fwrite
  jc .fail
  print `kept. Run it any time with /run `
  mov rsi,rbx
  call puts
  mov eax,10
  call outc
  ret
.none:
  print `no app has been started yet\n`
  ret
.bad:
  print `use letters, digits, - and _ only\n`
  ret
.fail:
  print `could not write it to the stick\n`
  ret

cmd_drop:                       ; rsi = name
  call mkapp
  jc cmd_none
  call fdelete
  jc cmd_none
  print `deleted\n`
  ret

cmd_apps:
  lea rsi,[p_apps]
  lea rdi,[inbuf]
  mov ecx,4096
  mov edx,1
  call flist
  test rax,rax
  jz .none
  lea rsi,[inbuf]
  call puts
  print `\n/run NAME starts one, /drop NAME deletes it\n`
  ret
.none:
  print `nothing kept yet\n`
  ret

; ---- services for programs: r10 on entry points at this table (filled in at boot) ----
; Microsoft x64 convention, like the firmware.
%ifndef ARM
%macro service 1
%1:
  push rbx
  push rsi
  push rdi
  push r12
  cmp byte [xkill],0
  jne svc_kill
  cmp byte [xstop],0
  jne svc_kill
%endmacro
%endif
%ifdef ARM                      ; programs call with AAPCS: x0-x3 arrive as rcx rdx r8 r9
%macro service 1
%1:
  armenter 8192                 ; our stack for the service, below the program's
  push rbx
  push rsi
  push rdi
  push r12
  cmp byte [xkill],0
  jne svc_kill
  cmp byte [xstop],0
  jne svc_kill
%endmacro
%endif
svc_ret:
  pop r12
  pop rdi
  pop rsi
  pop rbx
  ret
svc_kill:                       ; Ctrl+Q was pressed or time is up: leave the program from here
  mov byte [xhow],3
  cmp byte [xkill],0
  jne xabort
  mov byte [xhow],2
  jmp xabort

service sv_print                ; rcx = ASCII/UTF-8 text, zero-terminated
  ckz rcx
  jc svc_bad
  mov rsi,rcx
.l:
  movzx eax,byte [rsi]
  test al,al
  jz .e
  call uchar
  call outc
  jmp .l
.e:
  call flush
  jmp svc_ret

service sv_key                  ; rcx = milliseconds to wait, -1 forever -> eax = scan<<16 | char, 0 none
  mov r12,rcx
%ifndef ARM
  ; The wait in the firmware's own world. A thousand firmware calls a second made from inside ours
  ; (our tables, our task segment) cost Apple's Wi-Fi driver the network within a minute; counting
  ; alone did not. Ctrl+Q still arrives (a firmware key callback); time is checked here
  pushfq
  cli
  call prot_leave
  lidt [oidt]
  sti
%endif
.l:
%ifndef ARM
  cmp byte [ownbcm],0           ; our own Wi-Fi driver has nobody else to run it meanwhile
  je .nonet
  call bcm_idle
  call nq_app
.nonet:
  call snd_poll                 ; also without our own Wi-Fi driver
%endif
  cmp byte [xkill],0
  jne .kill
  rdtsc
  shl rdx,32
  or rax,rdx
  cmp rax,[xdeadline]
  jae .kill
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .got
  cmp byte [xstop],0            ; out of time: stop between firmware calls, never inside one
  jne .kill
  test r12,r12
  jz .none
  js .wait
  dec r12
  bs Stall,1000
  jmp .l
.wait:
  bs Stall,10000
  jmp .l
.got:
  mov eax,[keystroke]
  rol eax,16
  cmp ax,8
  jne .k
  movzx eax,ax                  ; backspace is always plain 8...
.k:
  cmp eax,0x80000
  jne .out                      ; ...even when a serial terminal sends it as Delete
  mov eax,8
  jmp .out
.none:
  xor eax,eax
.out:
%ifndef ARM
  mov ebx,eax
  cli
  call prot_enter
  lidt [nidt]
  popfq
  mov eax,ebx
%endif
  jmp svc_ret
.kill:
%ifndef ARM
  cli
  call prot_enter
  lidt [nidt]
  popfq
%endif
  jmp svc_kill

service sv_load                 ; rcx = document name, rdx = buffer, r8 = room -> rax = bytes or -1
  ckz rcx
  jc svc_bad
  ckw rdx,r8
  jc svc_bad
  mov rsi,rcx
  mov rbx,rdx
  mov r12,r8
  call mkdoc
  jc svc_bad
%ifndef ARM
  call doc_there
  jc svc_bad
  call doc_obj
  mov al,'r'
  call svc_perm
  jc svc_bad
  lea rsi,[apath]
%endif
  mov rdi,rbx
  mov rcx,r12
  call fread
  jc svc_bad
  jmp svc_ret
svc_bad:
  or rax,-1
  jmp svc_ret

service sv_save                 ; rcx = document name, rdx = data, r8 = length -> rax = 0 or -1
  ckz rcx
  jc svc_bad
  ckr rdx,r8
  jc svc_bad
  mov rsi,rcx
  mov rbx,rdx
  mov r12,r8
  call mkdoc
  jc svc_bad
%ifndef ARM
  mov byte [asknew],1
  call doc_there
  jz .new                       ; nobody's yet
  jc svc_bad
  mov byte [asknew],0
  call doc_obj
  mov al,'w'
  call svc_perm
  jc svc_bad
.new:
%endif
  lea rsi,[p_docs]
  call mkdir
  lea rsi,[apath]
  mov rdi,rbx
  mov rcx,r12
  call fwrite
  jc svc_bad
%ifndef ARM
  cmp byte [asknew],0
  je .done
  call doc_made
.done:
%endif
  xor eax,eax
  jmp svc_ret

service sv_list                 ; rcx = buffer, rdx = room (>= 100) -> rax = length; names end in spaces
  ckw rcx,rdx
  jc svc_bad
%ifndef ARM
  mov rbx,rcx
  mov r12,rdx
  lea rsi,[allobj]
  mov al,'l'
  call svc_perm
  jc svc_bad
  mov rcx,rbx
  mov rdx,r12
%endif
  mov rdi,rcx
  mov rcx,rdx
  lea rsi,[p_docs]
  xor edx,edx
  call flist
  jmp svc_ret

service sv_goto                 ; rcx = column, rdx = row, from 0
  mov rsi,rcx
  mov rdi,rdx
  proto SetCursorPosition,[CONOUT],rsi,rdi
  jmp svc_ret

service sv_clear
  proto ClearScreen,[CONOUT]
  jmp svc_ret

service sv_screen               ; rcx = 1 graphics, 0 text: what a Mac's console shows
%ifndef ARM
  cmp byte [gt_on],0            ; our own console is pixels already
  jne .r
%endif
  cmp qword [ccp],0             ; other machines show both at once
  je .r
  mov rsi,rcx
  proto CCSetMode,[ccp],rsi
.r:
  xor eax,eax
  jmp svc_ret

service sv_cores                ; rcx = procedure, rdx = argument -> rax = how many other cores ran it
%ifndef CORES                   ; off: what runs there has all rights, and could read everything
  xor eax,eax                   ; not offered here yet: the program does the work alone
  jmp svc_ret
%else
  mov rsi,rcx
  mov rdi,rdx
  xor ebx,ebx
  pushfq
  cli
  call prot_leave               ; the firmware's own world while it starts the other cores: they
  lidt [oidt]                   ; copy its tables and segments, and ours would not serve them
  sti
  ; Apple's Wi-Fi driver does not survive the other cores being awake: its card leaves the
  ; network and the driver stops answering (once is mostly fine; again and again, or kept busy,
  ; is not). Where that driver is, programs do the work on this core alone
  call wj_find
  jnc .back
  bs LocateProtocol,@g_mp,0,@mpp
  test rax,rax
  jnz .back
  proto 0x00,[mpp],@ncpu,@ncpu+8
  test rax,rax
  jnz .back
  mov rbx,[ncpu+8]              ; enabled processors, this one included
  dec rbx
  jz .back
  proto 0x10,[mpp],rsi,0,0,3000000,rdi,0
  test rax,rax
  jz .back
  xor ebx,ebx                   ; none ran it, or not all of them finished in time
  btr rax,63
  cmp rax,18                    ; EFI_TIMEOUT
  jne .back
  or rbx,-1
.back:
  cli
  call prot_enter
  lidt [nidt]
  popfq
  mov rax,rbx
  jmp svc_ret
%endif

uchar:                          ; UTF-8 at rsi -> eax (BMP), rsi advanced
  movzx eax,byte [rsi]
  inc rsi
  cmp al,0xC0
  jb .r
  dec rsi
  call jchar
  cmp eax,0xFFFF
  jbe .r
  mov eax,'?'
.r: ret

service sv_image                ; rcx = buffer, rdx = room -> rax = bytes of fumeos as it starts the machine, or -1
  ckw rcx,rdx
  jc svc_bad
  mov rdi,rcx
  mov rcx,rdx
  lea rsi,[p_boot]
  call fread
  jc svc_bad
  jmp svc_ret

service sv_install              ; rcx = image, rdx = length -> rax = 0: tried at the next start; -1 refused
  ckr rcx,rdx
  jc svc_bad
%ifndef ARM
  mov rdi,rcx                   ; a changed fumeos could do anything: only with the user's word
  mov rbx,rdx
  str_rsi `\n[this program wants to replace fumeos itself with a changed version. Allow it?]`
  call sure
  jc svc_bad
  mov rcx,rdi
  mov rdx,rbx
%endif
  mov rdi,rcx
  mov rcx,rdx
  call upd_stage
  jc svc_bad
  print `\n[a new version of fumeos is ready: /reboot tries it, and goes back by itself if it fails]\n`
  xor eax,eax
  jmp svc_ret

svc_init:
  lea rdi,[svct]
%macro svc 1
  lea rax,[%1]
  stosq
%endmacro
  svc sv_print
  svc sv_key
  svc sv_load
  svc sv_save
  svc sv_list
  svc sv_goto
  svc sv_clear
  svc sv_cores
  svc sv_screen
  svc sv_image
  svc sv_install
  svc sv_netinfo
  svc sv_resolve
  svc sv_ping
  svc sv_connect
  svc sv_send
  svc sv_recv
  svc sv_close
  svc sv_get
  svc sv_neterr
  svc sv_sound
  ; Ctrl+Q, as USB keyboards and as serial terminals report it
  mov rax,[ST]
  mov rsi,[rax+40]
  bs HandleProtocol,rsi,@g_inex,@inex
  test rax,rax
  jnz .r
  proto RegisterKeyNotify,[inex],@kq1,@on_quit,@khnd
  proto RegisterKeyNotify,[inex],@kq2,@on_quit,@khnd
  proto RegisterKeyNotify,[inex],@kq3,@on_quit,@khnd
.r: ret
on_quit:
%ifdef ARM
  armenter 1024
%endif
  mov byte [xkill],1
  xor eax,eax
  ret
align 4
kq1: dw 0,17
  dd 0,0
kq2: dw 0,'q'
  dd 0x80000008,0
kq3: dw 0,'q'
  dd 0x80000004,0
