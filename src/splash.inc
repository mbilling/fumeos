; ---- the opening picture: FumeOS as solid letters, ray-marched ----
; The letters are strokes: straight ones and arcs. The distance to the nearest stroke is worked out once
; for a grid of points; from it the distance to the letters, thick and with rounded edges, is a few sums
; (sp_map), and a ray walks towards them by that distance until it meets one. The floor mirrors them;
; glow and smoke come from the same grid. Scalar SSE; any core can do any row, given its own copy of [spv].
%ifndef ARM
SPG_W   equ 512                 ; the grid
SPG_H   equ 176
SPG_B   equ SPG_W*SPG_H*4
; variables, in [spv]
SV_RO   equ 0                   ; the camera: place, forward, right, up
SV_FW   equ 16
SV_RT   equ 32
SV_UP   equ 48
SV_ROW  equ 64                  ; this row's direction
SV_T    equ 80
SV_GLOW equ 84
SV_SWEEP equ 88
SV_T21  equ 92
SV_T13  equ 96
SV_GLA  equ 100
SV_GLB  equ 104
SV_GLC  equ 108
SV_AMP  equ 112
SV_FADE equ 116
SV_W    equ 120
SV_H    equ 124
SV_HW   equ 128
SV_V2   equ 132
SV_IW2  equ 136
SV_LIM  equ 140
SV_PX   equ 144
SV_PZ   equ 148
SV_D    equ 160
SV_GRID equ 176                 ; pointers and whole numbers from here
SV_WI   equ 184
SV_HI   equ 188
SV_FMT  equ 192
SV_LOW  equ 200
SV_TMP  equ 208
SV_HZ   equ 216
SV_T0   equ 224
SV_DIV  equ 232
SV_BASE equ 240
SV_PG   equ 248
SV_LW   equ 256
SV_LH   equ 260
SV_DIM  equ 264
SV_RBUF equ 272                 ; one row of the screen
SV_BACK equ 280                 ; the picture being worked on
SV_RY   equ 288                 ; its next row, -1 for none
SV_BDIV equ 292                 ; screen pixels to one ray across, in quarters
SV_SPENT equ 296
SV_PAN  equ 304
SV_FINE equ 308                 ; how small the squares may get, in pixels: 1, 2, 4 or 8
SV_PIX  equ 312                 ; eight rows of the screen
SV_CORN equ 320                 ; every eighth point of every eighth row
SV_CW   equ 328                 ; how many in a row
SV_MW   equ 332                 ; points in a row of [SV_TMP], pixels in one of [SV_PIX]
SV_SIZE equ 352

%macro fc 2                     ; name, value
%1: dd %2
%endmacro
align 16
sp_l1:   dd -0.42222,0.70370,-0.65679,0.0    ; towards the light
sp_hua:  dd 1.0,0.13,0.035,0.0               ; glow: red on the left,
sp_hub:  dd -0.55,0.40,0.80,0.0              ; to blue-white on the right
sp_bgc:  dd 0.0084,0.009,0.018,0.0
sp_matf: dd 0.95,0.05,0.02,0.0, 1.0,0.55,0.30,0.0
sp_mato: dd 0.80,0.84,0.95,0.0, 0.90,0.95,1.0,0.0
sp_one4: dd 1.0,1.0,1.0,1.0
sp_q4:   dd 0.25,0.25,0.25,0.25
sp_255:  dd 255.0,255.0,255.0,255.0
sp_abs:  dd 0x7FFFFFFF,0,0,0
fc f_gx0,  -0.40
fc f_inv,  88.0
fc f_gwl,  510.99
fc f_ghl,  174.99
fc f_igr,  0.0113636364
fc f_big,  1.0e9
fc f_rb,   0.040                ; stroke radius less the rounding
fc f_hb,   0.085                ; half the depth less the rounding
fc f_b,    0.045
fc f_h,    0.13
fc f_r,    0.085
fc f_i2p,  0.15915494
fc f_8,    8.0
fc f_16,   16.0
fc f_half, 0.5
fc f_xr,   5.35
fc f_yt,   1.5
fc f_p03,  0.03
fc f_p015, 0.015
fc f_p022, 0.022
fc f_p05,  0.05
fc f_p15,  0.15
fc f_p3,   0.3
fc f_1p4,  1.4
fc f_mp39, -0.39
fc f_5,    5.0
fc f_2p3,  2.3
fc f_7,    7.0
fc f_3,    3.0
fc f_p6,   0.6
fc f_5p5,  5.5
fc f_xb,   3.42
fc f_xbm,  2.87                 ; f_xb - 0.55
fc f_i11,  0.90909091
fc f_hit,  0.0015
fc f_eps,  0.006
fc f_p35,  0.35
fc f_60,   60.0
fc f_p10,  0.10
fc f_p75,  0.75
fc f_p9,   0.9
fc f_p45,  0.45
fc f_p01,  0.01
fc f_p25,  0.25
fc f_p55,  0.55
fc f_mr,   -0.085
fc f_mp3,  -0.3
fc f_5p2,  5.2
fc f_6,    6.0
fc f_i16,  0.0625
fc f_2p2i, 0.45454545
fc f_1p15, 1.15
fc f_p16,  0.16
fc f_2p2,  2.2
fc f_hpi,  1.5707963
fc f_3p3,  3.3
fc f_cx,   2.52
fc f_cy,   0.87                 ; 0.52 + 0.35
fc f_aim,  0.42                 ; 0.52 - 0.10
fc f_1p8,  1.8
fc f_2p1,  2.1
fc f_1p3,  1.3
fc f_2p6,  2.6
fc f_m1p5, -1.5
fc f_13,   13.0
fc f_i256, 0.00390625
fc f_i13,  0.076923077
align 4
sp_strokes:                     ; 0: from x y to x y; 1: centre, radius, middle direction, cosine and sine of half its angle
%macro sl 4
  dd 0,%1,%2,%3,%4,0,0,0
%endmacro
%macro sa 7
  dd 1,%1,%2,%3,%4,%5,%6,%7
