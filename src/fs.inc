; ---- fumefs: reading an encrypted area (docs/fumefs.md; tools/fumefs.py is the reference) ----
; Everything in the area may have been written by somebody else: nothing is used before its seal and then its sense
; were checked, and what cannot be right is refused, not guessed at.
; The area was opened with blk_open. [FSMEM] = FS_SIZE bytes (FF_END or more), page aligned. The includer provides
; blk_read, [bkn], and pb_poll for pbkdf2.
; Limits of this version, refused with a message of their own: areas up to 4 GB, a tree of up to 8 levels, and
; fs_check with up to 131072 files.
; Strings: [fserr] says why something failed. [fssay] is called with notes and with what fs_check finds; it and the
; callback of fs_list may change the volatile registers, but not call anything here but fs_find.
FF_MAXBLK equ 1<<20
FF_LEVELS equ 8
FF_SLOTS  equ 768                ; tree nodes kept in memory
FF_ENT    equ 24                 ; fs_check, per file: number, size, place of its folder, names, folder?, state, data seen
FF_FILES  equ (FF_SLOTS<<12)/FF_ENT
; what is where in [FSMEM]
FF_MAPS   equ 0                  ; one bit per block: used by the tree of superblock 1, of superblock 2
FF_MAP    equ FF_MAXBLK/8
FF_NOTED  equ 2*FF_MAP           ; and already mentioned as damaged
FF_PIECE  equ 3*FF_MAP
FF_PATH   equ FF_PIECE+65536     ; a node per level
FF_HEAD   equ FF_PATH+FF_LEVELS*4096
FF_TAGS   equ FF_HEAD+8192       ; which node is in each place of the cache: its whole pointer
FF_CACHE  equ FF_TAGS+FF_SLOTS*64
FF_END    equ FF_CACHE+(FF_SLOTS<<12)
; offsets in the header
FH_PASS   equ 64
FH_MASTER equ 160
FH_CERT   equ 512
FH_MAC    equ 4032
FH_SUM    equ 4064
; a pointer: block, second copy or 0, length, kind (1 node, 2 data), generation, nonce, tag
FP_COPY   equ 4
FP_LEN    equ 8
FP_KIND   equ 12
FP_NONCE  equ 24
FP_TAG    equ 48

%macro ffmem 2                  ; register = address in [FSMEM]
  mov %1,[FSMEM]
  add %1,%2
%endmacro
%macro ffail 1+                 ; the reason, and CF
  uiset fserr,%1
  stc
%endmacro
%macro ffput 1+                 ; text into the message
  str_rsi %1
  call ff_puts
%endmacro

; ---- open and close ----
fs_open:                        ; rsi,rcx = passphrase. CF: [fserr]
  push rbx
  push r12
  mov rbx,rsi
  mov r12,rcx
  call fs_close
  cmp r12,256
  ja .long
  mov rax,[bkn]
  mov [ff_blks],rax
  test rax,rax
  jz .none
  cmp rax,FF_MAXBLK
  ja .big
  call ff_header
  jc .bad
  mov rdi,rax
  mov rsi,rbx
  mov rcx,r12
  call ff_unlock
  jc .bad
  call ff_start
  jc .bad
  mov qword [ff_up],1
  clc
  jmp .r
.long:
  uiset fserr,'the passphrase is too long'
  jmp .bad
.none:
  uiset fserr,'no fumefs here'
  jmp .bad
.big:
  uiset fserr,'areas over 4 GB are too large for this version'
.bad:
  call ff_wipe
  stc
.r:
  pop r12
  pop rbx
  ret

fs_close:                       ; keys and everything read are gone from memory. Any time, also twice
  mov qword [fsnotes],0
  mov qword [fsbad],0
ff_wipe:
  mov qword [ff_up],0
  xor eax,eax
  lea rdi,[ff_sec]              ; also names, pointers and messages: all but the reason
  mov ecx,FF_ALL/8
  rep stosq
  lea rdi,[fsno]
  mov ecx,4
  rep stosq
  mov rdi,[FSMEM]
  test rdi,rdi
  jz .r
  mov ecx,FF_END/8
  rep stosq
.r: ret

ff_wipesec:                     ; what was needed only for opening
  xor eax,eax
  lea rdi,[ff_sec]
  mov ecx,FF_SEC/8
  rep stosq
  ret

; ---- the header ----
ff_header:                      ; -> rax = the copy that counts. CF: none does
  push rbx
  push r12
  xor r12d,r12d                 ; which are good, one bit each
  mov ebx,1                     ; the last block first, so that the reason given is that of block 0
.l:
  xor eax,eax
  test ebx,ebx
  jz .at
  mov rax,[ff_blks]
  dec rax
.at:
  call .where
  mov ecx,1
  call blk_read
  jc .unread
  call .where
  mov rsi,rdi
  call ff_hcheck
  jc .next
  mov ecx,ebx
  mov edx,1
  shl edx,cl
  or r12d,edx
  jmp .next
.unread:
  uiset fserr,'the header cannot be read'
.next:
  dec ebx
  jns .l
  test r12d,r12d
  jz .bad
  ffmem rsi,FF_HEAD
  lea rdi,[rsi+4096]
  cmp r12d,3
  jne .one
  mov rax,[rsi+40]              ; the later change; if they are equal, the first
  cmp rax,[rdi+40]
  jb .second
  xor ebx,ebx
  mov ecx,512
  repe cmpsq
  jne .note
  jmp .ok
.one:
  mov ebx,r12d
  shr ebx,1
  jmp .note
.second:
  mov ebx,1
.note:
  ffput 'one copy of the header is damaged or old'
  call ff_note
.ok:
  call .where
  mov rax,rdi
  clc
  jmp .r
.bad:
  stc
.r:
  pop r12
  pop rbx
  ret
.where:                         ; rdi = the place for copy ebx. Preserves the others
  mov edi,ebx
  shl edi,12
  add rdi,[FSMEM]
  add rdi,FF_HEAD
  ret

ff_hcheck:                      ; rsi = header: what can be told without the key
  push rbx
  mov rbx,rsi
  mov rax,[rsi]
  cmp rax,[ff_magic]
  jne .none
  mov ecx,FH_SUM
  lea rdi,[ff_dig]
  call sha256
  lea rsi,[ff_dig]
  lea rdi,[rbx+FH_SUM]
  mov ecx,4
  repe cmpsq
  jne .damaged
  cmp dword [rbx+8],1
  jne .version
  cmp dword [rbx+12],4096
  jne .version
  mov eax,[rbx+48]              ; iterations, 1 to 50 million
  dec eax
  cmp eax,50000000
  jae .sense
  movzx eax,word [rbx+52]       ; the certificates
  cmp eax,1400
  ja .sense
  movzx eax,word [rbx+54]
  cmp eax,1400
  ja .sense
  mov rax,[rbx+32]
  cmp rax,[ff_blks]
  jne .size
  clc
  jmp .r
.none:
  ffail 'no fumefs here'
  jmp .r
