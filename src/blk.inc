; ---- blocks of 4096 bytes within one file, which has its full size from the start (docs/fumefs.md) ----
; What fumefs stands on: read, write, flush, never outside the file. One file at a time.
; All: CF on failure. /disk measures the stick with it, /disk cut finds out whether what it calls saved is saved.

blk_openr:                      ; as blk_open, but for reading only: the firmware refuses to write
  mov edx,1
  jmp blk_open.mode
blk_open:                       ; rsi = path -> [bkn] blocks
  mov edx,3                     ; read and write, only if it is there
.mode:
  push rbx
  mov [bkpath],rsi              ; to open it again if the stick does not answer
  mov [bkmode],rdx
  xor r8d,r8d
  call fopen
  jc .r
  mov rax,[fh]
  mov [bkfh],rax
  or rbx,-1                     ; its end
  proto FileSetPos,[bkfh],rbx
  test rax,rax
  jnz .bad
  proto FileGetPos,[bkfh],@bkpos
  test rax,rax
  jnz .bad
  mov rax,[bkpos]
  shr rax,12
  mov [bkn],rax
  jz .bad
  call blk_device
  clc
  jmp .r
.bad:
  call blk_close
  stc
.r:
  pop rbx
  ret

blk_device:                     ; the stick itself, below the file: [bkio], or 0
  mov qword [bkio],0
  lea rdx,[g_blkio]
  call stick_proto
  test rax,rax
  jnz .r
  mov rax,[fsp]
  mov [bkio],rax
.r: ret

blk_make:                       ; rsi = path, rcx = blocks: a new file of that size, replacing. Its contents: from dk_fill
  push rbx
  push r12
  mov rbx,rcx
  mov r12,rsi
  call fdelete
  mov rsi,r12
  mov [bkpath],rsi
  mov qword [bkmode],3
  mov rdx,ERR|3
  xor r8d,r8d
  call fopen
  jc .r
  mov rax,[fh]
  mov [bkfh],rax
  mov [bkn],rbx
  call blk_device
  xor r12d,r12d
.l:
  mov rcx,rbx
  sub rcx,r12
  jz .done
  cmp rcx,256
  jbe .n
  mov ecx,256
.n:
  push rcx
  mov rax,r12
  mov rdi,[RESP]
  call dk_fill
  pop rcx
  push rcx
  mov rax,r12
  mov rsi,[RESP]
  call blk_write
  pop rcx
  jc .bad
  add r12,rcx
  call dk_esc
  jnc .l
.bad:
  call blk_close
  stc
  jmp .r
.done:
  call blk_flush
  jc .bad
.r:
  pop r12
  pop rbx
  ret

blk_at:                         ; rax = the first block, rcx = how many: go there
  test rcx,rcx
  jz .bad
  cmp rcx,[bkn]
  ja .bad
  mov rdx,[bkn]
  sub rdx,rcx
  cmp rax,rdx
  ja .bad
  shl rcx,12
  mov [bksz],rcx
  mov [bkwant],rcx
  shl rax,12
  mov [bkpos],rax
  proto FileSetPos,[bkfh],[bkpos]
  neg rax
  ret
.bad:
  stc
  ret

BK_TRIES equ 3
blk_read:                       ; rax = block, rcx = how many, rdi = buffer. A stick may miss a turn, after which the
  push rbx                      ; firmware refuses that open file for good: so it is opened again, BK_TRIES times
  push rbp
  push r12
  push r13
  push rsi
  push rdi
  mov rbx,rdi
  mov r12,rax
  mov r13,rcx
  xor ebp,ebp
.try:
  mov rax,r12
  mov rcx,r13
  call blk_at
  jc .outside
  proto FileRead,[bkfh],@bksz,rbx
%ifdef BADREAD                  ; for the test: so many reads fail
  cmp dword [bkbad],BADREAD
  jae .real
  inc dword [bkbad]
  mov rax,ERR|7
.real:
%endif
  mov rcx,[bksz]                ; less than all is a failure too
  cmp rcx,[bkwant]
  je .all
  test rax,rax
  jnz .no
  or rax,-1
.all:
  test rax,rax
  jz .ok
.no:
  mov [bkerr],rax