%endmacro
  sl 0.0,0.0,0.0,1.0            ; F
  sl 0.0,1.0,0.50,1.0
  sl 0.0,0.53,0.40,0.53
  sl 0.74,0.66,0.74,0.23        ; u
  sa 0.97,0.23,0.23,0.0,-1.0,0.0,1.0
  sl 1.20,0.66,1.20,0.0
  sl 1.50,0.0,1.50,0.66         ; m
  sa 1.69,0.47,0.19,0.0,1.0,0.0,1.0
  sl 1.88,0.47,1.88,0.0
  sa 2.07,0.47,0.19,0.0,1.0,0.0,1.0
  sl 2.26,0.47,2.26,0.0
  sl 2.55,0.33,3.15,0.33        ; e
  sa 2.85,0.33,0.30,-0.92388,0.38268,-0.92388,0.38268
  sl 3.68,0.31,3.68,0.69        ; O
  sl 4.26,0.31,4.26,0.69
  sa 3.97,0.69,0.29,0.0,1.0,0.0,1.0
  sa 3.97,0.31,0.29,0.0,-1.0,0.0,1.0
  sa 4.80,0.75,0.25,-0.86603,0.5,-0.5,0.86603     ; S
  sa 4.80,0.25,0.25,0.86603,-0.5,-0.5,0.86603
sp_strend:

; Constants kept throughout: xmm13 = 1, xmm14 = 0, xmm15 = the mask for a number without its sign.
; r15 = [spv] or a copy, rbx = the grid
sp_consts:
  movss xmm13,[sp_one4]
  xorps xmm14,xmm14
  movups xmm15,[sp_abs]
  mov rbx,[r15+SV_GRID]
  ret

sp_field:                       ; fill the grid
  lea r15,[spv]
  call sp_consts
  mov rdi,rbx
  xor r9d,r9d
.y:
  xor r8d,r8d
.x:
  cvtsi2ss xmm8,r8d
  mulss xmm8,[f_igr]
  addss xmm8,[f_gx0]            ; x
  cvtsi2ss xmm9,r9d
  mulss xmm9,[f_igr]
  addss xmm9,[f_gx0]            ; y
  movss xmm10,[f_big]           ; least square so far
  lea rsi,[sp_strokes]
  lea rdx,[sp_strend]
.s:
  movaps xmm0,xmm8
  subss xmm0,[rsi+4]            ; from its start or centre
  movaps xmm1,xmm9
  subss xmm1,[rsi+8]
  cmp dword [rsi],0
  jne .arc
  movss xmm2,[rsi+12]
  subss xmm2,[rsi+4]
  movss xmm3,[rsi+16]
  subss xmm3,[rsi+8]
  movaps xmm4,xmm0
  mulss xmm4,xmm2
  movaps xmm5,xmm1
  mulss xmm5,xmm3
  addss xmm4,xmm5
  movaps xmm5,xmm2
  mulss xmm5,xmm2
  movaps xmm6,xmm3
  mulss xmm6,xmm3
  addss xmm5,xmm6
  divss xmm4,xmm5               ; how far along
  maxss xmm4,xmm14
  minss xmm4,xmm13
  mulss xmm2,xmm4
  mulss xmm3,xmm4
  subss xmm0,xmm2
  subss xmm1,xmm3
  jmp .sq
.arc:
  movaps xmm2,xmm0              ; u along its middle, v across
  mulss xmm2,[rsi+16]
  movaps xmm3,xmm1
  mulss xmm3,[rsi+20]
  addss xmm2,xmm3
  movaps xmm3,xmm0
  mulss xmm3,[rsi+20]
  movaps xmm4,xmm1
  mulss xmm4,[rsi+16]
  subss xmm3,xmm4
  andps xmm3,xmm15
  movaps xmm4,xmm2
  mulss xmm4,[rsi+28]
  movaps xmm5,xmm3
  mulss xmm5,[rsi+24]
  comiss xmm4,xmm5
  jb .end
  mulss xmm0,xmm0
  mulss xmm1,xmm1
  addss xmm0,xmm1
  sqrtss xmm0,xmm0
  subss xmm0,[rsi+12]
  xorps xmm1,xmm1
  jmp .sq
.end:                           ; past its end: the distance to that
  movss xmm0,[rsi+12]
  mulss xmm0,[rsi+24]
  subss xmm2,xmm0
  movss xmm1,[rsi+12]
  mulss xmm1,[rsi+28]
  subss xmm3,xmm1
  movaps xmm0,xmm2
  movaps xmm1,xmm3
.sq:
  mulss xmm0,xmm0
  mulss xmm1,xmm1
  addss xmm0,xmm1
  minss xmm10,xmm0
  add rsi,32
  cmp rsi,rdx
  jb .s
  sqrtss xmm10,xmm10
  movss [rdi],xmm10
  add rdi,4
  inc r8d
  cmp r8d,SPG_W
  jb .x
  inc r9d
  cmp r9d,SPG_H
  jb .y
  ret

sp_grid:                        ; xmm0 = x, xmm1 = y -> xmm0 = distance to the nearest stroke. Clobbers xmm1-5 rax rcx
  subss xmm0,[f_gx0]
  subss xmm1,[f_gx0]
  mulss xmm0,[f_inv]
  mulss xmm1,[f_inv]
  maxss xmm0,xmm14              ; (what is not a number becomes 0 here)
  maxss xmm1,xmm14
  minss xmm0,[f_gwl]
  minss xmm1,[f_ghl]
  cvttss2si eax,xmm0
  cvttss2si ecx,xmm1
  cvtsi2ss xmm2,eax
  cvtsi2ss xmm3,ecx
  subss xmm0,xmm2
  subss xmm1,xmm3
  shl ecx,9
  add ecx,eax
  movss xmm2,[rbx+rcx*4]
  movss xmm3,[rbx+rcx*4+4]
  subss xmm3,xmm2
  mulss xmm3,xmm0
  addss xmm2,xmm3
  movss xmm4,[rbx+rcx*4+SPG_W*4]
  movss xmm5,[rbx+rcx*4+SPG_W*4+4]
  subss xmm5,xmm4
  mulss xmm5,xmm0
  addss xmm4,xmm5
  subss xmm4,xmm2
  mulss xmm4,xmm1
  addss xmm2,xmm4
  movaps xmm0,xmm2
  ret

sp_mapp:                        ; the same for the point xmm0 = x y z
  movaps xmm1,xmm0
  movhlps xmm2,xmm0
  shufps xmm1,xmm1,0x55
