; ---- journal: what it takes to carry on after the whole machine goes down ----
; Written before a reply's tools run, deleted when they have all finished. Finding it at boot
; means they never did.
%ifdef ARM
p_jrn:  db '\fumeos.jra',0
p_jprt: db '\fumeos.pra',0
%else
p_jrn:  db '\fumeos.jrn',0
p_jprt: db '\fumeos.prt',0
%endif

jrn_save:                       ; the conversation, ending in crash reports for the tools in ABUF
  push rbx
  mov rax,[rend]
  mov [wp],rax
  cmp qword [oai],0
  jne .first
  emit ',{"role":"user","content":['
.first:
  mov rbx,[ABUF]
  inc rbx
.item:
  mov rsi,rbx
  key 'type'
  jc .next
  isstr 'function_call'
  je .ocall
  isstr 'tool_use'
  jne .next
  call wcomma
  emit '{"type":"tool_result","is_error":true,"content":"'
  call .crash
  emit '","tool_use_id":'
  mov rsi,rbx
  key 'id'
  jmp .id
.ocall:
  call wcomma
  emit '{"type":"function_call_output","output":"'
  call .crash
  emit '","call_id":'
  mov rsi,rbx
  key 'call_id'
.id:
  call wraw
  emit '}'
.next:
  mov rsi,rbx
  call jskip
  call jws
  cmp al,','
  jne .end
  lea rbx,[rsi+1]
  jmp .item
.crash:
  emit 'CRASH: the whole machine went down while the tools of this reply ran, and has been restarted. Parts stored in earlier replies are still there; programs loaded earlier are gone from memory. Work out what went wrong and fix it before running it again.'
  ret
.end:
  cmp qword [oai],0
  jne .parts
  emit ']}'
.parts:
  mov rdi,[RESP]                ; parts: count, bytes, old address, table, text
  mov eax,[nparts]
  mov [rdi],rax
  mov rcx,[ppos]
  mov rax,[PBUF]
  mov [rdi+16],rax
  sub rcx,rax
  mov [rdi+8],rcx
  cmp rcx,RESP_SIZE-PRT_HEAD
  ja .hist                      ; too much to keep; the conversation still has it
  push rcx
  push rax
  add rdi,24
  lea rsi,[parts]
  mov ecx,MAXPART*PT_SIZE
  rep movsb
  pop rsi
  mov rcx,[rsp]
  rep movsb
  pop rcx
  add rcx,PRT_HEAD
  lea rsi,[p_jprt]
  mov rdi,[RESP]
  call fwrite
.hist:
  lea rsi,[p_jrn]
  mov rdi,[hbase]
  mov rcx,[wp]
  sub rcx,rdi
  call fwrite
  pop rbx
  ret

jrn_clear:
  lea rsi,[p_jrn]
  call fdelete
  lea rsi,[p_jprt]
  jmp fdelete

jrn_resume:                     ; at boot: CF if there is nothing to carry on with
  lea rsi,[p_jrn]
  mov rdi,[hbase]
  mov ecx,REQ_SIZE*3/4
  call fread
  jc .r
  test rax,rax
  jz .drop
  push rax
  print `\nfumeos went down while a program was running. Pick up where it left off? (y/n) `
  lea rdi,[inbuf]
  mov ecx,16
  xor edx,edx
  call readline
  pop rcx
  mov al,[inbuf]
  or al,0x20
  cmp al,'y'
  jne .drop
  mov rax,[hbase]
  mov [turn],rax                ; if the API will not have it, start afresh
  add rax,rcx
  mov [rend],rax
  lea rsi,[p_jprt]
  mov rdi,[RESP]
  mov ecx,RESP_SIZE-8
  call fread
  jc .ok
  mov rsi,[RESP]
  mov rcx,[rsi+8]
  lea rdx,[rcx+PRT_HEAD]
  cmp rax,rdx
  jne .ok
  mov eax,[rsi]
  cmp eax,MAXPART
  ja .ok
  mov [nparts],eax
  mov rdx,[PBUF]
  lea rax,[rdx+rcx]
  mov [ppos],rax
  sub rdx,[rsi+16]
  push rcx
  add rsi,24
  lea rdi,[parts]
  mov ecx,MAXPART*PT_SIZE
  rep movsb
  pop rcx
  mov rdi,[PBUF]
  rep movsb
  lea rax,[parts]
  mov ecx,[nparts]
.rel:
  test ecx,ecx
  jz .ok
  add [rax+PT_PTR],rdx
  add rax,PT_SIZE
  dec ecx
  jmp .rel
.ok:
  call jrn_clear
  clc
.r: ret
.drop:
  call jrn_clear
  stc
  ret
