; variables of src/t2.inc, src/t2chan.inc and src/sound.inc
alignb 8
snd_vars: resb 0
snderr: resd 1                  ; why the last call failed: SE_ in t2.inc. The first reason stays
sndsts: resd 1                  ; the T2's status with it, or 0
sndst: resd 1                   ; SS_: 0 not begun, 1 up, 2 playing, 3 recording, 4 off, 5 dead
%ifndef ARM
sndgap: resd 1                  ; the longest time between two times written for the T2, microseconds
; the transport (t2.inc)
t2mem: resq 1                   ; the block of 46 pages: for us, and as the T2 sees it
t2dma: resq 1
sndbk: resq 1                   ; the microphone's ring: for us, for the T2, its size
sndbd: resq 1
sndbs: resq 1
t2chp: resq 1                   ; the shared way (17): the firmware's channel protocol
t2mkhi: resd 1                  ; the mark's bits 3, 4 and 8-11
t2tag: resd 1                   ; number of the last tag
lk_why: resd 1                  ; the look: a bit for each reason
lk_cfg: resd 2*64               ; configuration of functions 1 and 3
lk_t: resd 8
t2way: resb 1                   ; 0 not chosen, 1 the own way, 2 the shared one
alignb 8
t2new: resb 0                   ; from here on: all zero when a session of the shared way begins (tc_begin)
t2end: resq 1                   ; snd_off's time is over then, 0: no limit
t2last: resq 1                  ; when the time was last written, 0: never
t2cn: resq 1                    ; the completion being looked at: bytes, queue, element, status
t2cq: resd 1
t2cx: resd 1
t2cs: resd 1
t2ci: resd 2                    ; next element of completion queues 0 and 2
t2h: resd 3                     ; submission queues 1, 3, 4: the element that comes back next,
t2t: resd 3                     ; and the next to fill
t2ob: resd 1                    ; the next buffer to send from
t2inb: resd 21                  ; which buffer each element of queue 4 offers
t2cst: resd 1                   ; the last command's status
t2want: resd 1                  ; the tag and number of the response we wait for, 0: none
t2wnum: resd 1
t2rst: resd 1                   ; its status and length
t2rpn: resd 1
t2rxn: resd 1                   ; length of the message in t2rx
t2aliv: resd 1                  ; ALIVE has come so often
t2odd: resd 1                   ; messages that were nothing we know
t2lost: resd 1                  ; elements that came back with a status
t2chg: resd 1                   ; PROPERTY_CHANGED
t2tab: resd 1                   ; the buffer table in the shared memory
t2spk: resd 1                   ; the speaker's ring there, and its size: 0 until all of it is as it should be
t2spkn: resd 1
t2mic: resd 1                   ; the microphone's entry in the table, 0: none
t2ph: resd 1                    ; tags still to be answered
t2pt: resd 1
t2pend: resd 128
t2c1: resd 1                    ; command registers of functions 1 and 3 as we found them, and bit 16;
t2c3: resd 1                    ; 0: not changed
t2ses: resb 1                   ; 0 no session, 1 begun, 3 stop value written, 2 over
t2putb: resb 1                  ; bits of the command registers may be cleared
t2clr: resb 1                   ; an earlier owner's input streams may be cleared
t2wrt: resb 1                   ; writing is allowed at all
t2dyg: resb 1                   ; the session is being ended
t2q0: resb 1                    ; queues 0 and 1 are there; queues 2, 3 and 4
t2q2: resb 1
t2cdn: resb 1                   ; the command is done
t2got: resb 1                   ; the response is there
t2rdb: resb 1                   ; receive buffers offered, the doorbell not rung
t2owe: resb 1                   ; we owe an ALIVE
t2clos: resb 1                  ; closing: nothing is sent or offered any more
t2tabk: resb 1                  ; t2tab is checked
t2micw: resb 1                  ; the microphone's entry may be written
t2acc: resb 1                   ; the T2 was told that it has access
t2unan: resb 1                  ; a message of the end was not answered
t2try: resb 1                   ; the T2 refused access. 1: a silent run went well all the same; 2: it runs, but says no time
t2bmup: resb 1                  ; function 3 masters the bus for the whole session (20)
alignb 4
t2four: resd 1                  ; messages 4 since the last START_IO, and the last of them
t2fmsg: resb 48
t2ftm:  resq 4                  ; when the first of them came, ns after START_IO was sent, and the frame in each
t2ffr:  resq 4
t2deny: resd 1                  ; the status with which it refused access twice, 0: it did not
; the shared way (t2chan.inc). Of three: not used, out, in
tcstop: resb 1                  ; not one more call to the firmware's channel until the Mac restarts. Also set during each
                                ; call: if that is cut off, it stays so