sp_map:                         ; xmm0 xmm1 xmm2 = point -> xmm0 = distance to the letters. Clobbers as sp_grid
  andps xmm2,xmm15
  subss xmm2,[f_hb]
  movss [r15+SV_PZ],xmm2
  call sp_grid
  movss xmm1,[r15+SV_PZ]
  subss xmm0,[f_rb]
  movaps xmm2,xmm0
  maxss xmm2,xmm1
  minss xmm2,xmm14              ; inside
  maxss xmm0,xmm14
  maxss xmm1,xmm14
  mulss xmm0,xmm0
  mulss xmm1,xmm1
  addss xmm0,xmm1
  sqrtss xmm0,xmm0
  addss xmm0,xmm2
  subss xmm0,[f_b]
  ret

sp_sin:                         ; xmm0 -> its sine, nearly. Clobbers xmm1 rax
  mulss xmm0,[f_i2p]
  cvtss2si eax,xmm0
  cvtsi2ss xmm1,eax
  subss xmm0,xmm1
  movaps xmm1,xmm0
  andps xmm1,xmm15
  mulss xmm1,[f_16]
  subss xmm1,[f_8]
  mulss xmm0,xmm1
  xorps xmm1,xmm1
  subss xmm1,xmm0
  movaps xmm0,xmm1
  ret

sp_dot:                         ; xmm0 . xmm1 -> xmm0. Clobbers xmm1 xmm2
  mulps xmm0,xmm1
  movhlps xmm1,xmm0
  movaps xmm2,xmm0
  shufps xmm2,xmm2,0x55
  addss xmm0,xmm1
  addss xmm0,xmm2
  ret

sp_nrm:                         ; xmm0 to length 1. Clobbers xmm1-3
  movaps xmm3,xmm0
  movaps xmm1,xmm0
  call sp_dot
  sqrtss xmm0,xmm0
  movaps xmm1,xmm13
  divss xmm1,xmm0
  shufps xmm1,xmm1,0
  movaps xmm0,xmm3
  mulps xmm0,xmm1
  ret

sp_hue:                         ; xmm0 = x -> xmm0 = the glow's colour there. Clobbers xmm1
  subss xmm0,[f_xbm]
  mulss xmm0,[f_i11]
  maxss xmm0,xmm14
  minss xmm0,xmm13
  shufps xmm0,xmm0,0
  movups xmm1,[sp_hub]
  mulps xmm0,xmm1
  movups xmm1,[sp_hua]
  addps xmm0,xmm1
  ret

sp_text:                        ; the ray from xmm11 along xmm12 -> xmm0 = its colour. Clobbers all but xmm11-15
  movhlps xmm0,xmm11
  movhlps xmm1,xmm12
  xorps xmm2,xmm2
  subss xmm2,xmm0
  divss xmm2,xmm1
  shufps xmm2,xmm2,0
  mulps xmm2,xmm12
  addps xmm2,xmm11              ; where it crosses the letters' middle plane
  movaps xmm6,xmm2              ; x
  movaps xmm7,xmm2
  shufps xmm7,xmm7,0x55         ; y
  movss [r15+SV_PX],xmm6
  movaps xmm0,xmm6
  movaps xmm1,xmm7
  call sp_grid
  movaps xmm8,xmm0
  movss xmm0,[f_gx0]            ; and how far that is outside the grid
  subss xmm0,xmm6
  movaps xmm1,xmm6
  subss xmm1,[f_xr]
  maxss xmm0,xmm1
  maxss xmm0,xmm14
  movss xmm1,[f_gx0]
  subss xmm1,xmm7
  movaps xmm2,xmm7
  subss xmm2,[f_yt]
  maxss xmm1,xmm2
  maxss xmm1,xmm14
  mulss xmm0,xmm0
  mulss xmm1,xmm1
  addss xmm0,xmm1
  sqrtss xmm0,xmm0
  movaps xmm1,xmm8              ; no letter is nearer to that point than this
  comiss xmm0,xmm14
  jbe .in
  subss xmm1,xmm0
  movaps xmm2,xmm0
  addss xmm2,[f_p3]
  maxss xmm1,xmm2
.in:
  movss [r15+SV_LIM],xmm1
  addss xmm8,xmm0
  mulss xmm8,xmm8
  addss xmm8,[f_p03]
  movss xmm0,[r15+SV_GLA]
  divss xmm0,xmm8
  movaps xmm8,xmm0              ; glow
  ; smoke: the letters' shape, found again higher up, pushed about by waves
  xorps xmm9,xmm9
  movaps xmm10,xmm7
  movss xmm0,[f_p05]
  movss [r15+SV_AMP],xmm0
  mov edx,1
.sm:
  subss xmm10,[f_p15]
  movss xmm0,[r15+SV_AMP]
  addss xmm0,[f_p05]
  movss [r15+SV_AMP],xmm0
  comiss xmm10,[f_1p4]
  jae .snx
  comiss xmm10,[f_mp39]
  jbe .sdone
  movaps xmm0,xmm10
  mulss xmm0,[f_5]
  movaps xmm1,xmm6
  mulss xmm1,[f_2p3]
  addss xmm0,xmm1
  subss xmm0,[r15+SV_T21]
  cvtsi2ss xmm1,edx
  addss xmm0,xmm1
  call sp_sin
  movaps xmm7,xmm0
  movaps xmm0,xmm6
  mulss xmm0,[f_7]
  movaps xmm1,xmm10
  mulss xmm1,[f_3]
  subss xmm0,xmm1
  addss xmm0,[r15+SV_T13]
  call sp_sin
  mulss xmm0,[f_p6]
  addss xmm0,xmm7
  mulss xmm0,[r15+SV_AMP]
  addss xmm0,xmm6
  movaps xmm1,xmm10
  call sp_grid
  mulss xmm0,[f_5p5]
  movaps xmm1,xmm13
  subss xmm1,xmm0
  comiss xmm1,xmm14
  jbe .snx
  mulss xmm1,xmm1
  mov eax,6
  sub eax,edx
  cvtsi2ss xmm0,eax
  mulss xmm1,xmm0
  addss xmm9,xmm1
.snx:
  inc edx
  cmp edx,5
  jbe .sm