.damaged:
  ffail 'the header is damaged'
  jmp .r
.version:
  ffail 'a version of fumefs not known here'
  jmp .r
.sense:
  ffail 'the header makes no sense'
  jmp .r
.size:
  ffail 'the area does not have the size it was made with'
.r:
  pop rbx
  ret

; passphrase -> private key -> master key -> the keys in use
ff_unlock:                      ; rsi,rcx = passphrase, rdi = header
  push rbx
  push r12
  mov rbx,rdi
  mov rax,[rbx+16]
  mov [ff_id],rax
  mov rax,[rbx+24]
  mov [ff_id+8],rax
  lea rdx,[rbx+FH_PASS]
  mov eax,[rbx+48]
  lea rdi,[ff_k1]
  call pbkdf2
  jc .stopped
  lea rsi,[rbx+FH_PASS+40]
  call .take
  str_rsi 'fumefs private key'
  call ff_aadid
  lea r8,[ff_k1]
  lea r9,[rbx+FH_PASS+16]
  lea rax,[rbx+FH_PASS+72]
  call .open
  jc .wrong

  movzx r12d,word [rbx+52]      ; the certificate's public key: after the only curve known here
  lea r12,[rbx+r12+FH_CERT]     ; its end
  lea rdx,[rbx+FH_CERT]
.find:
  lea rax,[rdx+25]
  cmp rax,r12
  ja .cert
  mov rsi,rdx
  lea rdi,[ff_spki]
  mov ecx,25
  repe cmpsb
  je .found
  inc rdx
  jmp .find
.found:
  lea rax,[rdx+24+65]
  cmp rax,r12
  ja .cert
  lea r12,[rdx+24]
  lea rsi,[ff_priv]
  lea rdi,[ff_info+17+65]
  call p256_pub
  jc .cert
  lea rsi,[ff_info+17+65]       ; must be that of the private key; then it needs no other check
  mov rdi,r12
  mov ecx,65
  repe cmpsb
  jne .cert

  lea rsi,[ff_priv]
  lea rdx,[rbx+FH_MASTER]
  lea rdi,[ff_k1]
  call p256_ecdh
  jc .master
  str_rsi 'fumefs master key'
  lea rdi,[ff_info]
  mov ecx,17
  rep movsb
  lea rsi,[rbx+FH_MASTER]
  mov ecx,65
  rep movsb
  lea rsi,[ff_k1]
  mov ecx,32
  lea r8,[ff_id]
  lea rdx,[ff_info]
  mov r9d,17+65+65
  lea rdi,[ff_k2]
  call hkdf32
  jc .master
  lea rsi,[rbx+FH_MASTER+89]
  call .take
  str_rsi 'fumefs master key'
  call ff_aadid
  lea r8,[ff_k2]
  lea r9,[rbx+FH_MASTER+65]
  lea rax,[rbx+FH_MASTER+121]
  call .open
  jc .master

  str_rsi 'fumefs data'
  lea rdi,[ff_kd]
  call .derive
  jc .master
  str_rsi 'fumefs superblocks'
  lea rdi,[ff_ks]
  call .derive
  jc .master
  str_rsi 'fumefs header'
  lea rdi,[ff_kh]
  call .derive
  jc .master
  mov rsi,rbx                   ; and nobody changed the header who lacks them
  call ff_hmac
  lea rsi,[ff_dig]
  lea rdi,[rbx+FH_MAC]
  mov ecx,4
  xor edx,edx
.mac:
  mov rax,[rsi]
  xor rax,[rdi]
  or rdx,rax
  add rsi,8
  add rdi,8
  dec ecx
  jnz .mac
  test rdx,rdx
  jnz .changed
  call ff_wipesec
  clc
  jmp .r
.stopped:
  uiset fserr,'stopped'
  jmp .bad
.wrong:
  uiset fserr,'wrong passphrase'
  jmp .bad
.cert:
  uiset fserr,"the certificate is not the vault's"
  jmp .bad
.master:
  uiset fserr,'the master key is damaged'
  jmp .bad
.changed:
  uiset fserr,'somebody changed the header'
.bad:
  call ff_wipesec
  stc
.r:
  pop r12
  pop rbx
  ret
.take:                          ; 32 sealed bytes, to be opened in place
  lea rdi,[ff_priv]
  mov ecx,4
  rep movsq
  ret
.open:                          ; what .take took: r8 key, r9 nonce, rax tag, rdx length of ff_aad
  lea rsi,[ff_priv]
  mov ecx,32
  lea rdi,[ff_aad]
  jmp xunseal
.derive:                        ; a key from the master key: rsi = asciz purpose, rdi = out
  mov rdx,rsi
  xor r9d,r9d
.len:
  inc r9d
  cmp byte [rdx+r9],0
  jne .len
  lea rsi,[ff_priv]
  mov ecx,32
  lea r8,[ff_id]
  jmp hkdf32

ff_aadid:                       ; rsi = asciz: ff_aad = it and the id of the area -> rdx = length
  lea rdi,[ff_aad]
.l:
  lodsb
  test al,al
  jz .id
  stosb
  jmp .l
.id:
  lea rsi,[ff_id]
  mov ecx,16
  rep movsb
  lea rax,[ff_aad]
  mov rdx,rdi
  sub rdx,rax
  ret

ff_hmac:                        ; ff_dig = HMAC of the header at rsi under ff_kh; hmac takes only short texts
  ffmem rdi,FF_PIECE
  push rdi
  mov al,0x36
  call .pad
  mov ecx,FH_MAC/8
  rep movsq
  pop rsi
  push rsi
  mov ecx,64+FH_MAC
  lea rdi,[ff_dig]
  call sha256
  pop rdi
  push rdi
  mov al,0x5C
  call .pad
  lea rsi,[ff_dig]
  mov ecx,4
  rep movsq
  pop rsi
  push rsi
  mov ecx,96
  lea rdi,[ff_dig]
  call sha256
  pop rdi
  mov ecx,12
  xor eax,eax
  rep stosq
  ret
.pad:                           ; 64 bytes at rdi: the key and al. Preserves rsi, rdi goes on
  lea rdx,[ff_kh]
  mov ecx,32
.k:
  mov ah,[rdx]
  xor ah,al
  mov [rdi],ah
  inc rdx
  inc rdi
  dec ecx
  jnz .k
  mov ecx,32
  rep stosb
  ret

; ---- the superblocks: the newest one whose tree is whole ----
ff_start:
  push rbx
  push r12
  push r13
  mov qword [fserr],0           ; .none asks for the reason: not that of an earlier try
  xor r12d,r12d                 ; slot - 1
.slot:
  lea rbx,[ff_sb]
  mov eax,r12d
  shl eax,7
  add rbx,rax                   ; what it says
  lea rdi,[ff_sbst]
  mov qword [rdi+r12*8],0
  lea rax,[r12+1]
  mov ecx,1
  ffmem rdi,FF_PIECE
  call blk_read
  jc .sbad
  str_rsi 'fumefs superblock'
  call ff_aadid
  lea rdi,[ff_aad]
  lea eax,[r12+1]
  mov [rdi+rdx],al
  inc rdx
  ffmem r9,FF_PIECE             ; nonce, tag, the rest
  lea rsi,[r9+40]
  lea rax,[r9+24]
  mov ecx,4096-40
  lea r8,[ff_ks]
  call xunseal
  jc .sbad
  ffmem rsi,FF_PIECE+40
  mov rdi,rbx
  mov ecx,12
  rep movsq
  lea rdi,[ff_sbst]
  mov qword [rdi+r12*8],1
  call .map
  mov rdi,rax
  lea rsi,[rbx+32]
  call ff_walk
  jc .tbad
  lea rdi,[ff_sbst]
  mov qword [rdi+r12*8],2
  jmp .next
.sbad:
  ffput 'superblock '
  lea rax,[r12+1]
  call ff_putn
  ffput ' is damaged'
  call ff_note
  jmp .next
.tbad:
  ffput 'the tree of save '
  mov rax,[rbx]
  call ff_putn
  ffput ' is damaged ('
  mov rsi,[fserr]
  call ff_puts
  ffput ')'
  call ff_note
.next:
  inc r12d
  cmp r12d,2
  jb .slot

  mov r13d,2                    ; the newest whole one: neither yet
  xor r12d,r12d
.pick:
  lea rdi,[ff_sbst]
  cmp qword [rdi+r12*8],2
  jne .p2
  cmp r13d,2
  je .p1
  mov rax,[ff_sb+128]           ; both are: the second unless it is older
  cmp rax,[ff_sb]
  jb .p2
.p1:
  mov r13d,r12d
.p2:
  inc r12d
  cmp r12d,2
  jb .pick
  cmp r13d,2
  je .none
  lea rbx,[ff_sb]
  mov eax,r13d
  shl eax,7
  add rbx,rax
  lea rax,[r13+1]
  mov [ff_slot],rax
  mov rax,[rbx+16]
  mov [ff_next],rax
  lea rsi,[rbx+32]
  lea rdi,[ff_root]
  mov ecx,8
  rep movsq
  mov r12d,r13d
  call .map
  mov [ff_now],rax
  mov rdx,[rbx]                 ; the highest number there is, also of one that is not whole
  mov [ff_gen],rdx
  mov qword [ff_before],0
  xor r12d,1                    ; the other one
  lea rdi,[ff_sbst]
  mov rcx,[rdi+r12*8]
  test rcx,rcx
  jz .ok
  cmp ecx,2
  jne .gen
  call .map
  mov [ff_before],rax
.gen:
  mov eax,r12d
  shl eax,7
  lea rdi,[ff_sb]
  mov rax,[rdi+rax]
  cmp rax,[ff_gen]
  jbe .ok
  mov [ff_gen],rax
  ffput 'going on from save '
  mov rax,[rbx]
  call ff_putn
  ffput ': what the last one changed is lost'
  call ff_note
.ok:
  clc
  jmp .r
.none:                          ; too deep is not damage: that reason stays
  lea rax,[ff_deep]
  cmp rax,[fserr]
  je .n2
  uiset fserr,'no whole tree: nothing can be read'
.n2:
  stc
.r:
  pop r13
  pop r12
  pop rbx
  ret
.map:                           ; rax = the bitmap of slot r12 + 1
  mov eax,r12d
  imul eax,FF_MAP
  add rax,[FSMEM]
  ret

; Every node of a tree, and that no block has two uses
ff_walk:                        ; rsi = pointer to the root, rdi = bitmap to fill in
  push rbx
  push rbp
  push r12
  push r13
  push r14
  mov r13,rsi
  mov [ff_bm],rdi
  xor eax,eax
  mov ecx,FF_MAP/8
  rep stosq
  uiset fserr,'no whole tree'
  xor ebx,ebx                   ; how far below the root
  mov r12d,-1                   ; the level it must have; the root any
.down:                          ; r13 = pointer to a node
  mov rsi,r13
  call ff_claim
  jc .r
  mov rsi,r13
  call ff_node
  jc .r
  movzx eax,byte [rsi]
  cmp r12d,-1
  je .any
  cmp eax,r12d
  jne .level
.any:
  call ff_frame
  mov rbp,rdi
  mov ecx,512
  rep movsq
  lea rdi,[ff_idx]
  mov qword [rdi+rbx*8],0
.next:
  lea rdi,[ff_idx]
  mov r14,[rdi+rbx*8]
  movzx eax,word [rbp+2]
  cmp r14d,eax
  jae .up
  inc qword [rdi+rbx*8]
  mov rsi,rbp
  mov eax,r14d
  call ff_entry
  cmp byte [rbp],0
  jne .inner
  cmp byte [rsi],3              ; in a leaf only data can point to more
  jne .next
  test edx,edx
  jz .next
  cmp byte [rdi],1
  jne .next
  cmp edx,65
  jne .sense
  lea rsi,[rdi+1]
  cmp dword [rsi+FP_KIND],2
  jne .sense
  call ff_claim
  jc .r
  jmp .next
.inner:
  mov r13,rdi                   ; ff_node sees to it that it is one to a node
  movzx r12d,byte [rbp]         ; one less with each step down, so this ends
  dec r12d
  inc ebx
  jmp .down
.up:
  test ebx,ebx
  jz .ok
  dec ebx
  call ff_frame
  mov rbp,rdi
  jmp .next
.ok:
  clc
  jmp .r
.level:
  ffail 'a node at the wrong level'
  jmp .r
.sense:
  ffail 'a senseless pointer'
.r:
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret

ff_frame:                       ; rdi = the node of the path at depth ebx. Preserves the others
  mov edi,ebx
  shl edi,12
  add rdi,[FSMEM]
  add rdi,FF_PATH
  ret

ff_claim:                       ; rsi = pointer: its blocks, both copies, are used from now on. CF: outside, or used already
  mov r8d,[rsi+FP_LEN]
  add r8,4095
  shr r8,12                     ; blocks in a run
  jz .out
  mov eax,[rsi]
  test eax,eax
  jz .out
  call .run
  jc .r
  mov eax,[rsi+FP_COPY]
  test eax,eax
  jz .r
.run:                           ; from block rax on
  cmp rax,3                     ; behind the header and the superblocks, before the header's copy
  jb .out
  lea rdx,[rax+r8]
  mov rcx,[ff_blks]
  dec rcx
  cmp rdx,rcx
  ja .out
  mov r10,[ff_bm]
.b:
  mov r9,rax
  shr r9,6
  mov r11,[r10+r9*8]
  bt r11,rax
  jc .twice
  mov ecx,eax
  mov edx,1
  shl rdx,cl
  or r11,rdx
  mov [r10+r9*8],r11
  inc rax
  dec r8d
  jnz .b
  mov r8d,[rsi+FP_LEN]          ; for the second copy
  add r8,4095
  shr r8,12
  clc