t2bmok: resb 1                  ; function 3 may master the bus: a recording
alignb 8
tcq: resq 3                     ; the firmware's queues, 0: not there; the first is where a new one is put
tcns: resd 3                    ; submissions since a queue was made
tcnr: resd 3                    ; and how many came back
tctpl: resq 1                   ; the level to go back to
tct0: resq 1                    ; when the firmware was given a command, and when it came back
tct1: resq 1
tctok: resq 1                   ; what poll says: token, status, bytes, result
tcst: resq 1
tcby: resq 1
tcres: resq 1
tcemp: resq 1                   ; just before the last time nothing had come in
tcpol: resq 1                   ; when snd_poll last looked
tchost: resq 1                  ; message 4, the first of the last run: the T2's time in it, and ours when it came
tcrcv: resq 1
tcms: resd 6                    ; milliseconds: open out, in, flush out, in, close out, in; -1: not done
alignb 8
t2cb: resb 64                   ; the command being made
t2ab: resb 32                   ; the answer or ALIVE being made
t2tx: resb 64                   ; the message being made
t2rx: resb 4096                 ; the message that came: our own copy
t2rp: resb 4096                 ; the response we waited for
; audio (sound.inc)
sndpk: resd 1                   ; the last recording's level before amplification: peak, mean
sndrms: resd 1
sndnd: resd 1                   ; devices found
sndspk: resd 1                  ; which of them is the speaker, the microphone; -1: none
sndmic: resd 1
sndspe: resd 1                  ; why the speaker cannot be used, 0: it can
sndrng: resd 1                  ; the ring of the running device, frames
sndlat: resd 1                  ; its latency
sndrd: resb 1                   ; the clock below is set
sndhld: resb 1                  ; a first message 4 without "restarted" waits for the next to confirm it (20)
sndpst: resb 1                  ; the T2 wrote behind the microphone's ring
sndrun: resb 1                  ; the loop is past its beginning
sndbeg: resb 1                  ; the microphone was, or may have been, started and not surely stopped
sndhlt: resb 1                  ; STOP_IO was sent, and not answered as it should be
sndfch: resb 1                  ; the T2 says that the format of [sndfdv] changed
alignb 8
sndfdv: resq 1                  ; the device whose format was read last, for use now
sndio: resq 1                   ; the number of the device that runs, 0: none
sndhtm: resq 1                  ; that message: when it came, and its frame
sndhfr: resq 1
sndt0: resq 1                   ; when START_IO was sent
sndthn: resq 1                  ; the clock: at this time (ns)
sndthf: resq 1                  ; the device was at this frame
sndtbs: resq 1                  ; the frame we count from
sndter: resd 1                  ; what was wrong with a later message, 0: nothing
alignb 8
sndz: resq 1                    ; the ring is zero but for the frames from here
sndw: resq 1                    ; to here
sndn: resq 1                    ; frames to play or record, and done
sndi: resq 1
sndsrc: resq 1
sndbn: resd 1                   ; bytes a frame there
sndfk: resd 1                   ; its samples' kind, bytes of one, channels
sndfb: resd 1
sndfc: resd 1
sndsq: resq 1                   ; sums for the level
sndmx: resq 1
sndflt: resq 16                 ; the filters' memory
sndmxo: resd 1
sndmxn: resd 1
snddv: resb 20*SD_SIZE
alignb 8
t2newe: resb 0
alignb 16
stmfx:  resb 512                ; sound for programs (stream.inc): the program's xmm registers meanwhile
stmrd:  resq 1                  ; frames taken out of [stmbuf] and put in, since it began
stmwr:  resq 1
stmend: resq 1                  ; behind the last frame of the program's in the ring
sndoff: resq 1                  ; when the last STOP_IO was answered
stmgap: resd 1                  ; how often there was no turn in time
sndstm: resb 1                  ; 1 a program's stream runs, 2 it has to end
stmno:  resb 1                  ; this program gets none
%endif
alignb 8
snd_vend:
%ifndef ARM
stmbuf: resb 32768*4            ; STM_N frames
%ifndef T2SIM                   ; the machine itself
t2pio: resq 3                   ; functions 0, 1, 3: PciIo, handle, and as t2_alloc got it
t2hnd: resq 3
t2bar: resq 4                   ; addresses of places 12h, 14h, 32h, 34h
t2loc: resq 4
t2lc2: resq 4
t2cfg: resq 1
t2mp: resq 1
t2ap: resq 2*4                  ; allocations: address, pages, mapping, PciIo
t2aq: resq 4
t2tmp: resq 1
t2hb: resq 1
t2hn: resq 1
t2if: resq 1
t2ei: resq 1
t2en: resq 1
t2path: resq 1                  ; function 1's device path, its length
t2pln: resq 1
t2mkp: resq 1                   ; the mark for later copies of fumeos, 0: not known; its handle
t2mkh: resq 1
snd_on: resq 1                  ; the sign is up
%endif
%endif
