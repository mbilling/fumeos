alignb 16
sl_sec: resb 0                  ; from here to SL_SEC all is wiped after every use
sl_w: resd 16
sl_in: resd 8
sl_out: resd 8
sl_t: resd 8
sl_kb: resb 64
sl_salt: resb 16
sl_key: resb 32
sl_prk: resb 32
sl_info: resb 168
sl_nonce: resb 16
sl_r: resq 2
sl_s: resq 2
sl_len: resq 2
sl_last: resb 16
sl_tag: resb 16
sl_k: resq 6
sl_n: resq 1
sl_end:
SL_SEC equ 624