.sdone:
  mulss xmm9,[r15+SV_GLB]
  addss xmm8,xmm9
  movaps xmm0,xmm6
  call sp_hue
  shufps xmm8,xmm8,0
  mulps xmm8,xmm0
  movaps xmm10,xmm8             ; the colour if it meets nothing
  ; can it meet a letter at all? Between the front and the back it moves sideways only so far
  movhlps xmm0,xmm12
  movaps xmm3,xmm0
  andps xmm3,xmm15
  movaps xmm1,xmm12
  mulss xmm1,xmm1
  movaps xmm2,xmm12
  shufps xmm2,xmm2,0x55
  mulss xmm2,xmm2
  addss xmm1,xmm2
  sqrtss xmm1,xmm1
  mulss xmm1,[f_h]
  divss xmm1,xmm3
  addss xmm1,[f_r]
  addss xmm1,[f_p01]
  comiss xmm1,[r15+SV_LIM]
  jb .miss
  movhlps xmm1,xmm11
  movss xmm6,[f_h]
  subss xmm6,xmm1
  divss xmm6,xmm0
  xorps xmm7,xmm7
  subss xmm7,[f_h]
  subss xmm7,xmm1
  divss xmm7,xmm0
  movaps xmm2,xmm6
  minss xmm6,xmm7               ; in
  maxss xmm7,xmm2               ; out
  maxss xmm6,xmm14
  mov edx,48
.march:
  comiss xmm6,xmm7
  jae .miss
  movaps xmm9,xmm6
  shufps xmm9,xmm9,0
  mulps xmm9,xmm12
  addps xmm9,xmm11
  movaps xmm0,xmm9
  call sp_mapp
  comiss xmm0,[f_hit]
  jb .hit
  addss xmm6,xmm0
  dec edx
  jnz .march
.miss:
  movaps xmm0,xmm10
  ret
.hit:
  movaps xmm8,xmm0
  movaps xmm0,xmm9              ; which way the surface faces: how the distance changes
  movaps xmm1,xmm9
  shufps xmm1,xmm1,0x55
  movhlps xmm2,xmm9
  addss xmm0,[f_eps]
  call sp_map
  subss xmm0,xmm8
  movaps xmm6,xmm0
  movaps xmm0,xmm9
  movaps xmm1,xmm9
  shufps xmm1,xmm1,0x55
  movhlps xmm2,xmm9
  addss xmm1,[f_eps]
  call sp_map
  subss xmm0,xmm8
  movaps xmm7,xmm0
  movaps xmm0,xmm9
  movaps xmm1,xmm9
  shufps xmm1,xmm1,0x55
  movhlps xmm2,xmm9
  addss xmm2,[f_eps]
  call sp_map
  subss xmm0,xmm8
  unpcklps xmm6,xmm7
  movss xmm1,xmm14
  xorps xmm1,xmm1
  movss xmm1,xmm0
  movlhps xmm6,xmm1
  movaps xmm0,xmm6
  call sp_nrm
  movaps xmm8,xmm0              ; n
  lea rsi,[sp_matf]
  comiss xmm9,[f_xb]
  jb .mat
  lea rsi,[sp_mato]
.mat:
  movups xmm1,[sp_l1]
  call sp_dot
  maxss xmm0,xmm14
  mulss xmm0,[f_p75]
  addss xmm0,[f_p10]
  movaps xmm6,xmm0              ; k: how much of its own colour
  movaps xmm0,xmm12
  movaps xmm1,xmm8
  call sp_dot
  movaps xmm7,xmm0              ; d.n
  movaps xmm4,xmm0
  addss xmm4,xmm4
  shufps xmm4,xmm4,0
  mulps xmm4,xmm8
  movaps xmm5,xmm12
  subps xmm5,xmm4               ; mirrored
  movaps xmm0,xmm5
  shufps xmm0,xmm0,0x55
  mulss xmm0,[f_half]
  addss xmm0,[f_half]
  mulss xmm0,xmm0
  mulss xmm0,[f_p35]
  addss xmm6,xmm0
  movaps xmm0,xmm5
  movups xmm1,[sp_l1]
  call sp_dot
  maxss xmm0,xmm14
  mulss xmm0,xmm0
  mulss xmm0,xmm0
  mulss xmm0,xmm0
  mulss xmm0,xmm0
  mulss xmm0,xmm0
  mulss xmm0,[f_p9]             ; the light's reflection
  addss xmm7,xmm13
  maxss xmm7,xmm14
  mulss xmm7,xmm7
  mulss xmm7,xmm7
  mulss xmm7,[f_p45]            ; edges
  addss xmm7,xmm0
  movaps xmm0,xmm9              ; the band of light passing over
  shufps xmm0,xmm0,0x55
  mulss xmm0,[f_p35]
  addss xmm0,xmm9
  subss xmm0,[r15+SV_SWEEP]
  mulss xmm0,xmm0
  mulss xmm0,[f_60]
  addss xmm0,xmm13
  movaps xmm1,xmm8
  shufps xmm1,xmm1,0x55
  addss xmm1,xmm8
  andps xmm1,xmm15
  mulss xmm1,[f_p9]
  addss xmm1,[f_p35]
  divss xmm1,xmm0
  addss xmm7,xmm1
  shufps xmm6,xmm6,0
  shufps xmm7,xmm7,0
  movups xmm0,[rsi]
  mulps xmm0,xmm6
  movups xmm1,[rsi+16]
  mulps xmm1,xmm7
  addps xmm0,xmm1
  movss xmm1,[f_p15]
  shufps xmm1,xmm1,0
  mulps xmm1,xmm10
  addps xmm0,xmm1
  ret

