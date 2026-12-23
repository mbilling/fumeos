// ---- AArch64: run a program with faults, a deadline and Ctrl+Q caught ----
// Called from translated code (return address on the x28 stack). Programs get AAPCS:
// x0 ImageHandle, x1 SystemTable, x2 output buffer, x3 its size, x4 service table.
// Faults: through the firmware's EFI_CPU_ARCH_PROTOCOL where there is one (EDK2), else through a
// vector table of our own (U-Boot, which takes no interrupts). The deadline and Ctrl+Q: a timer
// event, whose callback leaves the program from wherever the firmware's interrupt found it.

.macro fbs off                  // call boot service at \off; x0-x7 set
  adrp x16, f_BS
  ldr x16, [x16, :lo12:f_BS]
  ldr x16, [x16, #\off]
  blr x16
.endm
.macro gaddr r, sym
  adrp \r, \sym
  add \r, \r, :lo12:\sym
.endm

f_xinit_arm:                    // once: find the CPU protocol, make the timer event
  stp x29, x30, [sp, #-16]!
  gaddr x0, f_cpu_guid
  mov x1, #0
  gaddr x2, f_cpup
  fbs 320                       // LocateProtocol
  cbz x0, 1f
  gaddr x2, f_cpup
  str xzr, [x2]
1:
  mrs x0, CurrentEL
  lsr x0, x0, #2
  gaddr x1, f_curel
  str x0, [x1]
  movz x0, #0x8000, lsl #16     // EVT_TIMER | EVT_NOTIFY_SIGNAL
  movk x0, #0x0200
  mov x1, #8                    // TPL_CALLBACK
  gaddr x2, f_xtick
  mov x3, #0
  gaddr x4, f_xtimer
  fbs 80                        // CreateEvent
  ldp x29, x30, [sp], #16
  ret

f_xrun_arm:                      // xrun is in fscmd.inc
  gaddr x0, f_outbuf            // a clean output buffer
  mov x1, #65536
1: str xzr, [x0], #8
  subs x1, x1, #8
  b.ne 1b
  gaddr x0, f_xhow
  str xzr, [x0]
  gaddr x0, f_xkill
  str xzr, [x0]
  gaddr x0, f_xinit_done        // first run: set up what we need
  ldr x1, [x0]
  cbnz x1, 1f
  mov x1, #1
  str x1, [x0]
  bl f_xinit_arm
1:
  gaddr x0, f_xsave             // everything needed to come back, from anywhere
  stp x19, x20, [x0, #0]
  stp x21, x22, [x0, #16]
  stp x23, x24, [x0, #32]
  stp x25, x26, [x0, #48]
  stp x27, x28, [x0, #64]
  stp x29, x30, [x0, #80]
  mrs x2, daif
  msr daifset, #0xf
  mov x1, sp
  mrs x3, spsel
  stp x1, x3, [x0, #96]
  msr spsel, #0
  mov x4, sp
  msr spsel, #1
  mov x5, sp
  msr spsel, x3
  stp x4, x5, [x0, #112]
  str x2, [x0, #128]
  msr daif, x2

  gaddr x0, f_secs              // watchdog backstop
  ldr x0, [x0]
  cbz x0, 1f
  add x0, x0, #30
  mov x1, #0x10000
  mov x2, #0
  mov x3, #0
  fbs 256
1:
  gaddr x0, f_xbase             // the new code must be seen by instruction fetch
  ldr x0, [x0]
  gaddr x1, f_xsize
  ldr x1, [x1]
  add x1, x1, x0
  mrs x3, ctr_el0
  ubfx x4, x3, #16, #4
  mov x5, #4
  lsl x5, x5, x4
  sub x6, x5, #1
  bic x2, x0, x6
2: dc cvau, x2
  add x2, x2, x5
  cmp x2, x1
  b.lo 2b
  dsb ish
  and x4, x3, #15
  mov x5, #4
  lsl x5, x5, x4
  sub x6, x5, #1
  bic x2, x0, x6
3: ic ivau, x2
  add x2, x2, x5
  cmp x2, x1
  b.lo 3b
  dsb ish
  isb

  gaddr x0, f_cpup              // catch faults
  ldr x0, [x0]
  cbz x0, 4f
  mov x1, #0                    // synchronous exceptions
  gaddr x2, f_xsync_fw
  ldr x16, [x0, #40]
  blr x16
  b 5f
4:
  gaddr x0, f_curel
  ldr x0, [x0]
  gaddr x2, f_ovbar
  cmp x0, #2
  b.eq 6f
  mrs x1, vbar_el1
  str x1, [x2]
  gaddr x1, f_vec1
  msr vbar_el1, x1
  b 7f
6:
  mrs x1, vbar_el2
  str x1, [x2]
  gaddr x1, f_vec2
  msr vbar_el2, x1
7: isb
5:
  mrs x0, cntvct_el0            // deadline: never for an app
  gaddr x1, f_secs
  ldr x1, [x1]
  mov x2, #-1
  cbz x1, 8f
  gaddr x3, f_tschz
  ldr x3, [x3]
  madd x2, x1, x3, x0
8:
  gaddr x0, f_xdeadline
  str x2, [x0]
  gaddr x0, f_xtimer            // every 10 ms: deadline? Ctrl+Q?
  ldr x0, [x0]
  mov x1, #1
  movz x2, #0x86A0
  movk x2, #1, lsl #16          // 100000 x 100 ns
  fbs 88
  gaddr x0, f_xactive
  mov x1, #1
  str x1, [x0]

  gaddr x16, f_xbase
  ldr x16, [x16]
  gaddr x0, f_IMG
  ldr x0, [x0]
  gaddr x1, f_ST
  ldr x1, [x1]
  gaddr x2, f_outbuf
  mov x3, #65536
  gaddr x4, f_svct
  blr x16
f_xreturn:
  gaddr x1, f_xregs
  str x0, [x1]
f_xabort:                       // every way out of a program leads here, any stack, any mode
  msr daifset, #0xf
  gaddr x0, f_xactive
  str xzr, [x0]
  gaddr x0, f_xsave
  ldp x1, x3, [x0, #96]
  ldp x4, x5, [x0, #112]
  msr spsel, #0
  mov sp, x4
  msr spsel, #1
  mov sp, x5
  msr spsel, x3
  mov sp, x1
  ldp x19, x20, [x0, #0]
  ldp x21, x22, [x0, #16]
  ldp x23, x24, [x0, #32]
  ldp x25, x26, [x0, #48]
  ldp x27, x28, [x0, #64]
  ldp x29, x30, [x0, #80]
  ldr x2, [x0, #128]
  msr fpcr, xzr
  isb
  msr daif, x2
  gaddr x0, f_xtimer            // unhook
  ldr x0, [x0]
  mov x1, #0
  mov x2, #0
  fbs 88
  gaddr x0, f_cpup
  ldr x0, [x0]
  cbz x0, 1f
  mov x1, #0
  mov x2, #0
  ldr x16, [x0, #40]
  blr x16
  b 2f
1:
  gaddr x0, f_curel
  ldr x0, [x0]
  gaddr x1, f_ovbar
  ldr x1, [x1]
  cmp x0, #2
  b.eq 3f
  msr vbar_el1, x1
  b 4f
3: msr vbar_el2, x1
4: isb
2:
  mov x0, #31                   // whatever TPL it died at: back to the application level
  fbs 24
  mov x0, #4
  fbs 32
  msr daifclr, #3
  mov x0, #0
  mov x1, #0
  mov x2, #0
  mov x3, #0
  fbs 256                       // watchdog off
  ldr x16, [x28], #8            // return to translated code
  br x16

// the timer: AAPCS, (Event, Context)
f_xtick:
  gaddr x0, f_xactive
  ldr x1, [x0]
  cbz x1, 9f
  gaddr x2, f_xkill
  ldrb w3, [x2]
  mov x4, #3
  cbnz w3, 1f
  mrs x2, cntvct_el0
  gaddr x3, f_xdeadline
  ldr x3, [x3]
  cmp x2, x3
  b.lo 9f
  mov x4, #2
1:
  gaddr x0, f_xhow
  str x4, [x0]
  gaddr x0, f_xrip
  str xzr, [x0]
  b f_xabort
9: ret

// a fault, as EDK2 reports it: (Type, EFI_SYSTEM_CONTEXT_AARCH64 *)
// x0-x30 at 0, sp 248, v0-v31 256, elr 768, spsr 776, fpsr 784, esr 792, far 800
f_xsync_fw:
  stp x29, x30, [sp, #-16]!
  gaddr x2, f_xregs
  mov x3, #0
1: ldr x4, [x1, x3, lsl #3]
  str x4, [x2, x3, lsl #3]
  add x3, x3, #1
  cmp x3, #32
  b.lo 1b
  ldr x4, [x1, #768]
  ldr x5, [x1, #792]
  ldr x6, [x1, #800]
  bl f_xfault_note
  gaddr x2, f_xabort            // carry on in xabort instead, interrupts off, same stack mode
  str x2, [x1, #768]
  ldr x2, [x1, #776]
  and x2, x2, #0xF
  orr x2, x2, #0x3C0
  str x2, [x1, #776]
  ldp x29, x30, [sp], #16
  ret

f_xfault_note:                  // x0 type, x4 pc, x5 esr, x6 far
  gaddr x7, f_xrip
  str x4, [x7]
  gaddr x7, f_xerr
  str x5, [x7]
  gaddr x7, f_xcr2
  str x6, [x7]
  gaddr x7, f_xvec
  str x0, [x7]
  gaddr x7, f_xhow
  mov x8, #1
  str x8, [x7]
  ret

// our own vector table, where the firmware has no exception API
.macro vecs el
  .balign 2048
f_vec\el:
  .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
  .balign 128
  sub sp, sp, #272
  stp x0, x1, [sp]
  mov x0, #\n
  b 1f
  .endr
1:
  stp x2, x3, [sp, #16]
  stp x4, x5, [sp, #32]
  stp x6, x7, [sp, #48]
  stp x8, x9, [sp, #64]
  stp x10, x11, [sp, #80]
  stp x12, x13, [sp, #96]
  stp x14, x15, [sp, #112]
  stp x16, x17, [sp, #128]
  stp x18, x19, [sp, #144]
  stp x20, x21, [sp, #160]
  stp x22, x23, [sp, #176]
  stp x24, x25, [sp, #192]
  stp x26, x27, [sp, #208]
  stp x28, x29, [sp, #224]
  add x1, sp, #272
  stp x30, x1, [sp, #240]
  gaddr x2, f_xregs
  mov x3, #0
2: ldr x4, [sp, x3, lsl #3]
  str x4, [x2, x3, lsl #3]
  add x3, x3, #1
  cmp x3, #32
  b.lo 2b
  mrs x4, elr_el\el
  mrs x5, esr_el\el
  mrs x6, far_el\el
  bl f_xfault_note
  gaddr x2, f_xabort
  msr elr_el\el, x2
  mrs x2, spsr_el\el
  and x2, x2, #0xF
  orr x2, x2, #0x3C0
  msr spsr_el\el, x2
  add sp, sp, #272
  eret
.endm
  vecs 1
  vecs 2
  .balign 8
f_cpu_guid: .4byte 0x26baccb1
  .2byte 0x6f42, 0x11d4
  .byte 0xbc, 0xe7, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81
  .balign 4