.again:                         ; longer each time: a stick that dropped out needs a second or two to come back
  cmp ebp,BK_TRIES
  jae .bad
  inc ebp
  mov ecx,ebp
  mov edx,200000
  shl edx,cl
  bs Stall,rdx
  mov rsi,[bkpath]
  mov rdx,[bkmode]
  xor r8d,r8d
  call fopen
  jc .again
  proto FileClose,[bkfh]        ; only now: whoever called closes it once more
  mov rax,[fh]
  mov [bkfh],rax
  call blk_device               ; the old one may be gone
  jmp .try
.outside:                       ; beyond the end is the caller's mistake; the firmware's refusal is worth a try
  cmp r13,[bkn]
  ja .bad
  mov rcx,[bkn]
  sub rcx,r13
  cmp r12,rcx
  ja .bad
  test r13,r13
  jz .bad
  or rax,-1
  jmp .no
.ok:
  test ebp,ebp
  jz .good
  print `[the stick missed a read, status `
  mov rax,[bkerr]
  call puthex64
  print `; it answered when asked again]\n`
.good:
  clc
  jmp .r
.bad:
  test ebp,ebp
  jz .bad1
  print `[the stick cannot be read, status `
  mov rax,[bkerr]
  call puthex64
  print `]\n`
.bad1:
  stc
.r:
  pop rdi
  pop rsi
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret
blk_write:                      ; rax = block, rcx = how many, rsi = data. On the stick for certain only after blk_flush
  push rbx
  mov rbx,rsi
  call blk_at
  jc blk_r
  proto FileWrite,[bkfh],@bksz,rbx
blk_all:
  mov rcx,[bksz]                ; less than all is a failure too
  xor rcx,[bkwant]
  or rax,rcx
  neg rax
blk_r:
  pop rbx
  ret

blk_flush:                      ; what the firmware holds back, then what its driver for the stick does
  proto FileFlush,[bkfh]
  test rax,rax
  jnz .bad
  cmp qword [bkio],0
  je .ok
  proto BioFlush,[bkio]
  test rax,rax
  jz .ok
.bad:
  stc
  ret
.ok:
  clc
  ret

blk_close:
  mov qword [bkn],0
  proto FileClose,[bkfh]
  ret

; ---- /disk ----
DK_K1 equ 0x9E3779B97F4A7C15
DK_K2 equ 0xBF58476D1CE4E5B9
DK_TIME equ 1500                ; ms for each number
DK_KEEP equ 4                   ; MB left free
CUT_BLOCKS equ 4096
CUT_RUN equ 8                   ; blocks of data in each save

dk_fill:                        ; rdi = buffer, rax = its first block's number, rcx = blocks: contents that tell which block, and whose
.b:
  push rcx
  push rax
  inc rax
  mov rdx,DK_K1
  imul rax,rdx
  add rax,[dkseed]
  mov rdx,DK_K2
  mov ecx,512
.q:
  mov [rdi],rax
  add rdi,8
  add rax,rdx
  dec ecx
  jnz .q
  pop rax
  pop rcx
  inc rax
  dec rcx
  jnz .b
  ret

dk_same:                        ; rax = block, rcx = blocks: is that what is in [RESP]?
  push rsi
  push rdi
  push rcx
  mov rdi,[RESP]
  add rdi,M2
  call dk_fill
  pop rcx
  shl rcx,9
  mov rsi,[RESP]
  lea rdi,[rsi+M2]
  repe cmpsq
  je .y
  stc
  jmp .r
.y:
  clc
.r:
  pop rdi
  pop rsi
  ret

dk_esc:                         ; CF if Esc was pressed. Preserves rcx
  push rcx
  mov byte [dkstop],0
  mov word [keystroke],0
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jnz .no
  cmp word [keystroke],23
  jne .no
  mov byte [dkstop],1
  pop rcx
  stc
  ret
.no:
  pop rcx
  clc
  ret

dk_now:                         ; -> rax
  rdtsc
  shl rdx,32
  or rax,rdx
  ret

dk_us:                          ; rax = ticks -> microseconds, at least 1
  imul rax,1000000
  xor edx,edx
  div qword [tschz]
  test rax,rax
  jnz .r
  inc rax
.r: ret