.r: ret
.out:
  ffail 'a block outside the area'
  ret
.twice:
  ffail 'a block is used twice'
  ret

; ---- sealed blocks and nodes ----
ff_fetch:                       ; rsi = pointer, rdi = room for whole blocks: read, checked, decrypted
  push rbx
  push r12
  push r13
  mov r12,rdi
  lea rdi,[ff_fp]               ; where it came from may be overwritten
  mov ecx,8
  rep movsq
  mov ebx,[ff_fp+FP_LEN]
  dec ebx
  cmp ebx,65536
  jae .sense
  shr ebx,12
  inc ebx                       ; blocks
  mov eax,[ff_fp+FP_KIND]
  cmp eax,2
  je .kind
  cmp eax,1
  jne .sense
  cmp dword [ff_fp+FP_LEN],4096
  jne .sense
.kind:
  xor r13d,r13d                 ; the first copy, then the second
.copy:
  lea rsi,[ff_fp]
  mov eax,[rsi+r13*4]
  test eax,eax
  jz .next
  call ff_unseal
  jnc .r
  lea rsi,[ff_fp]
  cmp dword [rsi+FP_COPY],0
  je .next
  mov eax,[rsi+r13*4]
  call ff_noted
  jc .next
  ffput 'block '
  lea rsi,[ff_fp]
  mov eax,[rsi+r13*4]
  call ff_putn
  ffput ' is damaged; its other copy serves'
  call ff_note
.next:
  inc r13d
  cmp r13d,2
  jb .copy
  ffail 'a block is damaged'
  jmp .r
.sense:
  ffail 'a senseless pointer'
.r:
  pop r13
  pop r12
  pop rbx
  ret

ff_unseal:                      ; block rax, count ebx, to r12, by the pointer in ff_fp. CF: damaged
  cmp ebx,16                    ; there is never room for more
  ja .no
  mov ecx,ebx
  mov rdi,r12
  call blk_read
  jc .r
  lea rdi,[ff_aad]              ; the area and the pointer's first 24 bytes
  lea rsi,[ff_id]
  mov ecx,2
  rep movsq
  lea rsi,[ff_fp]
  mov ecx,3
  rep movsq
  lea r8,[ff_kd]
  lea r9,[ff_fp+FP_NONCE]
  lea rax,[ff_fp+FP_TAG]
  mov rsi,r12
  mov ecx,ebx
  shl ecx,12
  lea rdi,[ff_aad]
  mov edx,40
  call xunseal
.r: ret
.no:
  stc
  ret

ff_noted:                       ; CF if block eax was mentioned before; it is from now on
  cmp eax,FF_MAXBLK
  jae .r                        ; outside: there is no bit for it
  mov ecx,eax
  shr eax,6
  ffmem rdi,FF_NOTED
  lea rdi,[rdi+rax*8]
  mov rax,[rdi]
  bt rax,rcx
  jc .r
  mov edx,1
  shl rdx,cl
  or rax,rdx
  mov [rdi],rax
  clc
.r: ret

ff_node:                        ; rsi = pointer -> rsi = the node, checked; good until the next call
  push rbx
  push r12
  lea rdi,[ff_np]
  mov ecx,8
  rep movsq
  cmp dword [ff_np+FP_KIND],1
  jne .sense
  mov eax,[ff_np+FP_TAG]        ; tags are as good as random: one place for each
  xor edx,edx
  mov ecx,FF_SLOTS
  div ecx
  mov eax,edx
  shl edx,6
  shl eax,12
  ffmem rbx,FF_TAGS
  add rbx,rdx
  ffmem r12,FF_CACHE
  add r12,rax
  lea rsi,[ff_np]
  mov rdi,rbx
  mov ecx,8
  repe cmpsq
  je .hit
  mov qword [rbx+8],0           ; nobody's, until it has passed
  lea rsi,[ff_np]
  mov rdi,r12
  call ff_fetch
  jc .r
  mov rsi,r12
  call ff_ncheck
  jc .r
  lea rsi,[ff_np]
  mov rdi,rbx
  mov ecx,8
  rep movsq
.hit:
  mov rsi,r12
  clc
  jmp .r
.sense:
  ffail 'a senseless pointer'
.r:
  pop r12
  pop rbx
  ret

; A node: level (0 a leaf), 0, entries (2), bytes in use (2), 0 (2); where each entry is (2 each); the entries, one
; after the other: lengths of key and value (2 each), key, value. The rest of the block is 0.
ff_ncheck:                      ; rsi = node of 4096 bytes
  push rbx
  push rbp
  push r12
  push r13
  push r14
  push r15
  mov rbx,rsi
  cmp byte [rbx+1],0
  jne .sense
  cmp word [rbx+6],0
  jne .sense
  movzx r12d,word [rbx+2]
  movzx r13d,word [rbx+4]       ; in use
  lea r14d,[r12*2+8]            ; where the next entry must be
  cmp r14d,r13d
  ja .sense
  cmp r13d,4096
  ja .sense
  mov ecx,4096
  sub ecx,r13d
  lea rdi,[rbx+r13]
  jz .full
  xor edx,edx
.z:
  or dl,[rdi]
  inc rdi
  dec ecx
  jnz .z
  test dl,dl
  jnz .sense
.full:
  xor r15d,r15d                 ; entry
  xor ebp,ebp                   ; the key before it
.e:
  cmp r15d,r12d
  jae .end
  movzx eax,word [rbx+r15*2+8]
  cmp eax,r14d
  jne .sense
  add r14d,4
  cmp r14d,r13d
  ja .sense
  movzx ecx,word [rbx+rax]
  movzx edx,word [rbx+rax+2]
  test ecx,ecx
  jz .sense
  cmp byte [rbx],0
  je .v
  cmp edx,64                    ; above the leaves every value is a pointer
  jne .sense
.v:
  lea rsi,[rbx+r14]             ; the key
  add r14d,ecx
  add r14d,edx
  cmp r14d,r13d
  ja .sense
  test rbp,rbp
  jz .first
  mov rdi,rbp
  movzx edx,word [rdi-4]
  push rsi
  call ff_cmp
  pop rsi
  jbe .order
.first:
  mov rbp,rsi
  inc r15d
  jmp .e
.end:
  cmp r14d,r13d
  jne .sense
  cmp byte [rbx],FF_LEVELS
  jae .deep
  clc
  jmp .r
.deep:
  lea rax,[ff_deep]
  mov [fserr],rax
  stc
  jmp .r
.order:
  ffail 'a node out of order'
  jmp .r
.sense:
  ffail 'a senseless node'
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret

ff_entry:                       ; rsi = node, eax = entry -> rsi,rcx = key, rdi,rdx = value
  movzx eax,word [rsi+rax*2+8]
  add rsi,rax
  movzx ecx,word [rsi]
  movzx edx,word [rsi+2]
  add rsi,4
  lea rdi,[rsi+rcx]
  ret

ff_cmp:                         ; rsi,rcx against rdi,rdx as bytes: CF if below, ZF if the same. Clobbers r8
  mov r8,rcx
  cmp rcx,rdx
  jbe .m
  mov rcx,rdx
.m:
  cmp rcx,rcx                   ; nothing to compare is the same
  repe cmpsb
  jne .r
  cmp r8,rdx
.r: ret

; ---- the tree ----
ff_find:                        ; the key in ff_key, [ff_klen] -> rsi,rcx = value. CF: eax = 0 not there, 1 damaged
  push rbx
  push rbp
  push r12
  push r13
  push r14
  mov ebp,FF_LEVELS
  lea rsi,[ff_root]
.node:
  dec ebp
  js .bad
  call ff_node
  jc .dam
  mov rbx,rsi
  xor r12d,r12d                 ; the first entry above the key is one of r12 ... r13
  movzx r13d,word [rbx+2]
.half:
  cmp r12d,r13d
  jae .there
  lea r14d,[r12+r13]
  shr r14d,1
  mov rsi,rbx
  mov eax,r14d
  call ff_entry
  lea rdi,[ff_key]
  mov rdx,[ff_klen]
  call ff_cmp
  ja .above
  lea r12d,[r14+1]
  jmp .half
.above:
  mov r13d,r14d
  jmp .half
.there:
  cmp byte [rbx],0
  je .leaf
  cmp word [rbx+2],0
  je .bad
  sub r12d,1
  jnc .child
  xor r12d,r12d                 ; below them all: the first
.child:
  mov rsi,rbx
  mov eax,r12d
  call ff_entry
  mov rsi,rdi
  jmp .node
.leaf:
  sub r12d,1
  jc .no
  mov rsi,rbx
  mov eax,r12d
  call ff_entry
  push rdi
  push rdx
  lea rdi,[ff_key]
  mov rdx,[ff_klen]
  call ff_cmp
  pop rcx
  pop rsi
  jne .no
  clc
  jmp .r
.no:
  xor eax,eax
  stc
  jmp .r
.bad:
  uiset fserr,'a senseless node'
.dam:
  mov eax,1
  stc
.r:
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret

; The walk saw each block used once. But the two copies of a node can say different things (who has the keys can make
; that), and what is read later may be the other one: so whoever goes down the tree again counts the nodes.
ff_count:                       ; from here on
  mov rax,[ff_blks]
  mov [ff_left],rax
  ret
ff_step:                        ; one more. CF: more than there are blocks
  dec qword [ff_left]
  js .no
  clc
  ret
.no:
  ffail 'a tree without an end'
  ret

ff_scan:                        ; all entries whose key begins with al and the number rdx: ff_more gives them
  mov [ff_pre],al
  bswap rdx
  mov [ff_pre+1],rdx
  call ff_count
  lea rsi,[ff_root]
  call ff_node
  jc .r
  ffmem rdi,FF_PATH
  mov ecx,512
  rep movsq
  mov qword [ff_dep],0
  mov qword [ff_idx],0
  clc
.r: ret

ff_more:                        ; -> eax = 1: rsi,rcx = key, rdi,rdx = value, good until ff_more; 0: no more. CF: damaged
  push rbx
  push rbp
  push r12
  mov ebx,[ff_dep]
.frame:
  call ff_frame
  mov rbp,rdi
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
  jne .inner
  cmp ecx,9
  jb .next
  mov al,[ff_pre]
  cmp al,[rsi]
  jne .next
  mov rax,[ff_pre+1]
  cmp rax,[rsi+1]
  jne .next
  mov [ff_dep],rbx
  mov eax,1
  clc
  jmp .r
.inner:                         ; into those only that can have some
  cmp ecx,9
  jbe .short
  mov ecx,9
.short:
  lea rdi,[ff_pre]
  mov edx,9
  call ff_cmp
  ja .next
  lea eax,[r12+1]
  movzx ecx,word [rbp+2]
  cmp eax,ecx
  jae .into
  mov rsi,rbp
  call ff_entry
  lea rdi,[ff_pre]
  mov edx,9
  call ff_cmp
  jb .next
.into:
  call ff_step
  jc .r
  mov rsi,rbp
  mov eax,r12d
  call ff_entry
  mov rsi,rdi
  call ff_node
  jc .r
  movzx eax,byte [rsi]          ; the walk has seen to this, but perhaps in the other copy
  inc eax
  cmp al,[rbp]
  jne .level
  inc ebx
  call ff_frame
  mov rbp,rdi
  mov ecx,512
  rep movsq
  lea rdi,[ff_idx]
  mov qword [rdi+rbx*8],0
  jmp .next
.up:
  test ebx,ebx
  jz .end
  dec ebx
  jmp .frame
.end:
  mov [ff_dep],rbx
  xor eax,eax                   ; clears CF
  jmp .r
.level:
  ffail 'a node at the wrong level'
.r:
  pop r12
  pop rbp
  pop rbx
  ret

; ---- files ----
ff_stat:                        ; rax = file number -> [fsno] [fssize] [fschanged] [fskind]
  mov [fsno],rax
  bswap rax
  mov byte [ff_key],1
  mov [ff_key+1],rax
  mov qword [ff_klen],9
  call ff_find
  jc .no
  cmp ecx,32
  jne .sense
  mov rax,[rsi]
  mov [fssize],rax
  mov rax,[rsi+16]
  mov [fschanged],rax
  mov eax,[rsi+24]
  mov [fskind],rax
  clc
  ret
.no:
  test eax,eax
  jnz .r
  uiset fserr,'a file has a name but no entry'
.r:
  stc
  ret
.sense:
  ffail 'a senseless entry'
  ret

ff_part:                        ; rsi = path -> rsi,rcx = its next name; rcx = 0: none. Clobbers rax
  xor ecx,ecx
.skip:
  mov al,[rsi]
  test al,al
  jz .r
  cmp al,'/'
  jne .n
  inc rsi
  jmp .skip
.n:
  inc rcx
  mov al,[rsi+rcx]
  test al,al
  jz .r
  cmp al,'/'
  jne .n
.r: ret

ff_name:                        ; rsi,rcx = a name: CF if no file can be called that. Preserves rsi rcx
  push rsi
  push rcx
  cmp rcx,255
  ja .bad
  cmp byte [rsi],'.'
  jne .l
  cmp rcx,1
  je .bad
  cmp rcx,2
  jne .l
  cmp byte [rsi+1],'.'
  je .bad
.l:
  test rcx,rcx
  jz .ok
  movzx eax,byte [rsi]
  inc rsi
  dec rcx
  cmp eax,32
  jb .bad
  cmp eax,127                   ; which is below 0xC2, too
  jb .l
  mov edx,0x80                  ; UTF-8, strictly: r8 more bytes, the first of them edx ... edi
  mov edi,0xBF
  mov r8d,1
  cmp eax,0xC2
  jb .bad
  cmp eax,0xE0
  jb .more
  mov r8d,2
  jne .notE0
  mov edx,0xA0                  ; else it had a shorter form
