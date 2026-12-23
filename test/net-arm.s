// the network services on ARM: returns the number of the step that failed, or 0x600d
  stp x29,x30,[sp,#-48]!
  stp x19,x20,[sp,#16]
  str x21,[sp,#32]
  mov x19,x4
  mov x20,x2
  mov x21,#1
  adr x0,addr
  ldr x16,[x19,#0x60]
  blr x16
  ldr w1,=0x0202000A
  cmp w0,w1
  b.ne 9f
  add x21,x21,#1
  mov x1,#2000
  ldr x16,[x19,#0x68]
  blr x16
  tbnz x0,#63,9f
  add x21,x21,#1
  adr x0,addr
  mov x1,#8088
  mov x2,#0
  ldr x16,[x19,#0x70]
  blr x16
  cbnz x0,9f
  add x21,x21,#1
  adr x0,req
  mov x1,#(reqe-req)
  ldr x16,[x19,#0x78]
  blr x16
  cbnz x0,9f
  add x21,x21,#1
1:
  mov x0,x20
  mov x1,#1000
  mov x2,#5000
  ldr x16,[x19,#0x80]
  blr x16
  add x20,x20,x0
  cmp x0,#0
  b.gt 1b
  cbnz x0,9f
  add x21,x21,#1
  ldr x16,[x19,#0x88]
  blr x16
  adr x0,url
  mov x1,x20
  mov x2,#1000
  ldr x16,[x19,#0x90]
  blr x16
  cmp x0,#0
  b.le 9f
  add x20,x20,x0
  add x21,x21,#1
  mov x0,x20
  mov x1,#500
  ldr x16,[x19,#0x58]
  blr x16
  cmp x0,#0
  b.le 9f
  mov x21,#0x600d
9:
  mov x0,x21
  ldr x21,[sp,#32]
  ldp x19,x20,[sp,#16]
  ldp x29,x30,[sp],#48
  ret
  .ltorg
addr: .asciz "10.0.2.2"
url: .asciz "https://a.wild.test:8443/page?x=1"
req: .ascii "GET /hello HTTP/1.0\r\n\r\n"
reqe:
