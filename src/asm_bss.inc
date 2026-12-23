; variables of asm.inc
as_src: resq 1
as_out: resq 1
as_room: resq 1
as_base: resq 1
as_mem: resq 1
as_inc: resq 1
as_msg: resq 1
as_sp: resq 1
as_pos: resq 1
as_here: resq 1
as_opos: resq 1                 ; where the other section goes on
as_dstart: resq 1               ; where .data begins
as_tend: resq 1                 ; where .text ends
as_apos: resq 1                 ; after absolute: where
as_idp: resq 1
as_eqp: resq 1
as_scp: resq 1                  ; the last label without a dot
as_row: resq 1
as_item: resq 1
as_tmp: resq 1
as_fs: resq 1
as_key: resq 2
as_pass: resd 1
as_nsym: resd 1
as_idn: resd 1
as_eqn: resd 1
as_scn: resd 1
as_n: resd 1
as_o1: resb 24                  ; O_LEN each
as_o2: resb 24
as_o3: resb 24
as_parts:                       ; of one instruction; emptied by as_ops
as_im: resq 1
as_disp: resq 1
as_opc: resd 1
as_ea: resd 1
as_opn: resb 1
as_ean: resb 1
as_dn: resb 1                   ; the displacement: bytes, relative to rip, addresses in it, not known
as_dr: resb 1
as_da: resb 1
as_du: resb 1
as_imn: resb 1
as_rex: resb 1
as_norex: resb 1
as_66: resb 1
as_rep: resb 1
as_seg: resb 1
as_sz: resb 1
as_how: resb 1
  resb 2
AS_PARTS equ 40
as_chk: resb 1
as_final: resb 1
as_moved: resb 1
as_abs: resb 1
as_aa: resb 1
as_rel: resb 1
as_q: resb 1
as_sec: resb 1                  ; 1: in .data
as_dused: resb 1
as_isf: resb 1                  ; the last number was a float