.notE0:
  cmp eax,0xED
  jne .notED
  mov edi,0x9F                  ; the halves of UTF-16
.notED:
  cmp eax,0xF0
  jb .more
  mov r8d,3
  jne .notF0
  mov edx,0x90
.notF0:
  cmp eax,0xF4
  ja .bad
  jne .more
  mov edi,0x8F
.more:
  sub rcx,1
  jb .bad
  movzx eax,byte [rsi]
  inc rsi
  cmp eax,edx
  jb .bad
  cmp eax,edi
  ja .bad
  mov edx,0x80
  mov edi,0xBF
  dec r8d
  jnz .more
  jmp .l
.ok:
  clc
  jmp .r
.bad:
  stc
.r:
  pop rcx
  pop rsi
  ret

fs_find:                        ; rsi = path -> [fsno] [fssize] [fschanged] [fskind]. '' is the top folder
  push rbx
  push r12
  mov rbx,rsi
  cmp qword [ff_up],0
  je .closed
.v:                             ; first all names must be possible ones
  call ff_part
  test rcx,rcx
  jz .top
  call ff_name
  jc .name
  mov [ff_last],rsi
  mov [ff_last+8],rcx
  add rsi,rcx
  jmp .v
.top:
  mov eax,1
.l:
  call ff_stat
  jc .r
  mov rsi,rbx
  call ff_part
  test rcx,rcx
  jz .ok
  lea rbx,[rsi+rcx]
  cmp qword [fskind],2
  jne .none
  mov rax,[fsno]
  bswap rax
  mov byte [ff_key],2
  mov [ff_key+1],rax
  lea rax,[rcx+9]
  mov [ff_klen],rax
  lea rdi,[ff_key+9]
  rep movsb
  call ff_find
  jnc .got
  test eax,eax
  jnz .bad
.none:
  ffail 'no such file'
  jmp .r
.got:
  cmp ecx,8
  jne .sense
  mov rax,[rsi]
  jmp .l
.closed:
  ffail 'no area is open'
  jmp .r
.name:
  ffail 'no file can have that name'
  jmp .r
.sense:
  ffail 'a senseless entry'
  jmp .r
.bad:
  stc
  jmp .r
.ok:
  clc
.r:
  pop r12
  pop rbx
  ret

fs_list:                        ; rsi = path, rdi = called per entry: rsi,rcx = name (raw, not ended by 0), [fsno] ...
  push rbx                      ; CF: damaged; it may have been called for some by then. A file lists itself
  mov rbx,rdi
  call fs_find
  jc .r
  cmp qword [fskind],2
  je .folder
  cmp qword [fsno],1
  je .top
  mov rsi,[ff_last]
  mov rcx,[ff_last+8]
  call rbx
  clc
  jmp .r
.folder:
  mov al,2
  mov rdx,[fsno]
  call ff_scan
  jc .r
.l:
  call ff_more
  jc .r
  test eax,eax
  jz .r
  cmp edx,8
  jne .sense
  mov rax,[rdi]
  add rsi,9
  sub ecx,9
  push rsi
  push rcx
  call ff_stat
  pop rcx
  pop rsi
  jc .r
  call rbx
  jmp .l
.top:
  ffail 'the top folder is damaged'
  jmp .r
.sense:
  ffail 'a senseless entry'
.r:
  pop rbx
  ret

fs_load:                        ; rsi = path, rdi = buffer, rcx = room -> rax = bytes. CF: nothing of it is in the buffer
  push rbx
  push r12
  push r13
  push r14
  mov r12,rdi
  mov r13,rcx
  xor ebx,ebx                   ; bytes so far
  call fs_find
  jc .bad
  cmp qword [fskind],1
  jne .folder
  mov r14,[fssize]
  cmp r14,r13
  ja .room
  mov al,3
  mov rdx,[fsno]
  call ff_scan
  jc .bad
.l:
  call ff_more
  jc .bad
  test eax,eax
  jz .end
  cmp ecx,17
  jne .sense
  mov rax,[rsi+9]
  bswap rax
  cmp rax,rbx
  jne .piece
  test edx,edx
  jz .sense
  lea rsi,[rdi+1]
  lea ecx,[rdx-1]
  cmp byte [rdi],0
  je .put                       ; the data itself
  cmp edx,65
  jne .sense
  cmp dword [rsi+FP_KIND],2
  jne .sense
  mov r13d,[rsi+FP_LEN]
  ffmem rdi,FF_PIECE
  call ff_fetch
  jc .bad
  ffmem rsi,FF_PIECE
  mov ecx,r13d
.put:
  mov rax,r14
  sub rax,rbx
  cmp rcx,rax                   ; never more than was promised, for which there is room
  ja .length
  lea rdi,[r12+rbx]
  add rbx,rcx
  mov eax,ecx
  shr ecx,3
  rep movsq
  mov ecx,eax
  and ecx,7
  rep movsb
  jmp .l
.end:
  cmp rbx,r14
  jne .length
  mov rax,rbx
  clc
  jmp .r
.folder:
  uiset fserr,'a folder'
  jmp .bad
.room:
  uiset fserr,'the file is too large'
  jmp .bad
.sense:
  uiset fserr,'a senseless entry'
  jmp .bad
.piece:
  uiset fserr,'a piece of the file is missing'
  jmp .bad
.length:
  uiset fserr,'the file is not as long as it should be'
.bad:
  mov rdi,r12
  mov rcx,rbx
  xor eax,eax
  rep stosb
  stc
.r:
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

; ---- is everything well? ----
; The tree in order of its keys: first the files, then the names, then the data. So the files make a table (in place
; of the cache), and the others are looked up in it.
fs_check:                       ; -> [fsbad], told through [fssay]. CF only if it cannot be done
  push rbx
  push rbp
  push r12
  push r13
  push r14
  push r15
  mov qword [fsbad],0
  cmp qword [ff_up],0
  je .closed
  call ff_forget
  call ff_count
  mov qword [ff_n],0
  mov qword [ff_dent],0
  xor ebx,ebx
  lea r13,[ff_root]
  mov qword [ff_lo],0
  mov qword [ff_lo+8],0
  mov qword [ff_hi],0
.down:                          ; r13 = pointer to a node
  mov rsi,r13
  mov eax,[rsi]
  lea rdi,[ff_blk]
  mov [rdi+rbx*8],rax
  call ff_step
  jc .why
  mov rsi,r13
  call ff_frame
  mov rbp,rdi
  call ff_copies
  jc .stop                      ; what is below cannot be seen
  mov rsi,rbp
  call ff_ncheck
  jc .why
  lea rdi,[ff_idx]
  mov qword [rdi+rbx*8],0
  cmp word [rbp+2],0
  jne .next
  test ebx,ebx
  jz .next
  call .block
  ffput ': an empty node'
  call ff_bad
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
  mov r14,rsi
  mov r15,rcx
  mov r13,rdi
  push rdx
  mov eax,ebx                   ; is it one of those that belong here?
  shl eax,4
  lea rdi,[ff_lo]
  add rdi,rax
  mov rdx,[rdi+8]
  mov rdi,[rdi]
  call ff_cmp
  jb .wrong
  mov eax,ebx
  shl eax,4
  lea rdi,[ff_hi]
  add rdi,rax
  mov rdx,[rdi+8]
  mov rdi,[rdi]
  test rdi,rdi
  jz .right
  mov rsi,r14
  mov rcx,r15
  call ff_cmp
  jb .right