dk_rand:                        ; rax = n -> rax below n
  mov rcx,rax
  mov rax,[dkrng]
  mov rdx,rax
  shl rdx,13
  xor rax,rdx
  mov rdx,rax
  shr rdx,7
  xor rax,rdx
  mov rdx,rax
  shl rdx,17
  xor rax,rdx
  mov [dkrng],rax
  xor edx,edx
  div rcx
  mov rax,rdx
  ret

dk_col:                         ; rax = tenths, ebx = width: as 12.3, to the right
  push rdi
  push rsi
  push rbx
  lea rdi,[dkbuf+39]
  mov byte [rdi],0
  mov ecx,10
  xor edx,edx
  div rcx
  add edx,'0'
  dec rdi
  mov [rdi],dl
  dec rdi
  mov byte [rdi],'.'
  sub ebx,2
.d:
  xor edx,edx
  div rcx
  add edx,'0'
  dec rdi
  mov [rdi],dl
  dec ebx
  test rax,rax
  jnz .d
.p:
  cmp ebx,0
  jle .o
  dec rdi
  mov byte [rdi],' '
  dec ebx
  jmp .p
.o:
  mov rsi,rdi
  call puts
  pop rbx
  pop rsi
  pop rdi
  ret

dk_pass:                        ; eax: 1 = write, 2 = anywhere (and each write flushed); [dkrun] blocks at a time
  push rbx                      ; -> rax = us it took, [dkn] = how many, [dkmax] = us of the longest
  push r12
  push r13
  push r14
  push r15
  mov [dkkind],eax
  xor ebx,ebx
  xor r12d,r12d
  xor r13d,r13d
  mov rax,[bkn]
  xor edx,edx
  div qword [dkrun]
  mov [dkruns],rax
  xor r14d,r14d
  cmp qword [dktime],-1
  je .l                         ; all of it: from the start
  call dk_rand
  mov r14,rax
.l:
  test dword [dkkind],2
  jz .pos
  mov rax,[dkruns]
  call dk_rand
  mov r14,rax
.pos:
  mov rax,r14
  mov rcx,[dkrun]
  imul rax,rcx
  mov [dkat],rax
  test dword [dkkind],1
  jz .read
  mov rdi,[RESP]
  call dk_fill
  call dk_now
  mov r15,rax
  mov rax,[dkat]
  mov rcx,[dkrun]
  mov rsi,[RESP]
  call blk_write
  jc .bad
  test dword [dkkind],2
  jz .timed
  call blk_flush
  jc .bad
  jmp .timed
.read:
  call dk_now
  mov r15,rax
  mov rax,[dkat]
  mov rcx,[dkrun]
  mov rdi,[RESP]
  call blk_read
  jc .bad
.timed:
  call dk_now
  sub rax,r15
  add r12,rax
  cmp rax,r13
  jbe .short
  mov r13,rax
.short:
  test dword [dkkind],1
  jnz .next
  mov rax,[dkat]
  mov rcx,[dkrun]
  call dk_same
  jnc .next
  mov byte [dkwrong],1
  jmp .bad
.next:
  inc rbx
  inc r14
  cmp r14,[dkruns]
  jb .in
  xor r14d,r14d
.in:
  call dk_esc
  jc .bad
  cmp rbx,[dkruns]
  jae .end
  cmp r12,[dktime]
  jb .l
.end:
  cmp dword [dkkind],1
  jne .ok
  call dk_now
  mov r15,rax
  call blk_flush
  jc .bad
  call dk_now
  sub rax,r15
  add r12,rax
.ok:
  mov [dkn],rbx
  mov rax,r13
  call dk_us
  mov [dkmax],rax
  mov rax,r12
  call dk_us
  clc
  jmp .r
.bad:
  stc
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

dk_rate:                        ; rax = us, [dkn] runs of [dkrun] blocks -> tenths of MB/s
  mov rcx,rax
  mov rax,[dkn]
  mov rdx,[dkrun]
  imul rax,rdx
  imul rax,40960
  xor edx,edx
  div rcx
  ret

dk_each:                        ; rax = us -> tenths of ms for each
  xor edx,edx
  div qword [dkn]
dk_tenths:
  add rax,50
  xor edx,edx
  mov ecx,100
  div rcx
  ret