sp_cam:                         ; [SV_T] = seconds since the start, eax ecx = size: everything one frame needs
  lea r15,[spv]
  call sp_consts
  mov [r15+SV_WI],eax
  mov [r15+SV_HI],ecx
  cvtsi2ss xmm0,eax
  movss [r15+SV_W],xmm0
  movaps xmm1,xmm0
  mulss xmm1,[f_half]
  movss [r15+SV_HW],xmm1
  mulss xmm0,xmm0
  movaps xmm1,xmm13
  divss xmm1,xmm0
  movss [r15+SV_IW2],xmm1
  cvtsi2ss xmm0,ecx
  movss [r15+SV_H],xmm0
  movss xmm7,[r15+SV_T]
  movaps xmm0,xmm7
  mulss xmm0,[f_2p1]
  movss [r15+SV_T21],xmm0
  movaps xmm0,xmm7
  mulss xmm0,[f_1p3]
  movss [r15+SV_T13],xmm0
  movaps xmm0,xmm7
  mulss xmm0,[f_2p6]
  movaps xmm1,xmm0
  mulss xmm1,[f_i13]
  cvttss2si edx,xmm1
  cvtsi2ss xmm1,edx
  mulss xmm1,[f_13]
  subss xmm0,xmm1
  addss xmm0,[f_m1p5]
  movss [r15+SV_SWEEP],xmm0
  movaps xmm0,xmm7
  mulss xmm0,[f_3]
  minss xmm0,xmm13
  cvtsi2ss xmm1,dword [r15+SV_DIM]
  mulss xmm1,[f_i256]
  mulss xmm0,xmm1
  movss [r15+SV_FADE],xmm0
  movaps xmm0,xmm7
  mulss xmm0,[f_2p2i]
  minss xmm0,xmm13
  movaps xmm8,xmm13
  subss xmm8,xmm0
  movaps xmm1,xmm8
  mulss xmm8,xmm8
  mulss xmm8,xmm1               ; what is left of the way in
  movaps xmm0,xmm13
  subss xmm0,xmm8
  movss [r15+SV_GLOW],xmm0
  movaps xmm1,xmm0
  mulss xmm1,[f_p015]
  movss [r15+SV_GLA],xmm1
  movaps xmm1,xmm0
  mulss xmm1,[f_p022]
  movss [r15+SV_GLB],xmm1
  mulss xmm0,[f_p05]
  movss [r15+SV_GLC],xmm0
  movaps xmm0,xmm7              ; the angle it looks from
  mulss xmm0,[f_half]
  addss xmm0,[f_2p2]
  call sp_sin
  mulss xmm0,[f_p16]
  movaps xmm9,xmm8
  mulss xmm9,[f_1p15]
  addss xmm9,xmm0
  movaps xmm0,xmm9
  call sp_sin
  movaps xmm10,xmm0             ; sine
  movaps xmm0,xmm9
  addss xmm0,[f_hpi]
  call sp_sin
  movaps xmm9,xmm0              ; cosine
  movss xmm6,[f_7]
  movaps xmm0,xmm8
  mulss xmm0,[f_3p3]
  subss xmm6,xmm0               ; how far away
  mulss xmm10,xmm6
  mulss xmm9,xmm6
  movups [r15+SV_RO],xmm14
  movups [r15+SV_FW],xmm14
  movups [r15+SV_RT],xmm14
  movups [r15+SV_UP],xmm14
  movss xmm0,[f_cx]
  subss xmm0,xmm10
  movss [r15+SV_RO],xmm0
  movss [r15+SV_FW],xmm10
  movaps xmm0,xmm8
  mulss xmm0,[f_half]
  addss xmm0,[f_cy]
  movss [r15+SV_RO+4],xmm0
  movss xmm1,[f_aim]
  subss xmm1,xmm0
  movss xmm2,[r15+SV_PAN]
  mulss xmm2,[f_p9]
  subss xmm1,xmm2
  movss [r15+SV_FW+4],xmm1
  movss [r15+SV_FW+8],xmm9
  xorps xmm0,xmm0
  subss xmm0,xmm9
  movss [r15+SV_RO+8],xmm0
  movups xmm0,[r15+SV_FW]
  call sp_nrm
  movups [r15+SV_FW],xmm0
  movss xmm0,[r15+SV_FW+8]
  movss [r15+SV_RT],xmm0
  xorps xmm0,xmm0
  subss xmm0,[r15+SV_FW]
  movss [r15+SV_RT+8],xmm0
  movups xmm0,[r15+SV_RT]
  call sp_nrm
  movups [r15+SV_RT],xmm0
  movss xmm0,[r15+SV_FW+4]      ; up = forward x right (right has no y)
  mulss xmm0,[r15+SV_RT+8]
  movss [r15+SV_UP],xmm0
  movss xmm0,[r15+SV_FW+8]
  mulss xmm0,[r15+SV_RT]
  movss xmm1,[r15+SV_FW]
  mulss xmm1,[r15+SV_RT+8]
  subss xmm0,xmm1
  movss [r15+SV_UP+4],xmm0
  xorps xmm0,xmm0
  movss xmm1,[r15+SV_FW+4]
  mulss xmm1,[r15+SV_RT]
  subss xmm0,xmm1
  movss [r15+SV_UP+8],xmm0
  movss xmm0,[r15+SV_H]         ; forward, as long as the picture is wide
  mulss xmm0,[f_1p8]
  minss xmm0,[r15+SV_W]
  shufps xmm0,xmm0,0
  movups xmm1,[r15+SV_FW]
  mulps xmm0,xmm1
  movups [r15+SV_FW],xmm0
  ret

sp_line:                        ; r9d = row: what its rays have in common
  movss xmm0,[r15+SV_H]
  mulss xmm0,[f_half]
  cvtsi2ss xmm1,r9d
  subss xmm0,xmm1
  subss xmm0,[f_half]
  movaps xmm1,xmm0
  mulss xmm1,xmm1
  movss [r15+SV_V2],xmm1
  shufps xmm0,xmm0,0
  movups xmm1,[r15+SV_UP]
  mulps xmm0,xmm1
  movups xmm1,[r15+SV_FW]
  addps xmm0,xmm1
  movups [r15+SV_ROW],xmm0
  ret

sp_ray:                         ; r8d = x, after sp_line -> xmm0 = the colour there, 0 to 255 each
  cvtsi2ss xmm0,r8d
  addss xmm0,[f_half]
  subss xmm0,[r15+SV_HW]
  shufps xmm0,xmm0,0
  movups xmm1,[r15+SV_RT]
  mulps xmm0,xmm1
  movups xmm1,[r15+SV_ROW]
  addps xmm0,xmm1
  call sp_nrm
  movaps xmm12,xmm0
  movups xmm11,[r15+SV_RO]
  movaps xmm1,xmm0
  shufps xmm1,xmm1,0x55         ; down, and to the floor before the letters?
  comiss xmm1,xmm14
  jae .direct
  movaps xmm2,xmm11
  shufps xmm2,xmm2,0x55
  movss xmm3,[f_mr]
  subss xmm3,xmm2
  divss xmm3,xmm1
  movhlps xmm4,xmm11
  movhlps xmm5,xmm12
  xorps xmm2,xmm2
  subss xmm2,xmm4
  divss xmm2,xmm5
  subss xmm2,[f_h]
  comiss xmm3,xmm2
  jae .direct
  shufps xmm3,xmm3,0
  mulps xmm3,xmm12
  addps xmm11,xmm3              ; there
  movhlps xmm4,xmm11
  xorps xmm0,xmm0
  comiss xmm4,[f_h]
  jae .bg
  movups [r15+SV_D],xmm12
  movss xmm0,[r15+SV_D+4]       ; from there up again
  subss xmm14,xmm0
  movss [r15+SV_D+4],xmm14
  xorps xmm14,xmm14
  movups xmm12,[r15+SV_D]
  call sp_text
  movaps xmm10,xmm0
  movss xmm6,xmm13              ; the flatter, the more it mirrors
  subss xmm6,[r15+SV_D+4]
  mulss xmm6,xmm6
  mulss xmm6,xmm6
  mulss xmm6,[f_p55]
  addss xmm6,[f_p10]
  movhlps xmm7,xmm11
  mulss xmm7,xmm7
  movaps xmm0,xmm7
  mulss xmm0,[f_p55]
  addss xmm0,xmm13
  divss xmm6,xmm0
  shufps xmm6,xmm6,0
  mulps xmm10,xmm6
  movss xmm0,[f_mp3]            ; the letters' light on it
  subss xmm0,xmm11
  movaps xmm1,xmm11
  subss xmm1,[f_5p2]
  maxss xmm0,xmm1
  maxss xmm0,xmm14
  mulss xmm0,xmm0
  addss xmm7,xmm0
  addss xmm7,[f_p25]
  movaps xmm0,xmm11
  maxss xmm0,[f_mp3]
  minss xmm0,[f_5p2]
  xorps xmm1,xmm1
  call sp_grid
  mulss xmm0,xmm0
  addss xmm7,xmm0
  movss xmm6,[r15+SV_GLC]
  divss xmm6,xmm7
  shufps xmm6,xmm6,0
  movaps xmm0,xmm11
  call sp_hue
  mulps xmm0,xmm6
  addps xmm0,xmm10
  jmp .bg
.direct:
  call sp_text
.bg:
  cvtsi2ss xmm1,r8d
  addss xmm1,[f_half]
  subss xmm1,[r15+SV_HW]
  mulss xmm1,xmm1
  addss xmm1,[r15+SV_V2]
  mulss xmm1,[r15+SV_IW2]
  mulss xmm1,[f_6]
  addss xmm1,xmm13
  movaps xmm2,xmm13
  divss xmm2,xmm1
  shufps xmm2,xmm2,0
  movups xmm1,[sp_bgc]
  mulps xmm2,xmm1
  addps xmm0,xmm2
  movups xmm3,[sp_one4]         ; bright parts squeezed into what a screen can show
  movaps xmm1,xmm3
  addps xmm1,xmm0
  movups xmm2,[sp_q4]
  mulps xmm2,xmm0
  addps xmm2,xmm3
  mulps xmm0,xmm2
  divps xmm0,xmm1
  sqrtps xmm0,xmm0
  movups xmm4,[sp_255]
  movss xmm1,[r15+SV_FADE]
  shufps xmm1,xmm1,0
  mulps xmm1,xmm4
  mulps xmm0,xmm1
  cmp dword [r15+SV_FMT],0
  je .rgb
  shufps xmm0,xmm0,0xC6         ; blue first
.rgb:
  ret

sp_row:                         ; r15 = variables, r9d = row, rdi -> its pixels. Clobbers everything but rbx rbp r9 r12-r15
  call sp_consts
  call sp_line
  xor r8d,r8d
.x:
  call sp_ray
  mov eax,r8d                   ; a little unevenness, against bands
  imul eax,r9d
  and eax,3
  lea eax,[rax+rax*4]
  imul ecx,r8d,7
  add eax,ecx
  imul ecx,r9d,13
  add eax,ecx
  and eax,15
  cvtsi2ss xmm1,eax
  mulss xmm1,[f_i16]
  shufps xmm1,xmm1,0
  addps xmm0,xmm1
  minps xmm0,xmm4
  cvttps2dq xmm0,xmm0
  packssdw xmm0,xmm0
  packuswb xmm0,xmm0
  movd eax,xmm0
  and eax,0xFFFFFF
  mov [rdi],eax
  add rdi,4
  inc r8d
  cmp r8d,[r15+SV_WI]
  jb .x
  ret

; ---- the same picture at every pixel of the screen, without a ray for each ----
; Glow, smoke and floor change slowly; only edges and highlights need every pixel. Rays go to every eighth
; point of every eighth row (sp_corner). A square between four of them that are nearly alike, or whose middle
; is what they would make it, is filled in from its corners; any other is cut in four, down to single pixels.
; Colours meanwhile are words, 64 to a step of the screen's; the fourth word is 1 where a ray has been
sp_64:    times 4 dd 64.0
sp_w1:    dw 0,0,0,1,0,0,0,0
sp_w3:    dw -1,-1,-1,0,0,0,0,0
sp_tsm:   dw 160,160,160,32767,0,0,0,0          ; nearly alike: 2.5 steps
sp_tbig:  dw 1920,1920,1920,32767,0,0,0,0       ; too different whatever the middle: 30
sp_terr:  dw 64,64,64,32767,0,0,0,0             ; as they would make it: within 1
sp_dith:                        ; as in sp_row, 16 by 16
%assign spdy 0
%rep 16
%assign spdx 0
%rep 16
  db ((((spdx*spdy)&3)*5+spdx*7+spdy*13)&15)*4
%assign spdx spdx+1
%endrep
%assign spdy spdy+1
%endrep

%macro sp_pack 0                ; xmm0 = colour -> its words
  movups xmm1,[sp_64]
  mulps xmm0,xmm1
  cvttps2dq xmm0,xmm0
  packssdw xmm0,xmm0
  movq xmm1,[sp_w3]
  pand xmm0,xmm1
  movq xmm1,[sp_w1]
  por xmm0,xmm1
%endmacro

sp_corner:                      ; r15 = variables, r12d = which row of corners. Clobbers all but rbp r12-r15
  call sp_consts
  lea r9d,[r12*8]
  call sp_line
  mov eax,r12d
  imul eax,[r15+SV_CW]
  mov rdi,[r15+SV_CORN]
  lea rdi,[rdi+rax*8]
  xor r8d,r8d
  mov r10d,[r15+SV_CW]
.x:
  call sp_ray
  sp_pack
  movq [rdi],xmm0
  add rdi,8
  add r8d,8
  dec r10d
  jnz .x
  ret

sp_strip:                       ; r15 = variables, r12d = which eight rows -> [SV_PIX]. Clobbers all but rbp r12-r15
  push rbp
  push r13
  push r14
  call sp_consts
  mov r14,[r15+SV_TMP]
  mov r13,[r15+SV_PIX]
  mov rdi,r14                   ; no points yet
  mov ecx,[r15+SV_MW]
  lea rcx,[rcx+rcx*8]
  xor eax,eax
  rep stosq
  mov eax,r12d                  ; but the corners
  mov ecx,[r15+SV_CW]
  imul eax,ecx
  mov rsi,[r15+SV_CORN]
  lea rsi,[rsi+rax*8]
  lea rdx,[rsi+rcx*8]
  mov eax,[r15+SV_MW]
  shl rax,6
  lea rdi,[r14+rax]
  mov r8,r14
.c:
  mov rax,[rsi]
  mov [r8],rax
  mov rax,[rdx]
  mov [rdi],rax
  add rsi,8
  add rdx,8
  add r8,64
  add rdi,64
  dec ecx
  jnz .c
  xor ecx,ecx
.b:
  xor edx,edx
  mov ebp,8
  call sp_square
  add ecx,8
  mov eax,[r15+SV_CW]
  dec eax
  shl eax,3
  cmp ecx,eax
  jb .b
  pop r14
  pop r13
  pop rbp
  ret

sp_point:                       ; ecx = x, edx = y in the strip: a ray there, unless there was one. Clobbers rax rsi r8 r9 xmm
  mov eax,[r15+SV_MW]
  imul eax,edx
  add eax,ecx
  lea rsi,[r14+rax*8]
  cmp word [rsi+6],0
  jne .r
  push rsi
  push rcx
  push rdx
  lea r9d,[r12*8]
  add r9d,edx
  mov r8d,ecx
  call sp_line
  call sp_ray
  sp_pack
  pop rdx
  pop rcx
  pop rsi
  movq [rsi],xmm0
.r: ret

sp_square:                      ; ecx = x, edx = y in the strip, ebp = its side; the corners are known. Preserves rcx rdx rbp
  mov eax,[r15+SV_MW]
  mov r9d,eax
  imul eax,edx
  add eax,ecx
  lea rsi,[r14+rax*8]           ; upper left
  lea r8,[r13+rax*4]            ; its pixel
  cmp ebp,1
  je .one
  imul r9d,ebp
  lea rdi,[rsi+r9*8]            ; lower left
  movq xmm0,[rsi]
  movq xmm1,[rsi+rbp*8]
  movq xmm2,[rdi]
  movq xmm3,[rdi+rbp*8]
  cmp ebp,[r15+SV_FINE]
  jbe .fill
  movdqa xmm4,xmm0              ; how far apart
  movdqa xmm5,xmm0
  pmaxsw xmm4,xmm1
  pminsw xmm5,xmm1
  pmaxsw xmm4,xmm2
  pminsw xmm5,xmm2
  pmaxsw xmm4,xmm3
  pminsw xmm5,xmm3
  psubw xmm4,xmm5
  movdqa xmm5,xmm4
  movq xmm6,[sp_tsm]
  pcmpgtw xmm5,xmm6
  movq rax,xmm5
  test rax,rax
  jz .fill
  movq xmm6,[sp_tbig]
  pcmpgtw xmm4,xmm6
  movq rax,xmm4
  push rcx
  push rdx
  push rax
  mov eax,ebp
  shr eax,1
  add ecx,eax
  add edx,eax
  push rdi
  push r8
  call sp_point                 ; the middle
  movq xmm4,[rsi]
  pop r8
  pop rdi
  pop rax
  pop rdx
  pop rcx
  test rax,rax
  jnz .cut
  mov eax,[r15+SV_MW]
  imul eax,edx
  add eax,ecx
  lea rsi,[r14+rax*8]
  movq xmm0,[rsi]
  movq xmm1,[rsi+rbp*8]
  movq xmm2,[rdi]
  movq xmm3,[rdi+rbp*8]
  movdqa xmm5,xmm0              ; all four are below 2^14
  paddw xmm5,xmm1
  psrlw xmm5,1
  movdqa xmm6,xmm2
  paddw xmm6,xmm3
  psrlw xmm6,1
  paddw xmm5,xmm6
  psrlw xmm5,1
  psubw xmm4,xmm5
  pxor xmm5,xmm5
  psubw xmm5,xmm4
  pmaxsw xmm4,xmm5
  movq xmm6,[sp_terr]
  pcmpgtw xmm4,xmm6
  movq rax,xmm4
  test rax,rax
  jz .fill
.cut:
  push rcx
  push rdx
  push rbp
  shr ebp,1
  add ecx,ebp
  call sp_point                 ; top
  sub ecx,ebp
  add edx,ebp
  call sp_point                 ; left
  cmp ebp,1
  je .four
  lea ecx,[rcx+rbp*2]
  call sp_point                 ; right
  sub ecx,ebp
  add edx,ebp
  call sp_point                 ; bottom
  sub ecx,ebp
  sub edx,ebp
.four:
  sub edx,ebp
  call sp_square
  add ecx,ebp
  call sp_square
  add edx,ebp
  call sp_square
  sub ecx,ebp
  call sp_square
  pop rbp
  pop rdx
  pop rcx
  ret
.one:
  movq xmm0,[rsi]
  call .dither
  movzx eax,byte [rax]
  movd xmm1,eax
  pshuflw xmm1,xmm1,0
  paddw xmm0,xmm1
  psrlw xmm0,6
  packuswb xmm0,xmm0
  movd [r8],xmm0
  ret
.dither:                        ; -> rax = this pixel's place in the pattern
  lea eax,[r12*8]
  add eax,edx
  and eax,15
  shl eax,4
  push rcx
  and ecx,15
  add eax,ecx
  lea rcx,[sp_dith]
  add rax,rcx
  pop rcx
  ret
.fill:
  bsf eax,ebp
  movd xmm7,eax
  psubw xmm2,xmm0
  psraw xmm2,xmm7               ; from row to row, left
  psubw xmm3,xmm1
  psraw xmm3,xmm7               ; right
  call .dither
  mov rsi,rax
  mov r9d,ebp
  mov r10d,[r15+SV_MW]
.fy:
  movdqa xmm4,xmm1
  psubw xmm4,xmm0
  psraw xmm4,xmm7
  movdqa xmm5,xmm0
  xor eax,eax