.wrong:
  call .block
  ffput ': a key in the wrong node'
  call ff_bad
.right:
  pop rdx
  cmp byte [rbp],0
  jne .inner
  mov rsi,r14
  mov rcx,r15
  mov rdi,r13
  call ff_ckleaf
  jnc .next
  jmp .many
.inner:
  mov eax,ebx
  shl eax,4
  lea rsi,[ff_lo]
  add rsi,rax
  mov [rsi+16],r14              ; below it: from its key to the next one's
  mov [rsi+24],r15
  lea rsi,[ff_hi]
  add rsi,rax
  mov rdi,[rsi]
  mov rdx,[rsi+8]
  lea eax,[r12+1]
  movzx ecx,word [rbp+2]
  cmp eax,ecx
  jae .last
  push rsi
  mov rsi,rbp
  call ff_entry
  mov rdi,rsi
  mov rdx,rcx
  pop rsi
.last:
  mov [rsi+16],rdi
  mov [rsi+24],rdx
  cmp dword [r13+FP_KIND],1     ; not left to the walk: it may have seen the other copy
  jne .why
  cmp dword [r13+FP_LEN],4096
  jne .why
  cmp ebx,FF_LEVELS-1
  jae .why
  inc ebx
  jmp .down
.up:
  test ebx,ebx
  jz .files
  dec ebx
  call ff_frame
  mov rbp,rdi
  jmp .next
.why:
  call .block
  ffput ': a senseless node'
  call ff_bad
.stop:
  clc
  jmp .r
.files:
  call ff_dataend
  call ff_ckfiles
  jmp .stop
.many:
  ffail 'more files than this version can check'
  jmp .r
.closed:
  ffail 'no area is open'
.r:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  ret
.block:                         ; begin a message with the node's block
  ffput 'block '
  lea rdi,[ff_blk]
  mov rax,[rdi+rbx*8]
  jmp ff_putn

ff_forget:                      ; the cache is empty
  ffmem rdi,FF_TAGS
  mov ecx,FF_SLOTS*8
  xor eax,eax
  rep stosq
  ret

ff_copies:                      ; rsi = pointer (length up to 65536), rdi = room for a node, or 0 for data: every copy is
  push rbx                      ; read and checked, the first good one is kept, as in ff_fetch. CF if none is good
  push r12
  push r13
  push r14
  push r15
  mov r14,rdi
  lea rdi,[ff_fp]
  mov ecx,8
  rep movsq
  mov ebx,[ff_fp+FP_LEN]
  dec ebx
  shr ebx,12
  inc ebx
  ffmem r12,FF_PIECE
  xor r13d,r13d
  xor r15d,r15d                 ; good ones
.l:
  lea rsi,[ff_fp]
  mov eax,[rsi+r13*4]
  test eax,eax
  jz .next
  call ff_unseal
  jc .bad
  inc r15d
  test r14,r14
  jz .next
  mov rsi,r12
  mov rdi,r14
  mov ecx,512
  cmp r15d,1
  jne .both
  rep movsq
  jmp .next
.both:
  repe cmpsq
  je .next
  ffput 'block '                ; one tag for two contents: made so by somebody with the keys
  mov eax,[ff_fp+FP_COPY]
  call ff_putn
  ffput ': not the same as its other copy'
  call ff_bad
  jmp .next
.bad:
  ffput 'block '
  lea rsi,[ff_fp]
  mov eax,[rsi+r13*4]
  call ff_putn
  ffput ' is damaged'
  cmp dword [ff_fp+FP_COPY],0
  je .say
  ffput '; there is another copy'
.say:
  call ff_bad
.next:
  inc r13d
  cmp r13d,2
  jb .l
  test r15d,r15d
  jnz .ok                       ; clears CF
  test r14,r14
  jz .none
  ffput 'block '                ; the reference says this too, and stops there
  mov eax,[ff_fp]
  call ff_putn
  ffput ': no copy of this node is good'
  call ff_bad
.none:
  stc
.ok:
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbx
  ret

ff_ckleaf:                      ; rsi,rcx = key, rdi,rdx = value of a leaf. CF: no room for more files
  push rbx
  push r12
  push r13
  mov rbx,rsi
  mov r12,rdi
  mov r13,rdx
  mov al,[rsi]
  cmp al,1
  je .file
  cmp al,2
  je .name
  cmp al,3
  je .data
  ffput 'a key of an unknown kind'
  jmp .bad
.sense:
  ffput 'a senseless entry'
.bad:
  call ff_bad
.ok:
  clc
.r:
  pop r13
  pop r12
  pop rbx
  ret

.file:
  cmp ecx,9
  jne .sense
  cmp edx,32
  jne .sense
  mov rax,[rbx+1]
  bswap rax
  mov rcx,[ff_n]
  cmp rcx,FF_FILES
  jae .many
  call ff_ent
  test rcx,rcx
  jz .new
  cmp rax,[rdi-FF_ENT]          ; the table stays in order. (If not: a key in the wrong node, told already)
  jbe .ok
.new:
  inc rcx
  mov [ff_n],rcx
  mov [rdi],rax
  mov rax,[r12]
  mov [rdi+8],rax
  mov dword [rdi+16],-1
  mov dword [rdi+20],0
  cmp dword [r12+24],2
  jne .ok
  mov byte [rdi+21],1
  jmp .ok
.many:
  stc
  jmp .r

.name:
  cmp ecx,9
  jb .sense
  cmp edx,8
  jne .sense
  mov rax,[r12]
  call ff_lookup
  mov r13,rdi
  jnc .named
  ffput 'a name for nothing: file '
  mov rax,[r12]
  call ff_putn
  call ff_bad
  xor r13d,r13d
.named:
  mov rax,[rbx+1]               ; its folder
  bswap rax
  call ff_lookup
  jc .nofolder
  test r13,r13
  jz .f
  cmp byte [r13+20],0
  jne .again
  mov [r13+16],eax
.again:
  cmp byte [r13+20],2           ; more than one is as bad as three
  jae .f
  inc byte [r13+20]
.f:
  cmp byte [rdi+21],1
  je .ok
  jmp .infile
.nofolder:
  test r13,r13
  jz .infile
  cmp byte [r13+20],2
  jae .infile
  inc byte [r13+20]
.infile:
  ffput 'file '
  mov rax,[r12]
  call ff_putn
  ffput ' is in something that is no folder'
  jmp .bad

.data:
  cmp ecx,17
  jne .sense
  test edx,edx
  jz .sense
  lea r13d,[rdx-1]              ; its length
  cmp byte [r12],0
  je .len
  cmp edx,65
  jne .sense
  cmp byte [r12],1              ; anything else passes for a pointer in fs_load, but the walk did not look at it
  je .ptr
  ffput 'a senseless entry'
  call ff_bad
.ptr:
  lea rsi,[r12+1]
  mov r13d,[rsi+FP_LEN]
  lea eax,[r13-1]
  cmp eax,65536
  jae .len                      ; too long, or nothing: told below
  xor edi,edi
  call ff_copies
.len:
  mov rax,[rbx+1]
  bswap rax
  cmp qword [ff_dent],0
  je .start
  cmp rax,[ff_dno]
  je .go
.start:                         ; the first piece of a file
  push rax
  call ff_dataend
  pop rax
  mov [ff_dno],rax
  mov qword [ff_dat],0
  call ff_lookup
  mov [ff_dent],rdi
  jnc .go
  mov qword [ff_dent],1         ; nobody's
  ffput 'data of file '
  mov rax,[ff_dno]
  call ff_putn
  ffput ', which does not exist'
  jmp .bad
.go:
  cmp qword [ff_dent],1
  je .ok
  mov rax,[rbx+9]
  bswap rax
  mov rcx,[ff_dat]
  lea rdx,[rax+r13]
  mov [ff_dat],rdx
  cmp rax,rcx
  jne .piece
  cmp r13d,65536
  ja .piece
  cmp byte [r12],0
  je .ok
  test r13d,r13d
  jnz .ok
.piece:
  ffput 'file '
  mov rax,[ff_dno]
  call ff_putn
  ffput ': a piece is missing'
  jmp .bad

ff_dataend:                     ; the last piece of a file was seen: is it as long as it should be?
  mov rdi,[ff_dent]
  mov qword [ff_dent],0
  cmp rdi,1
  jbe .r
  mov byte [rdi+23],1
  mov rax,[ff_dat]
  cmp rax,[rdi+8]
  jne ff_badlen
.r: ret
ff_badlen:                      ; rdi = file in the table, rax = the bytes it has
  push rdi
  push rax
  ffput 'file '
  mov rdi,[rsp+8]
  mov rax,[rdi]
  call ff_putn
  ffput ': '
  pop rax
  call ff_putn
  ffput ' bytes, not '
  pop rdi
  mov rax,[rdi+8]
  call ff_putn
  jmp ff_bad

ff_ent:                         ; rdi = entry rcx of the table. Preserves the others
  lea rdi,[rcx+rcx*2]
  shl rdi,3
  add rdi,[FSMEM]
  add rdi,FF_CACHE
  ret

ff_lookup:                      ; rax = file number -> rdi = its entry, eax = which. CF: none. Clobbers rcx rdx r8
  xor r8d,r8d
  mov rdx,[ff_n]
.l:
  cmp r8,rdx
  jae .no
  lea rcx,[r8+rdx]
  shr rcx,1
  call ff_ent
  cmp rax,[rdi]
  je .yes
  jb .low
  lea r8,[rcx+1]
  jmp .l
.low:
  mov rdx,rcx
  jmp .l
.yes:
  mov eax,ecx
  clc
  ret
.no:
  xor edi,edi
  stc
  ret

ff_ckfiles:                     ; what the table says when all was seen
  push rbx
  push r12
  xor r12d,r12d
.l:
  cmp r12,[ff_n]
  jae .r
  mov rcx,r12
  call ff_ent
  mov rbx,rdi
  cmp byte [rbx+23],0           ; no data at all
  jne .names
  cmp qword [rbx+8],0
  je .names
  xor eax,eax
  call ff_badlen
.names:
  xor eax,eax
  cmp qword [rbx],1
  setnz al
  cmp al,[rbx+20]
  je .number
  call .file
  cmp byte [rbx+20],0
  je .noname
  cmp qword [rbx],1
  je .topname
  ffput ' has more than one name'
  jmp .n2
.topname:
  ffput ' is the top folder and has a name'
  jmp .n2
.noname:
  ffput ' has no name'
.n2:
  call ff_bad
.number:
  mov rax,[rbx]
  cmp rax,[ff_next]
  jb .top
  call .file
  ffput ': a number not given out yet'
  call ff_bad
.top:                           ; from folder to folder to the top. State: 1 leads there, 2 does not, 3 on the way
  mov rcx,r12
  mov edx,1
.up:
  call ff_ent
  cmp qword [rdi],1
  je .known
  movzx eax,byte [rdi+22]
  test eax,eax
  jz .fresh
  mov edx,eax
  cmp eax,3                     ; in a circle
  jne .known
.lost:
  mov edx,2
  jmp .known
.fresh:
  mov byte [rdi+22],3
  mov ecx,[rdi+16]
  cmp ecx,-1
  jne .up
  jmp .lost
.known:                         ; the same way once more, to keep the answer
  mov rcx,r12
.keep:
  call ff_ent
  cmp byte [rdi+22],3
  jne .kept
  mov [rdi+22],dl
  mov ecx,[rdi+16]
  cmp ecx,-1
  jne .keep
.kept:
  cmp edx,1
  je .next
  call .file
  ffput ' is not under the top folder'
  call ff_bad
.next:
  inc r12
  jmp .l
.r:
  pop r12
  pop rbx
  ret
.file:
  ffput 'file '
  mov rax,[rbx]
  jmp ff_putn

; ---- messages: put together in ff_msg, then told ----
ff_puts:                        ; rsi = asciz
  mov rdi,[ff_mp]
  test rdi,rdi
  jnz .l
  lea rdi,[ff_msg]
.l:
  lodsb
  mov [rdi],al
  test al,al
  jz .e
  lea rdx,[ff_msg+255]          ; what is too long is cut off
  cmp rdi,rdx
  jae .cut
  inc rdi
  jmp .l
.cut:
  mov byte [rdi],0
.e:
  mov [ff_mp],rdi
  ret
ff_putn:                        ; rax in decimal
  sub rsp,32
  lea rsi,[rsp+31]
  mov byte [rsi],0
  mov ecx,10
.d:
  xor edx,edx
  div rcx
  add edx,'0'
  dec rsi
  mov [rsi],dl
  test rax,rax
  jnz .d
  call ff_puts
  add rsp,32
  ret
ff_note:
  inc qword [fsnotes]
  jmp ff_tell
ff_bad:
  inc qword [fsbad]
ff_tell:
  mov qword [ff_mp],0
  mov rax,[fssay]
  test rax,rax
  jz .r
  lea rsi,[ff_msg]
  call rax
.r: ret

ff_magic: db 'FUMEFS',0,1
ff_spki: db 0x30,0x13,0x06,0x07,0x2A,0x86,0x48,0xCE,0x3D,0x02,0x01,0x06,0x08,0x2A,0x86,0x48,0xCE,0x3D,0x03,0x01,0x07
  db 0x03,0x42,0x00,0x04
ff_deep: db 'the tree has more levels than this version can read',0