dk_space:                       ; -> [dkvol], [dkfree] in MB
  push rbx
  call vol_open
  test rax,rax
  jnz .bad
  mov qword [fsz],1024
  proto FileGetInfo,[fdir],@g_fsinfo,@fsz,@finfo
  mov rbx,rax
  proto FileClose,[fdir]
  test rbx,rbx
  jnz .bad
  mov rax,[finfo+16]
  shr rax,20
  mov [dkvol],rax
  mov rax,[finfo+24]
  shr rax,20
  mov [dkfree],rax
  clc
  jmp .r
.bad:
  stc
.r:
  pop rbx
  ret

dk_size:                        ; rax = MB wanted -> rax = MB there is room for, said so. CF if too few
  push rbx
  mov rbx,rax
  lea rsi,[p_upd]
  call mkdir
  lea rsi,[p_blk]
  call fdelete                  ; one left by a test that was cut short
  call dk_space
  jc .bad
  print `[the stick's partition: `
  mov eax,[dkvol]
  call putdec
  print ` MB, `
  mov eax,[dkfree]
  call putdec
  print ` MB free]\n`
  mov rax,[dkfree]
  sub rax,DK_KEEP
  jc .few
  cmp rax,DK_KEEP
  jb .few
  cmp rax,rbx
  jbe .ok
  mov rax,rbx
.ok:
  clc
  jmp .r
.few:
  print `[too little room for a test file]\n`
  stc
  jmp .r
.bad:
  print `[the firmware does not say how much room there is]\n`
  stc
.r:
  pop rbx
  ret

dk_seed:
  call dk_now
  or rax,1
  mov [dkrng],rax
  mov rdx,DK_K1
  imul rax,rdx
  mov [dkseed],rax
  mov byte [dkwrong],0
  mov byte [dkstop],0
  ret

cmd_disk:                       ; rsi = what comes after /disk
  push rbx
  push r12
  push r13
  cmp byte [rsi],0
  je .measure
  cmp dword [rsi],' cut'
  jne .usage
  cmp byte [rsi+4],0
  jne .usage
  call cut_run
  jmp .r
.usage:
  print `/disk: how fast is the stick? /disk cut: does it keep what it says it saved, when it is pulled out?\n`
  jmp .r
.measure:
  call cut_look                 ; left by /disk cut: that first
  jnc .r
  mov eax,64
  call dk_size
  jc .r
  mov rbx,rax
  print `[a test file of `
  mov eax,ebx
  call putdec
  print ` MB, deleted afterwards. About a minute; Esc stops]\n`
  call flush
  call dk_seed
  call dk_now
  mov r12,rax
  mov rcx,rbx
  shl rcx,8
  lea rsi,[p_blk]
  call blk_make
  jc .fail
  call dk_now
  sub rax,r12
  call dk_us
  mov qword [dkrun],256
  mov [dkn],rbx
  call dk_rate
  print `  made at `
  xor ebx,ebx
  call dk_col
  print ` MB/s\n                 in a row, MB/s        anywhere, ms each\n  at a time     write      read     saved   longest      read\n`
  call flush
  mov rax,[tschz]
  mov ecx,DK_TIME
  imul rax,rcx
  xor edx,edx
  mov ecx,1000
  div rcx
  mov [dktime],rax
  mov r12d,1
.size:
  mov [dkrun],r12
  call dk_kb
  mov ebx,10
  mov eax,1
  call dk_pass
  jc .closed
  call dk_rate
  call dk_col
  xor eax,eax
  call dk_pass
  jc .closed
  call dk_rate
  call dk_col
  mov eax,3
  call dk_pass
  jc .closed
  call dk_each
  call dk_col
  mov rax,[dkmax]
  call dk_tenths
  call dk_col
  mov eax,2
  call dk_pass
  jc .closed
  call dk_each
  call dk_col
  print `\n`
  call flush
  shl r12,2
  cmp r12,256
  jbe .size
  call blk_close                ; opened again: all of it, as it was written?
  lea rsi,[p_blk]
  call blk_open
  jc .fail
  mov qword [dktime],-1
  mov qword [dkrun],256
  xor eax,eax
  call dk_pass
  jc .closed
  print `[all of it read back: as written]\n`
  call blk_close
  jmp .drop
.closed:
  call blk_close
  print `\n`
.fail:
  call dk_why
.drop:
  call dk_drop
.r:
  call flush
  pop r13
  pop r12
  pop rbx
  ret

dk_kb:                          ; r12 blocks: as KB, in a column. Preserves r12
  lea eax,[r12*4]
  cmp eax,1000
  jae .n
  print ` `
  cmp eax,100
  jae .n
  print ` `
  cmp eax,10
  jae .n
  print ` `
.n:
  print `   `
  call putdec
  print ` KB`
  ret

dk_why:
  cmp byte [dkstop],0
  jne .esc
  cmp byte [dkwrong],0
  jne .wrong
  print `[stopped: the stick refused to read or write]\n`
  ret
.esc:
  print `[stopped]\n`
  ret
.wrong:
  print `[WRONG: the stick gave back something else than was written]\n`
  ret

dk_drop:
  lea rsi,[p_blk]
  call fdelete
  lea rsi,[p_blk]               ; is it gone?
  mov edx,1
  xor r8d,r8d
  call fopen
  jc .gone
  proto FileClose,[fh]
  print `[the test file could not be deleted: \\fumeos\\test.blk]\n`
  ret
.gone:
  print `[the test file is deleted]\n`
  ret

; ---- /disk cut ----
; Saves as fumefs will: new data, flush, then one block that says it counts, flush. The stick is pulled out in
; the middle; afterwards every save it had confirmed must be there, whole.
; Block 0: which test. Blocks 1 and 2, in turn: the number of the save. Then CUT_RUN blocks for each save, round and round.

cut_block:                      ; rdi = buffer, rax = block, rdx = save: a block that says it counts
  push rdi
  push rdx
  call cut_seed
  mov ecx,1
  call dk_fill
  pop rdx
  pop rdi
  mov rax,'FUMECUT1'
  mov [rdi],rax
  mov [rdi+8],rdx
  mov rax,[cutid]
  mov [rdi+16],rax
  ret

cut_seed:                       ; rdx = save. Preserves rax
  mov rcx,DK_K2
  imul rdx,rcx
  add rdx,[cutid]
  mov [dkseed],rdx
  ret

cut_get:                        ; rax = block: is it whole, and of this test? -> rdx = its save
  push rbx
  mov rbx,rax
  mov ecx,1
  mov rdi,[RESP]
  call blk_read
  jc .r
  mov rsi,[RESP]
  mov rax,'FUMECUT1'
  cmp rax,[rsi]
  jne .bad
  cmp rbx,0
  jne .id
  mov rax,[rsi+16]
  mov [cutid],rax
.id:
  mov rdx,[rsi+8]
  lea rdi,[rsi+M2]
  mov rax,rbx
  call cut_block
  mov rsi,[RESP]
  lea rdi,[rsi+M2]
  mov ecx,512
  repe cmpsq
  jne .bad
  mov rsi,[RESP]
  mov rdx,[rsi+8]
  clc
  jmp .r
.bad:
  stc
.r:
  pop rbx
  ret

cut_place:                      ; rax = save -> rax = its first block; [dkruns] = saves there is room for
  push rax
  mov rax,[bkn]
  sub rax,3
  shr rax,3
  mov [dkruns],rax
  pop rax
  xor edx,edx
  div qword [dkruns]
  lea rax,[rdx*8+3]
  ret

cut_data:                       ; rax = save: is its data there, whole?
  push rbx
  push r12
  mov rbx,rax
  call cut_place
  mov r12,rax
  mov ecx,CUT_RUN
  mov rdi,[RESP]
  call blk_read
  jc .r
  mov rdx,rbx
  call cut_seed
  mov rax,r12
  mov ecx,CUT_RUN
  call dk_same
.r:
  pop r12
  pop rbx
  ret

cut_look:                       ; a file of /disk cut on the stick: what became of its saves. CF if there is none
  push rbx
  push r12
  push r13
  push r14
  lea rsi,[p_blk]
  call blk_open
  jc .r
  cmp qword [bkn],CUT_RUN*2+3
  jb .none
  xor eax,eax
  call cut_get
  jc .none
  xor ebx,ebx                   ; the newest save
  mov eax,1
  call cut_get
  jc .two
  mov rbx,rdx
.two:
  mov eax,2
  call cut_get
  jc .newest
  cmp rdx,rbx
  jbe .newest
  mov rbx,rdx
.newest:
  test rbx,rbx
  jnz .some
  print `[after /disk cut: no save on the stick at all]\n`
  jmp .drop