.fx:
  movzx edi,byte [rsi+rax]
  movd xmm6,edi
  pshuflw xmm6,xmm6,0
  paddw xmm6,xmm5
  psrlw xmm6,6
  packuswb xmm6,xmm6
  movd [r8+rax*4],xmm6
  paddw xmm5,xmm4
  inc eax
  cmp eax,ebp
  jb .fx
  paddw xmm0,xmm2
  paddw xmm1,xmm3
  add rsi,16
  lea r8,[r8+r10*4]
  dec r9d
  jnz .fy
  ret

; Enlarge the picture [SV_LOW], [SV_LW] by [SV_LH], to the screen, [SV_DIM] / 256 as bright
sp_blit:                        ; rdi = screen, r10d = width, r11d = height, rsi = bytes from row to row
  push r12
  push r15
  lea r15,[spv]
  xor r12d,r12d
.y:
  call sp_brow
  inc r12d
  cmp r12d,r11d
  jb .y
  pop r15
  pop r12
  ret

sp_brow:                        ; one row of that: r12d, r15 = variables. Clobbers rax rcx rdx r8 r9 xmm
  push rsi
  push rdi
  push rbx
  push rbp
  push r12
  push r13
  push r14
  push r15
  mov r13d,r12d
  imul r13,rsi
  add r13,rdi
  pxor xmm7,xmm7
  movd xmm6,[r15+SV_DIM]
  pshuflw xmm6,xmm6,0
  punpcklqdq xmm6,xmm6
  lea eax,[r12*2+1]
  mov ecx,[r15+SV_LH]
  call .at
  mov r9d,eax                   ; upper row
  lea eax,[rax+1]
  cmp eax,[r15+SV_LH]
  jb .y1
  mov eax,r9d
.y1:
  mov ecx,[r15+SV_LW]
  shl ecx,2
  imul r9,rcx
  imul rax,rcx
  mov rsi,[r15+SV_LOW]
  lea rbx,[rsi+rax]             ; lower
  add rsi,r9
  mov eax,256
  sub eax,edx
  movd xmm4,eax
  pshuflw xmm4,xmm4,0
  punpcklqdq xmm4,xmm4
  movd xmm5,edx
  pshuflw xmm5,xmm5,0
  punpcklqdq xmm5,xmm5
  mov rbp,[r15+SV_TMP]
  mov ecx,[r15+SV_LW]
  xor eax,eax
.v:                             ; the two blended, as words
  movd xmm0,[rsi+rax*4]
  movd xmm1,[rbx+rax*4]
  punpcklbw xmm0,xmm7
  punpcklbw xmm1,xmm7
  pmullw xmm0,xmm4
  pmullw xmm1,xmm5
  paddw xmm0,xmm1
  psrlw xmm0,8
  pmullw xmm0,xmm6
  psrlw xmm0,8
  movq [rbp+rax*8],xmm0
  inc eax
  cmp eax,ecx
  jb .v
  movq [rbp+rax*8],xmm0         ; one more to the right of the last
  mov rdi,[r15+SV_RBUF]
  xor r8d,r8d
.x:
  lea eax,[r8*2+1]
  mov ecx,[r15+SV_LW]
  call .at
  movq xmm0,[rbp+rax*8]
  movq xmm1,[rbp+rax*8+8]
  movd xmm3,edx
  pshuflw xmm3,xmm3,0
  mov eax,256
  sub eax,edx
  movd xmm2,eax
  pshuflw xmm2,xmm2,0
  pmullw xmm0,xmm2
  pmullw xmm1,xmm3
  paddw xmm0,xmm1
  psrlw xmm0,8
  packuswb xmm0,xmm0
  movd [rdi],xmm0
  add rdi,4
  inc r8d
  cmp r8d,r10d
  jb .x
%ifndef SPCORE
  call ui_over
%endif
  mov rsi,[r15+SV_RBUF]
  mov rdi,r13
  mov ecx,r10d
  rep movsd
  pop r15
  pop r14
  pop r13
  pop r12
  pop rbp
  pop rbx
  pop rdi
  pop rsi
  ret
.at:                            ; eax = twice the place + 1, ecx = how many there are -> eax = the one before, edx = 256ths
  imul eax,[r15+SV_BASE]        ; 32768 / the enlargement
  sub eax,32768
  jns .p
  xor eax,eax
.p:
  mov edx,eax
  shr eax,16
  shr edx,8
  and edx,255
  dec ecx
  cmp eax,ecx
  jbe .q
  mov eax,ecx
  xor edx,edx
.q:
  ret

%ifndef SPCORE
sp_mode:                        ; a small picture where a larger one can be had? Not on a Mac: it starts with
  push rbx                      ; its own best, and its Wi-Fi does not survive a change
  push rsi
  push rdi
  push r12
  push r13
  cmp qword [ccp],0
  jne .r
  mov rax,[ST]
  mov rax,[rax+24]
  test rax,rax
  jz .r
  mov rax,[rax]
  mov rcx,0x006C007000700041    ; "Appl"
  cmp rax,rcx
  je .r
  bs LocateProtocol,@g_gop,0,@gop
  test rax,rax
  jnz .r
  mov rax,[gop]
  mov rax,[rax+24]
  mov r12d,[rax]                ; how many modes
  mov rax,[rax+8]
  cmp dword [rax+4],1280
  jae .r
  xor ebx,ebx
  xor r13d,r13d                 ; the most pixels so far
  mov edi,-1
.l:
  cmp ebx,r12d
  jae .set
  proto 0,[gop],rbx,@sp_sz,@sp_inf
  test rax,rax
  jnz .n
  mov rsi,[sp_inf]
  mov eax,[rsi+4]
  mov ecx,[rsi+8]
  cmp eax,1280
  jb .f
  cmp eax,1920
  ja .f
  cmp ecx,1200
  ja .f
  cmp dword [rsi+12],1
  ja .f
  imul eax,ecx
  cmp eax,r13d
  jbe .f
  mov r13d,eax
  mov edi,ebx
.f:
  bs FreePool,rsi
.n:
  inc ebx
  jmp .l
.set:
  cmp edi,-1
  je .r
  proto 8,[gop],rdi
.r:
  pop r13
  pop r12
  pop rdi
  pop rsi
  pop rbx
  ret

sp_tsc:                         ; -> rax
  rdtsc
  shl rdx,32
  or rax,rdx
  ret

%include "setup.inc"
%endif
%endif
