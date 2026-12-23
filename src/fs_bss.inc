alignb 16
ff_sec: resb 0                  ; from here on FF_SEC bytes are wiped once the area is open, or was refused, and
                                ; FF_ALL when it is closed
ff_k1: resb 32
ff_k2: resb 32
ff_priv: resb 32                ; the private key, then the master key
ff_kh: resb 32
ff_dig: resb 32
FF_SEC equ 160
ff_kd: resb 32                  ; these two are needed for as long as it is open
ff_ks: resb 32
ff_id: resb 16
ff_info: resb 160
ff_aad: resb 48
ff_fp: resb 64                  ; the pointer being followed
ff_np: resb 64
ff_root: resb 64
ff_sb: resb 256                 ; what the two superblocks say
ff_sbst: resq 2                 ; and how they are: 0 damaged, 1 its tree is, 2 whole
ff_key: resb 272
ff_klen: resq 1
ff_pre: resb 16                 ; what the keys of a scan begin with
ff_dep: resq 1
ff_idx: resq 8                  ; the next entry on each level of the path
ff_lo: resq 16                  ; fs_check: on each level the lowest key, and the first that is too high
ff_hi: resq 16
ff_blk: resq 8
ff_bm: resq 1                   ; the bitmap a walk fills in
ff_blks: resq 1
ff_gen: resq 1
ff_next: resq 1                 ; next file number
ff_slot: resq 1                 ; the superblock in use, 1 or 2
ff_now: resq 1                  ; the bitmaps of its tree and of the one before (0: that one is not whole)
ff_before: resq 1
ff_up: resq 1                   ; 1: open
ff_last: resq 2                 ; the last name of a path
ff_n: resq 1                    ; fs_check: files in the table
ff_dno: resq 1                  ; the file whose pieces are being read, its place in the table or 0, bytes so far
ff_dent: resq 1
ff_dat: resq 1
ff_mp: resq 1
ff_left: resq 1                 ; nodes that may still be looked at
ff_msg: resb 256
ff_end:
FF_ALL equ 1984
fserr: resq 1                   ; asciz: why it failed
fssay: resq 1                   ; a routine that is told what is wrong (rsi = asciz), or 0
fsnotes: resq 1
fsbad: resq 1
fsno: resq 1
fssize: resq 1
fschanged: resq 1               ; seconds since 1970
fskind: resq 1                  ; 1 a file, 2 a folder