.some:
  print `[after /disk cut: the newest save on the stick is number `
  mov eax,ebx
  call putdec
  print `. It must not be lower than the last one confirmed on the screen]\n`
  mov rax,rbx
  call cut_data
  jc .torn
  print `[its data is whole]\n`
  jmp .older
.torn:
  print `[DAMAGED: its data is not whole, although it says it counts]\n`
.older:                         ; those before it which nothing has overwritten: the next save may have, the oldest one
  xor r13d,r13d
  xor r14d,r14d
  mov r12,rbx
.l:
  dec r12
  jz .sum
  mov rax,rbx
  sub rax,r12
  add rax,2
  cmp rax,[dkruns]
  ja .sum
  inc r13d
  mov rax,r12
  call cut_data
  jnc .l
  inc r14d
  jmp .l
.sum:
  print `[of the `
  mov eax,r13d
  call putdec
  print ` saves before it, damaged: `
  mov eax,r14d
  call putdec
  print `]\n`
.drop:
  call blk_close
  call dk_drop
  clc
  jmp .r
.none:
  call blk_close
  stc
.r:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

cut_run:
  push rbx
  push r12
  push r13
  print `This finds out whether the stick keeps what it says it saved. fumeos saves again and again;\nwhile the numbers run, pull the stick out. Then put it back, restart, and type /disk.\nThe stick also holds your key, apps and documents: have a copy, pulling it out can damage its file table.\nPress y to start, any other key not to: `
  call flush
.old:                           ; not a key pressed before it was asked
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .old
.k:
  proto ReadKeyStroke,[CONIN],@keystroke
  test rax,rax
  jz .key
  bs Stall,1000
  jmp .k
.key:
  mov ax,[keystroke+2]
  or al,0x20
  cmp ax,'y'
  je .go
  print `no\n`
  jmp .r
.go:
  print `yes\n`
  mov eax,CUT_BLOCKS/256
  call dk_size
  jc .r
  mov rbx,rax
  call dk_seed
  mov rax,[dkseed]
  mov [cutid],rax
  mov rcx,rbx
  shl rcx,8
  lea rsi,[p_blk]
  call blk_make
  jc .fail
  xor eax,eax
  xor edx,edx
  call cut_mark
  jc .fail
  print `[now, whenever you like. Esc, or three minutes: it ends by itself]\n`
  call flush
  call dk_now
  mov r12,rax                   ; when it began
  mov r13,rax                   ; when a number was shown
  xor ebx,ebx
.l:
  inc rbx
  mov rax,rbx
  call cut_place
  push rax
  mov rdx,rbx
  call cut_seed
  mov ecx,CUT_RUN
  mov rdi,[RESP]
  call dk_fill
  pop rax
  mov ecx,CUT_RUN
  mov rsi,[RESP]
  call blk_write
  jc .gone
  call blk_flush
  jc .gone
  mov eax,ebx
  and eax,1
  inc eax
  mov rdx,rbx
  call cut_mark
  jc .gone
  call dk_now
  sub rax,r13
  cmp rax,[tschz]
  jb .quiet
  call dk_now
  mov r13,rax
  print `  confirmed: `
  mov eax,ebx
  call putdec
  print `\n`
  call flush
.quiet:
  call dk_esc
  jc .end
  mov rax,[tschz]
  imul rax,180
  add rax,r12
  mov rcx,rax
  call dk_now
  cmp rax,rcx
  jb .l
.end:
  call blk_close
  print `[ended without a cut]\n`
  call dk_drop
  jmp .r
.gone:                          ; the file is not closed: nobody is there to answer
  mov qword [bkn],0
  print `[the stick no longer answers. LAST CONFIRMED: `
  lea eax,[rbx-1]
  call putdec
  print `. Put it back in, restart, and type /disk]\n`
  jmp .r
.fail:
  call dk_why
  call dk_drop
.r:
  call flush
  pop r13
  pop r12
  pop rbx
  ret

cut_mark:                       ; rax = block, rdx = save: written and flushed
  push rax
  mov rdi,[RESP]
  call cut_block
  pop rax
  mov ecx,1
  mov rsi,[RESP]
  call blk_write
  jc .r
  call blk_flush
.r: ret

p_blk: db '\fumeos\test.blk',0
