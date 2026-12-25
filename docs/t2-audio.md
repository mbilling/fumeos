# Sound through the T2: specification

Speaker output and microphone input on Intel Macs with Apple's T2 chip, for fumeos on PC. It is meant to be enough
to write the driver without having seen the Linux source, and enough for somebody else to write a simulated T2.

**Nothing here has run on a Mac.** The user's Mac is believed to be a MacBookPro16,1; nobody has confirmed it.
**The first result on it is a refusal**: the firmware uses the same channel for the built-in keyboard (section 8), and
fumeos does not take the channel away from it. Section 17 is a second way in, beside the keyboard, written and tried with a simulator only; sections
3, 4 and 7 describe the own way, for a Mac whose firmware leaves the channel alone.

Every fact has a mark:

| Mark | Meaning |
| --- | --- |
| S | read in the source code of a Linux driver, by the author of this document. It says what Linux does, not what Apple promises |
| R | reported by somebody else: a posted log, a measurement, disassembly notes |
| I | inferred. Reasonable, not shown by any source |
| U | unknown |
| D | not a fact about the T2 but a decision for fumeos |

A mark in a heading or before a table holds for all of it unless a line says otherwise. All numbers are little-endian,
all offsets are bytes, hex has an `h`. A frame is one sample for every channel.

Contents: 1 sources, 2 PCI, 3 mailbox and time, 4 queues, 5 audio messages, 6 shared memory, 7 sequences and clock,
8 sharing with the firmware, 9 stages, 10 safety, 11 the driver, 12 the test seam, 13 the simulated T2,
14 changes elsewhere, 15 not known, 16 what was corrected, 17 the shared way in.

## 1. Sources and licence

| Tag | Source | Licence |
| --- | --- | --- |
| OLD | github.com/kekrby/apple-bce, `master`: mailbox, queue, queue_dma, apple_bce, audio/*. By MrARM and others | module licence "GPL"; no licence file at the root |
| NEW | github.com/AdityaGarg8/t2bce and github.com/pierolenzo/t2bce, `main`: the 2026 rewrite by André Eikmeyer and others. Files compared: core, queue, pcm and protocol are the same in both, only audio.c differs; the pierolenzo copy was read | "GPL"; no licence file at the root |
| BA | github.com/macintog/t2-platform-research: notes from disassembling bridgeOS and macOS | MIT |
| HW | linux-hardware.org probe 40c080965e, a MacBookPro16,1, `lspci` | - |
| LOG | log in github.com/t2linux/fedora-iso issue 26, a MacBookPro15,1 | - |
| OFF | github.com/t2linux/kernel issue 38, a MacBookPro15,1 | - |
| MIC | github.com/deqrocks/t2bce pull request 6, a MacBookPro16,4 | - |
| LDSP | github.com/lemmyg/t2-apple-audio-dsp, branches `speakers_161` and `mic` | MIT |
| KDSP | github.com/kaiT2en/KaiT2en-Fedora, `dsp/` | GPL-3.0-or-later with additional terms |
| FW | the firmware of the user's MacBook Pro: its driver of the T2's channel and the two loaded drivers that use it, disassembled. Read for facts only; nothing of them is in this tree | Apple's, proprietary |
| UCM | sound profiles in kekrby/t2-better-audio and in NEW | not checked |

The March 2025 posting of OLD to the kernel list carries GPL-2.0+ (R). fumeos is MIT: no code, comments, filter
coefficients or curves were taken from the GPL sources, only facts, in our own words and tables. Keep it so. Whoever
writes the driver works from this document, not from those sources.

## 2. PCI

One device with four functions, vendor 106Bh. Find each by its id, never by its address (I). They belong
together only if bus and device are the same: check it (D).

| Function | Device | What it is | fumeos |
| --- | --- | --- | --- |
| 0 | 2005h | the Mac's internal SSD | configuration offsets 0 and 4 are read. **Nothing is ever written; its memory is never touched** |
| 1 | 1801h | the bridge ("BCE"): mailbox, queues | used |
| 2 | 1802h | Secure Enclave | **never touched by the sound code, not even its configuration**: functions are looked for by place first (GetLocation, which does not ask the device, I), and an id is read only from functions 0, 1 and 3. `bcm.inc` reads the id of every PCI function when it looks for the Wi-Fi chip, so also of this one |
| 3 | 1803h | audio: shared memory | used |

Ids and roles: S for 1 and 3, R (HW) for 0 and 2. Each function has three 64-bit prefetchable windows (R, HW):

| Register | Configuration | Size | Function 1 | Function 3 |
| --- | --- | --- | --- | --- |
| BAR0 | 10h, 14h | 4 MiB | U, not used by Linux | shared memory and output rings (S) |
| BAR2 | 18h, 1Ch | 512 KiB | doorbells (S) | U, not used by Linux |
| BAR4 | 20h, 24h | 64 KiB | mailbox, time (S) | five words at C000h (S) |

- UEFI's PciIo counts a 64-bit window once, so its BarIndex is 1 and 2 where the table says 2 and 4
  (R, FW: that is how the firmware reaches doorbells and mailbox). Avoid the question as `bcm.inc` does: read the address from configuration, clear the low 4 bits,
  use memory directly. The low half must have bits 2:1 = 10b; an address of 0 means the firmware gave none: refuse (D).
- 32-bit accesses, aligned, only (S for the registers, D for the shared memory).
- Command register: configuration 04h, bit 1 = memory decoding, bit 2 = bus master. Function 1 needs both, function 3
  gets both in Linux (S). LOG shows function 3 with decoding **off** when Linux arrived (R).
  Write 04h as **16 bits**: the upper half of that dword is the status register, whose bits clear when written with 1 (D).
- **Function 0 must be a bus master, or the T2 accepts no DMA for function 1** (S, both drivers say so). Check bit 2; if
  it is off, refuse. Never set it (D).
- DMA addresses: Linux allows 37 bits for function 1 (S) and does not set a width for function 3, which means 32 bits in
  Linux. fumeos uses memory below 4 GiB for everything (D).
- Which function's PciIo maps what: queue rings and messages function 1 (S), the microphone ring function 3 (S: Linux
  allocates it there). It matters when an IOMMU translates. Which requester id the T2 really uses is U on the host side;
  inside the T2 each function has its own DMA stream (R, BA).
- All four functions have a power management capability (at 40h, state D0) and an MSI capability (at 50h) in HW (R). One that lacks it is
  not what we know (D).
- Alignment: no source states a rule (U). Page-align every buffer (D).
- Interrupts: Linux uses MSI vector 0 for the mailbox and 4 for completions, and refuses fewer than 5 (S). Function
  3's are not used (S). Everything they announce also stands in a register or in memory, so polling should do (I).
  Whether the T2 writes completions with MSI off is U.

## 3. Mailbox and time: function 1, BAR4

### 3.1 Registers (S)

| Offset | Access | Meaning |
| --- | --- | --- |
| 108h | read | bits 20-23: replies waiting. Other bits U: ignore them |
| 810h, 814h, 818h, 81Ch | read in this order | one reply: low half, high half, two words to ignore. **Takes the reply away** |
| 820h, 824h, 828h, 82Ch | write in this order | one message: low half, high half, 0, 0 |
| C008h | read, write | time, **low** half |
| C000h | read, write | time, **high** half |

That the fourth access is the one that sends or takes is I. Always do all four, in order.

### 3.2 Messages (S)

64 bits: type in bits 58-63, value in bits 0-57.

| Message | Written as | Expected reply |
| --- | --- | --- |
| version | 30000000_00020001h (type 0Ch, value 20001h) | type 0Ch; the value is the T2's version |
| register completion queue 0 | 20000000_00000000h + address of a configuration block (type 08h) | type 0Bh; value not examined |
| register submission queue 1 | 1C000000_00000000h + address (type 07h) | type 0Bh |

Types 14h to 1Bh are for sleep. fumeos has none and never sends them (D). The firmware's driver sends 16h at ExitBootServices, and begins with types 9 and 0Ah in place of 0Ch (R, FW). There is no message for an error: another type or
silence is the error (S).

One at a time: before sending the count must be 0; write; poll 108h; when the count is not 0 read that many replies and use
the last. Linux waits 200 ms (OLD) or 1000 ms (NEW) (S). fumeos waits 1000 ms, polling every 100 us, and treats a timeout as
the end of the session, because a late reply would be taken for the next one (D).

Version: OLD wants exactly 20001h, NEW also accepts lower (S). fumeos wants 20001h, otherwise it prints it and stops (D).

### 3.3 Time (S unless marked)

The T2 is told the host's clock in nanoseconds, 64 bits, low half first.

| Write | C008h | then C000h |
| --- | --- | --- |
| start, once, before the version message | FFFFFFFCh | FFFFFFFFh |
| the time, again and again | low half | high half |
| stop | FFFFFFFEh | FFFFFFFFh |

- Linux reads C000h once before the start, and C008h before each time (S). Do the same.
- Period: 150 ms (OLD); 125 ms and up to 200 ms more (NEW). fumeos: at every poll if 100 ms have passed (D).
- The clock must run evenly and not jump; NEW says the T2 converts its audio timestamps to it. fumeos uses the TSC (D).
- What a gap does is U. NEW says only that the start value is expected before the rest. Keep the longest gap in
  [sndgap] and show it with /sound (D).

## 4. Queues

Completion queues (CQ) are written by the T2, submission queues (SQ) by the host. Both are rings in host memory. Numbers
0-255, one space for both kinds: 0 = CQ for commands, 1 = SQ for commands, the others chosen by the host (S).
fumeos uses 2 = audio CQ, 3 = audio out, 4 = audio in, as Linux would without virtual USB (D).

### 4.1 Configuration block, 24 bytes (S)

Its address goes into the mailbox message. Linux releases it after the reply.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 2 | queue number |
| 2 | 2 | number of elements |
| 4 | 2 | for a CQ: interrupt vector, 0. For an SQ: the number of its CQ |
| 6 | 2 | 0 |
| 8 | 8 | address of the ring |
| 16 | 8 | its length in bytes |

### 4.2 Completion, 24 bytes (S)

In a session of version 20001h. The firmware's older one has 32 bytes (17.1).

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 8 | result, for commands; Linux reads it and does not use it |
| 8 | 8 | bytes transferred |
| 16 | 2 | number of the SQ |
| 18 | 2 | index of the finished element in that SQ |
| 20 | 2 | status: 0 success, 1 error, 2 aborted, 3 no space, 4 overrun |
| 22 | 2 | flags: bit 15 = there is something here. Others U |

For queues other than 0 and 1 Linux never looks at the status: the audio code of OLD and NEW counts every completion as good and uses
what is in the buffer (S). So nobody would have noticed if the T2 reported errors there (I). fumeos ends the session (SE_CMD, the status in
[sndsts]) on any status but 0 in queue 3 or 4, unless it is closing: a message may be lost or cut off (D). The byte count of a completion for
queue 3 is ignored, as in Linux; one above 4096 for queue 4 ends the session (SE_BAD) (D).

The T2 sets bit 15, **the host clears the flags** after reading. There is no phase bit. Rings start zeroed.

### 4.3 Submission, 32 bytes: every SQ but number 1 (S)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 8 | length |
| 8 | 8 | address |
| 16 | 8 | 0 |
| 24 | 8 | 0 |

The last two are for lists of segments. Do not use lists: NEW notes that chained ones caused a fatal processor error.
On an SQ towards the host an element offers an empty buffer, and the completion says how much was put in it.

### 4.4 Doorbells: function 1, BAR2 (S)

32-bit register at `44000h + 4 * queue number`. For an SQ write the new tail (index after the last element filled); for a CQ
the new read index, after the flags were cleared. Plain indices, 0 to count-1, no wrap bit. A memory fence (`mfence`) comes before.

### 4.5 Bookkeeping (S unless marked)

- SQ: tail and head start at 0. At most count-1 elements may be outstanding.
- CQ: index starts at 0. While bit 15 is set at the index: fence, copy the element, set its flags to 0, advance. Afterwards
  one doorbell for the CQ.
- Completions of one SQ come in order: the index must be the next one expected. OLD says a mismatch probably makes it
  unusable. fumeos: end of the session (D). So is a completion for an SQ that does not exist (D).

### 4.6 Command queue (S)

CQ 0: 32 elements of 24 bytes = 768. SQ 1: 32 elements of **64** bytes = 2048. All other queues are registered with a command in SQ 1.
Clear all 64 bytes first (D).

Register, 20h:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 2 | 20h |
| 2 | 2 | flags: bit 0 = data goes from host to T2, bit 1 = it has a name |
| 4 | 2 | queue number |
| 6 | 2 | 0 |
| 8 | 2 | number of elements |
| 10 | 2 | for a CQ: vector, 0. For an SQ: the number of its CQ |
| 12 | 2 | 0 |
| 14 | 2 | length of the name, at most 32 |
| 16 | 32 | the name, ASCII, zeros after it. With 32 characters there is no zero |
| 48 | 8 | address of the ring |
| 56 | 8 | its length in bytes |

Unregister, 30h, and flush, 40h: offset 0 the code (2 bytes), 2 zero (2), 4 the queue number (2).

The answer is a completion in CQ 0 for SQ 1; status 0 = done. OLD waits for ever, NEW 5 s; fumeos 5 s, then the session is over (D).

| Queue | Number | Elements | Flags | Name |
| --- | --- | --- | --- | --- |
| audio CQ | 2 | 128 | 0 | none, length 0 |
| audio out | 3 | 21 | 3 | `com.apple.BridgeAudio.IntelToARM` |
| audio in | 4 | 21 | 2 | `com.apple.BridgeAudio.ARMToIntel` |

Both names are exactly 32 characters. Register in this order, then offer all 20 receive buffers with one doorbell, before the
first message is sent. That the T2's audio service finds its queues by name is I.

Flush makes the T2 give back what is outstanding; NEW then waits up to 5 s until all of it is back. That it comes back with
status 2 is I. No command to unregister queues 0 and 1 is known.

## 5. Audio messages

One message is one submission from a buffer of 4096 bytes. Outgoing: 20 buffers, used in turn, the submission carries the exact
length. Incoming: 20 buffers, offered with 4096; the completion's byte count is the message's length. After handling one, offer its
buffer again (S).

### 5.1 Header (S)

Packed, so later fields are not aligned.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | tag |
| 4 | 1 | 1 command, 2 response, 3 notification |
| 5 | 8 | device number, or 0 |
| 13 | 4 | message number |
| 17 | 4 | status; the host writes 0. Linux never looks at the T2's |
| 21 | - | payload |

- Tag: `S` and three digits, 001 to 999, then 000. Notifications we send take one too. A response has the tag of its command.
- A command from the T2 is answered with **its** tag, copied unread.
- Linux drops commands and notifications shorter than 29 bytes; so all known ones are at least that long (I). It logs one shorter than the header
  and goes on (S). fumeos ends the session on less than 21 bytes (SE_BAD), but answers every message 4 of 21 or more and uses it from 45 on (D).
- Each command waits 500 ms for its response; no second try. A late response is recognised by its tag and dropped.
- What the status values mean is U. fumeos prints one that is not 0 and treats it as failure for START_IO, SET_REMOTE_ACCESS (but see 20) and
  SET_INPUT_STREAM_ADDRESS_RANGES (D), and STOP_IO (11.4). Other responses are used as they are: what is in them is checked anyway (D).

### 5.2 Messages (S)

Offsets from the start of the message. "Device" = the header's device number.

| No. | From | Name | Payload | Length |
| --- | --- | --- | --- | --- |
| 0 / 1 | host / T2 | START_IO, device / response | - | 21 / at least 21 |
| 2 / 3 | host / T2 | STOP_IO, device / response | - | 21 / at least 21 |
| **4** | **T2, command** | UPDATE_TIMESTAMP, device | 21: host time, 8. 29: restarted, 8 (0 or 1). 37: sample time, 8, a 64-bit float counting frames | 45 |
| **34** | host, response | answer to 4, device 0 | - | 21 |
| 7 / 8 | host / T2 | GET_PROPERTY, device / response | 21: object, 8. 29: element, 4. 33: scope, 4. 37: selector, 4. 41: length, 8. 49: data. In the question the length and data are those of a qualifier: 0, none | 49 / 49+n |
| 9 / 10 | host / T2 | SET_PROPERTY | **never sent** (D); no Linux driver sends it either | - |
| 11 / 12 | host / T2 | PROPERTY_LISTENER, device / response | 21: object. 29: element. 33: scope. 37: selector | 41 / 41 |
| 13 | T2, notification | PROPERTY_CHANGED, device | as 11. The new value is not in it | at least 41 |
| 18 / 19 | host / T2 | SET_INPUT_STREAM_ADDRESS_RANGES, device / response | - | 21 / at least 21 |
| 24 / 25 | host / T2 | GET_INPUT_STREAM_LIST, device / response | response 21: count, 8. 29: numbers, 8 each | 21 / 29+8n |
| 26 / 27 | host / T2 | GET_OUTPUT_STREAM_LIST | as 24 | 21 / 29+8n |
| 32 / 33 | host / T2 | SET_REMOTE_ACCESS, device 0 / response | 21: 8 bytes, 0 = off, 2 = on | 29 / at least 21 |
| 100 | both, notification | ALIVE, device 0 | 21: 1, 4 bytes. 25: 3, 4 bytes (as the host sends it) | 29 |
| 101 / 102 | host / T2 | GET_DEVICE_LIST, device 0 / response | response as 25 | 21 / 29+8n |
| 104 | T2, notification | BOOT | U | at least 29 (I) |

The order is element, **scope, selector**. BA gives 45 bytes and the same three fields for message 4, independently of NEW.
Other numbers are U: count them and go on.
Check every count and length against the number of bytes received before using it (D; Linux mostly does not).

Two examples, worked out from the tables, not captured. ALIVE with tag S001:

    53 30 30 31  03  00 00 00 00 00 00 00 00  64 00 00 00  00 00 00 00  01 00 00 00  03 00 00 00

The name of device 39h, tag S002:

    53 30 30 32  01  39 00 00 00 00 00 00 00  07 00 00 00  00 00 00 00
    39 00 00 00 00 00 00 00  00 00 00 00  62 6F 6C 67  20 64 69 75  00 00 00 00 00 00 00 00

### 5.3 What we owe the T2 (S)

| Message | Duty |
| --- | --- |
| 4 | always answer with 34, also for another device, after STOP_IO, and when its content makes no sense |
| 104 | send ALIVE again |
| 100 | none; it can come more than once |
| 13 | none; read the property again, outside the loop that receives. fumeos: `pft ` is read again before every START_IO, with the speaker's ring; if message 13 announces a new `pft ` of the device in use, SE_FORMAT and stop (D) |

### 5.4 Properties (S)

Codes are four letters read as a big-endian number, stored little-endian. Element 0.

| Code | Number | Object | Scope | Data |
| --- | --- | --- | --- | --- |
| `uid ` name | 75696420h | device | `glob` 676C6F62h | text, at most 128. Whether a zero at its end is counted is U; the Linux drivers would not notice. fumeos cuts at the first zero (D) |
| `ltnc` latency | 6C746E63h | device | `inpt` 696E7074h and `outp` 6F757470h | 4 bytes, frames |
| `ltnc` latency | 6C746E63h | stream | `glob` | 4 bytes, frames |
| `saft` safety offset (NEW) | 73616674h | device | `inpt`, `outp` | 4 bytes, frames |
| `pft ` format | 70667420h | stream | `glob` | 40 bytes, below |
| `jack` plugged | 6A61636Bh | device | `outp` | 4 bytes, not 0 = plugged |

`deav` and `bcvl` exist in the sources and are used by none: volume and switches, perhaps. **Never write them** (D).
A failed `ltnc` or `saft` counts as 0, as in Linux (S). A failed `uid ` or stream list: skip the device.
"Failed" means: the length in it is more than arrived, the stream list has fewer numbers than it says, the name is empty or longer than 128 (D).
No response at all ends the session. A device list with fewer numbers than it says ends it too (SE_BAD); of more than 20 the first 20 are used (D).

Format, 40 bytes:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 8 | rate, 64-bit float |
| 8 | 4 | `lpcm` = 6C70636Dh |
| 12 | 4 | flags: 1 float, 2 big-endian, 4 signed, 8 packed, 16 aligned high, 32 not interleaved, 64 not mixable |
| 16 | 4 | bytes per packet |
| 20 | 4 | frames per packet |
| 24 | 4 | bytes per frame |
| 28 | 4 | channels |
| 32 | 4 | bits per channel |
| 36 | 4 | reserved |

### 5.5 Devices

Numbers and order are the T2's: never fixed in code (I). LOG had 21h Digital Mic, 25h Codec Output, 39h Speaker, 3Fh Bridge Loopback,
44h Codec Input (R).

| Name | What | Channels on a 16,1 (R: UCM, LDSP, KDSP) |
| --- | --- | --- |
| `Speaker` | built-in speakers | 6 |
| `Digital Mic` | built-in microphones | 3 |
| `Codec Output` | headphones | 2 |
| `Codec Input` | microphone of a headset | 1 |
| `Bridge Loopback` | leave alone; NEW never registers its input | U |

Speaker format: UCM opens it as S24_LE at 48000 (R), that is a signed 24-bit number in the low three bytes of four (S: how Linux maps flags to
that name: signed set; float, big-endian, packed and aligned high clear). So 24 bytes per frame.
That a format changes while up has not been seen (U).
**The microphone's sample format is U.** The formats this Mac reports decide, not this table.

## 6. Shared memory: function 3

### 6.1 Words at BAR4 + C000h (S)

| Offset | Meaning |
| --- | --- |
| C000h | version, must be 3 or more |
| C004h | must be 19870423h |
| C008h | offset of the buffer table inside BAR0. Check: aligned to 4, offset + ED680h within the window (D) |
| C010h | mark for sleep; fumeos leaves it alone |

Linux reads them after the devices were listed. Whether they are right earlier is U. The host writes only C010h (R, BA).

### 6.2 Buffer table (S; sizes recomputed: 972,416 = ED680h bytes)

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | version; LOG: 3 |
| 4 | 4 | 19870423h |
| 8 | 4 | flags, U |
| 12 | 1 | number of devices, then 3 bytes of padding |
| 16 + d * 48620 | 48620 | device d, 0 to 19 |

| Device offset | Size | Field |
| --- | --- | --- |
| 0 | 128 | name |
| 128 | 1 | number of input streams |
| 129 | 1 | number of output streams, then 2 bytes of padding |
| 132 + s * 4836 | 4836 | input stream s, 0 to 4 |
| 24312 + s * 4836 | 4836 | output stream s, 0 to 4 |
| 48492 | 128 | filler |

| Stream offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | number of buffers, then 3 bytes of padding. Linux supports 1; LOG shows 1 |
| 4 + b * 48 | 8 | buffer b: address |
| 12 + b * 48 | 8 | buffer b: size in bytes |
| 20 + b * 48 | 32 | unused |
| 4804 | 32 | filler |

The 8-byte fields are aligned only to 4: use two 32-bit accesses. Bytes are changed by reading and writing the whole dword (D).

The name may have rubbish after its end: NEW compares only as far as the name learned from `uid ` and then writes the clean name back (S).
fumeos: the first bytes equal the uid, and the next byte (if the uid is shorter than 128) is not a letter, digit or space (D). It does not write names of devices
that are already there (D).

### 6.3 Rings (S)

| | Output | Input |
| --- | --- | --- |
| Memory | the T2's, in BAR0 | ours |
| Who fills in the entry | the T2 | we |
| The address field | offset from the start of **BAR0**, not of the table | DMA address |
| Size | read it; 16640 frames (346.7 ms) in Linux reports (R) | 16640 frames * bytes per packet |

One ring, samples interleaved. No descriptors, no position register, no command per block: what is written in the output ring is played
when the T2 gets there, **again and again** if nobody changes it. It does not notice an underrun: NEW exists partly to zero the ring for that.

## 7. Sequences and clock

### 7.1 Up

Steps 1-3 and the refusals are D; the order of 4-15 is S unless marked. A step that fails ends the session (11.4).

1. Look (section 9, stage 1) again. Only the verdict FREE goes on.
2. Function 0: bus master set, otherwise refuse. Function 1 in power state D0, otherwise refuse.
3. Allocate and zero everything of 11.3 before anything is written to the T2.
4. Function 1: decoding and bus master on. If decoding was off, do the reads of the look (9.1, step 4) now, and refuse if they do not say FREE; the command register is then put back. Leave the mark "begun" (7.6).
5. Read C000h, write the start value (3.3). The time from now on.
6. Version message.
7. Register CQ 0, then SQ 1, by mailbox.
8. Register queues 2, 3, 4 by command. Offer 20 receive buffers.
9. Function 3: decoding and bus master on. (Linux does this before 8; it should not matter, I.)
10. Send ALIVE. Wait 500 ms for ALIVE from the T2. LOG: BOOT came first, then ALIVE twice, since BOOT makes us send again (R).
11. GET_DEVICE_LIST. For each of at most 20 devices: `uid `, `ltnc` and `saft` both ways, both stream lists, for each stream `pft ` and `ltnc`.
12. Read 6.1 and the table, match the names. Print every device: name, number, streams, format in full, latencies, ring address and size.
13. Check the speaker against 10.2. If it is not as expected, or 6.1 or the table makes no sense (SE_BAD, for recording as well), say so; the session stays up without output.
14. **Input streams of an earlier owner**: if any entry of the table has a number of input streams, or a buffer, address or size in input stream 0, that is
    not 0: SET_REMOTE_ACCESS 0 (D), then set these to 0. An address left there points into memory that may be anybody's now. NEW sets the same fields to 0 for all entries when it starts and when it
    wakes, without turning access off first (S). Whether the T2 keeps the table over a restart of the Mac, and whether it would write there without START_IO, is U.
15. Zero the speaker's ring, once, all of it (D). SET_REMOTE_ACCESS 2, but not if 6.1 or the table made no sense: then nothing will run, and its input streams could not be checked (D).

Linux registers all inputs before 15. fumeos does not at this stage, so that the T2 has no address to write samples to. That the T2 allows
output without them is I.
Linux starts virtual USB before audio. Nothing read says that audio needs it (I).

### 7.2 What the T2 says about time

Message 4 says: at `host time` (our clock, ns) the device was at frame `sample time`.

- NEW treats it as sent once per pass of the ring, `sample time` growing by the ring's length (S). MIC says one per
  recording (R). fumeos needs one and uses more if they come (D).
- `sample time` must be a whole number, not negative; NEW ignores the message otherwise, but answers it (S).
- `restarted` = 1 with `sample time` 0 marks a new timeline (S). **On the first message of a run that is normal**. Later in a run
  it is a fault: `restarted` is 1 and the last sample time was not 0, or the sample time is smaller than the last.
- It can arrive before the response to START_IO (S), and one of the run before can arrive during START_IO: ignore a host time earlier than
  our sending of START_IO (S).
- NEW: host time is normally 1 to 3 ms before we receive the message. If it is later than the receipt, or earlier by more than one ring, use the time
  of receipt instead (S).
- By a remark in NEW, the reading is some 30 ms old when the first message arrives (S). It is not clear
  whether the counted position includes them. So the true position is known only to within that (I), which is why there are two:

`P = sample + (now - host) * 48000 / 10^9 - base`, with base = the first sample time, rounded down to a multiple of the ring's length R (S).

| For | Use (D) |
| --- | --- |
| "certainly played" | P_lo = P - 480 |
| "perhaps already played" | P_hi = P + 2880 (60 ms: the 30 above and a late poll) |

Whether the device has overtaken us (SE_LATE) is decided with the old clock **before** a new message moves it. After a long stall both would fit,
and SE_LATE is the true reason (D).

A new message moves host and sample; if P jumps by more than 1920 frames, stop: SE_CLOCK (D).
Index in the ring = position mod R. The conversion must not overflow: (now - host) is below 11 s in this version.

### 7.3 Playing (D, but for the messages)

W = next frame to write, Z = frames before it are zeroed again.

1. The ring is all zeros. t0 = now. START_IO, Speaker. While waiting for the response keep answering. A status in it: STOP_IO all the same, since
   nobody knows whether it runs.
2. Wait for the first valid message 4, at most 500 ms after the response: SE_NOTS. Silence so far.
3. W = Z = P_hi + 1440.
4. Every poll, at most 10 ms apart: receive and answer; time; then write frames while W < P_hi + 4800 and
   W < P_lo + R - 2080 (the second limit follows from the first, so no test can tell it is there; keep it); then zero from Z up to min(W, P_lo).
5. **Ran dry**: if P_hi >= W while samples are left: SE_LATE. Zero from Z to W, stop. Nothing is made up for.
6. At the end wait until P_lo > W + latency (device `outp` + stream), at most 1 s. STOP_IO. Zero from Z to W.

R must be 14400 to 65536 frames. Everything but [Z, W) is zero at any time, so after the last sample there is silence without anybody
doing anything, for nearly a whole ring. If fumeos hangs for longer than that, the last piece, at most 8160 frames (0.17 s), **repeats without end**, once in
every pass of the ring, hard cut at both ends: a known limit, bounded by the cap. Writing only 100 ms ahead keeps the piece short (it was 200 ms). Nothing is armed against it: the firmware's
watchdog could restart the Mac, but arming it has left this Mac's Wi-Fi dead (`exec.inc`), so that is the user's decision. **The ring is the T2's own memory, and the T2 may go on through a restart of the Mac
(I)**: only holding the power button is expected to end it, and even that is not proven.

### 7.4 Recording

First time in a session (order as in Linux when it wakes, S; that it works at any other time is I):

1. SET_REMOTE_ACCESS 0. Allocate the ring for function 3, zeroed.
2. Device not in the table (LOG: so for the microphone): take the entry after the last (at most 20): name with zeros after it, both stream counts 0,
   then raise the number of devices.
3. Input stream 0: address, size, number of buffers 1, then the device's number of input streams 1. `mfence`; read one word back.
4. Message 18 for the microphone. SET_REMOTE_ACCESS 2.

Then: START_IO on `Digital Mic`; wait for message 4; read frames up to P_lo - (device `inpt` latency + stream latency) (S for the latencies);
start at the first frame that is not negative, or at the newest if more than 4800 are waiting already; at every poll copy and then zero what was
read. Before copying: if P_hi + 480 > next frame to read + R, that is P - next > R - 3360, the T2 may be writing there again: SE_LATE.
Input latencies above 8000 frames: SE_BAD.
STOP_IO at the end.

After that take it back (I, no source does it alone): SET_REMOTE_ACCESS 0; address, size and both counts to 0; message 18; SET_REMOTE_ACCESS 2.
Wipe the ring. **Do not free it** in this session: that the T2 has forgotten the address is U.

### 7.5 Down

Put together from two places in NEW: its shutdown (stop, access off, stop value) and its unloading (flush, unregister). No source does all
of it in one go (I). Go on with the next step if one fails, but not after a mailbox or queue error, then only step 6.

1. STOP_IO for whatever runs. 2. SET_REMOTE_ACCESS 0. 3. Stop offering receive buffers; flush queue 3, wait (up to 5 s) until all is back; the same for 4.
4. Unregister 3, 4, 2, in this order. 5. Check that no command and no reply is outstanding. 6. Write the stop value. 7. Command registers: clear what fumeos set (bits 1 and 2), and bus
master of function 3 in any case. Linux switches bus master off when it shuts down or lets go (S: it disables the PCI device). 8. Wipe all buffers; free none whose address the T2 was given.
All of it takes 3 s at most: when they are over, steps 6 and 7 come at once (D).

**After an error** (11.4) only this: silence; if a device runs or may run, one STOP_IO and one SET_REMOTE_ACCESS 0, waiting at most 0.5 s for each answer, unless the mailbox or the queues are what failed; then 6 and 7; then the
microphone's ring is wiped. **That the stop value ends anything inside the T2 is not known** (U): a microphone that was not surely stopped may go on, and the sign stays up. But function 3 is no bus
master any more, so it cannot write into this Mac's memory by it (that is what the bit means; that the T2's audio uses no other function for it is I). What the T2 makes of refused writes is U.

The T2 goes on knowing queues 0 and 1, after an error all of them. If function 1 was a bus master before fumeos came, it stays one. So the memory is never freed, and it is allocated as RuntimeServicesData:
an operating system started from the same firmware session leaves that alone (BootServicesData it would use again).
After /sound off, /sound up refuses in this copy of fumeos (D). So does `snd_look` (SE_STATE): it would find our own stop value and call it FREE.

### 7.6 The mark (D)

`update.inc` can start a new version of fumeos from the running one, without a restart of the Mac. It begins with empty variables and finds the stop value, which looks like FREE. So each session leaves a mark in the firmware's
memory: a protocol of our own (InstallProtocolInterface, 16 bytes of RuntimeServicesData). It goes when the Mac restarts, and no variable is written.

| Mark | Meaning | The look of a later copy |
| --- | --- | --- |
| none, 2 | nothing begun; or ended in good order | the time registers decide. A second handshake after an orderly stop has been seen to work with OLD (R) |
| 1 | begun, or ended with a message unanswered | UNKNOWN |
| 3 | ended by an error | UNKNOWN |
| 7 | the same, and the microphone may still be on | UNKNOWN, and the sign goes up again. Only `/sound` does that, not the start of fumeos |

A version of fumeos from before the mark does not look for it.

## 8. Sharing with the firmware

Boot services stay alive under fumeos, so Apple's drivers do too.

| | |
| --- | --- |
| S | Under Linux the built-in keyboard exists only as USB on this channel (NEW says so in its description) |
| R | A Mac whose bridge driver mishandled a reset of that keyboard **lost power and stayed off**; without the driver, or with NEW, it did not (OFF). It happens 5 days after start |
| R | Unloading and loading OLD again worked in a running system (OFF): a second handshake after an orderly stop |
| R | FW: the firmware's driver of the channel holds function 1, did the handshake (an older version of it), owns queues 0 and 1, and offers other drivers a protocol to make queues, 8990535E-A196-4911-83A0-045DAB9F8976. The USB driver behind it, for the built-in keyboard, polls from timers |
| R | FW: neither of them ever writes the time registers. **So those do not give such a session away**: they may well look like FREE |
| I | A handshake by us would be accepted and leave the firmware's queues dead: no built-in keyboard until the Mac restarts; and the firmware would go on ringing doorbells of queues that are now ours |
| U | What the T2 does with a second owner: accept, refuse, restart, or take the Mac down |

**There is one owner of the mailbox, the command queue and the time. fumeos never becomes a second one.** If the protocol is there, the firmware is the owner.

| Way | State |
| --- | --- |
| **own**: sections 3, 4, 7 | written; only if the look says FREE, so never beside the firmware's driver |
| **shared**: queues made by the firmware's driver through its protocol, beside the keyboard's | written: section 17. Tried with the simulator only |
| Taking over (DisconnectController on function 1, then 7.1) | **forbidden**. The built-in keyboard and trackpad would be dead, and the Mac may switch itself off |
| Our queues registered by us through the firmware's command queue | no: needs its private memory, and the protocol does it |

A failing T2 can take the internal SSD with it, since all four functions share one link (R for the link, BA). The dev link's
watchdog cannot switch a Mac on that is off.

## 9. Stages on the Mac

Each is a command typed by the user, one at a time, and never the next one by itself. `up`, `test` and `rec` say what they are about to do and what can go
wrong, and ask; only `y` **pressed on the keyboard** goes on (D). `/sound` and `/sound off` do not ask.
A line that came over the dev link gets at most `/sound` and `/sound off`; the others answer "type this at the Mac". A program and the model have no way
to any of them (10.4).

Before `up`: somebody sits at the Mac, nothing is unsaved, and the power button is within reach.

### 9.1 `/sound`: look only

Writes nothing to the T2, to configuration or to memory of its functions; allocates no DMA memory.

1. Model, firmware version (SMBIOS). IOMMU on or off (`bcm_vtd`).
2. Configuration of functions 1 and 3: ids, command, status, revision, the six address registers, power state and MSI from the capability list. Function
   0: ids and command. Harmless.
3. From the firmware: who holds each PciIo of functions 1 and 3 (OpenProtocolInformation; the agent's file), every USB device and controller
   with its path, every SimpleTextInput with its path. Harmless.
4. Only if function 1 decodes memory and is in D0: 108h once; C000h and C008h four times, 300 ms apart. **Never 810h-81Ch**, that would take a reply
   from its owner; no doorbell, no BAR0, no other offset. That these three reads are harmless is I: Linux does them all the time.
   Function 3's memory is not read.
5. The verdict, with its reasons.

**Verdict and refusal rule** (D). The first line that fits counts:

| Verdict | When |
| --- | --- |
| NONE | function 0, 1 or 3 is missing, or an address register is 0 |
| BUSY | a driver holds the PciIo of function 1 **or 3** (BY_DRIVER, EXCLUSIVE or BY_CHILD_CONTROLLER), or the firmware offers the protocol 8990535E-A196-4911-83A0-045DAB9F8976, which on a MacBook Pro with a T2 belongs to its own driver of the channel |
| BUSY | any USB device, USB controller or keyboard has a path through function 1 |
| BUSY | a reply is waiting in 108h |
| BUSY | C000h or C008h changed between the four reads |
| BUSY | C000h = FFFFFFFFh and C008h = FFFFFFFCh or FFFFFFFDh: a session was started |
| UNKNOWN | function 1 does not say that it is in D0 (another state, no such capability, or a list without an end); function 0 is no bus master; a firmware call failed |
| UNKNOWN | no keyboard was found on a path elsewhere, so nobody can say how the built-in one works |
| UNKNOWN | the time registers show anything but the two values below |
| UNKNOWN | the mark of an earlier copy of fumeos says that its session did not end in good order (7.6) |
| FREE | function 1 does not decode (then 7.1 step 4 looks again), or the time is 0/0 or FFFFFFFFh/FFFFFFFEh (stopped) |

A fifth verdict, SHARED, comes with another set of reads: 17.3.

**Only FREE lets `up` go on (in the own way). There is no switch, question or option to override BUSY or UNKNOWN in this version.** `test` and `rec` need `up`.

The time registers prove little: the firmware's driver never writes them (section 8). What makes the rule safe on the Macs we know is the question for the protocol.

**The weakest point of this rule**: under Linux the built-in keyboard exists only behind the T2 (S), so a keyboard "elsewhere" is probably always a plugged-in one,
and proves nothing about the built-in one. If the firmware drove the built-in one without holding PciIo, without a device path and without that protocol, nothing
would give it away. So look **without** an external keyboard first; `/sound up` says so. If the look then says UNKNOWN for want of a
keyboard and FREE only with one plugged in, treat it as BUSY.

What can go wrong: hardly anything; a read that has an effect after all, at worst a lost key press or a keyboard that stops.

### 9.2 `/sound up`: handshake, queues, list of devices

Section 7.1. No sample is played or recorded. Its result is the list, which settles most of what is U here.

Can go wrong: the look was wrong and the built-in keyboard and trackpad die until restart; the T2 or the Mac restarts, or the Mac switches off and
stays off; the SSD disappears with it; a wrong address lets the T2 write over memory. After any failure: stop value, message, restart advised.

### 9.3 `/sound test`: a quiet tone

2 kHz sine, 250 ms, peak -40 dBFS (3277 in the 16-bit samples given to `snd_play`), on the left woofers; 500 ms silence; the same on the right. The user is told which side comes first.
Go on to it only after the list was seen to be as expected (10.2 enforces it).

Can go wrong: the tone is not quiet, because a format is not what it says: that is why everything of 10.2 must fit; the channels are other than thought (2 kHz
at this level should not hurt any of them, I); the piece repeats if fumeos hangs: hold the power button, since a restart may not be enough (7.3); and all of 9.2.

### 9.4 `/sound rec`: a few seconds of microphone

Asks, puts up the sign, records 3 s, takes the sign down, shows the level as peak and mean in dBFS **before** amplification. Then asks "play it back? (y/n)";
only `y` plays, through the same path and cap as everything. Either way the recording is then wiped. It is never stored, sent, or given to the model.

Can go wrong: **this is the riskiest step for memory**: the T2 writes into the Mac's RAM. A user of Linux reported crashes with the microphone until the
IOMMU was set up differently, and the t2linux guide asks for those options (R); the reason is U. Silence can mean a closed lid: Apple says that T2 laptops cut the microphone in
hardware then (R).

### 9.5 `/sound off`

Section 7.5. Can go wrong: the T2 does not answer; then the stop value is written and a restart advised. Whether macOS minds afterwards is U.
The same routine runs before fumeos restarts or switches off, **after** the keys of the encrypted area were wiped: an access to a chip that fails may never come back.

## 10. Safety (D)

### 10.1 One way out

All output goes: `snd_play` -> filter -> scale -> fade -> `snd_wr`. **`snd_wr` is the only routine that calls `t2_wr32`**, and there is the cap:

- A dword for the speaker's ring is limited to -838,860 .. 838,860, one tenth of the full 8,388,607: **-20 dBFS**. A constant in the code, no variable, no command.
- Channels 2 and 5 (the tweeters) are written as 0, whatever was asked.
- The ring can be written only in the state "playing" (zeros always).

`snd_wr` refuses every offset that is not in this list (SE_RANGE, session over). So does `snd_rd`, the only caller of `t2_rd32`.

| Place | Read | Write |
| --- | --- | --- |
| function 0 configuration | 0, 4 | - |
| functions 1, 3 configuration | 0-FCh | 4: may only set bits 1 and 2; clear them only in step 7 of 7.5 or when `up` refuses |
| function 1 BAR2 | - | 44000h + 4 * (0 to 4) |
| function 1 BAR4 | 108h, C000h, C008h; 810h-81Ch once the session has begun | 820h-82Ch, C000h, C008h |
| function 3 BAR0 | the table, once checked | the speaker's ring; for the microphone: its entry (name, counts, input stream 0) and the number of devices; in step 14 of 7.1 zeros into the number of input streams and input stream 0 of any entry |
| function 3 BAR4 | C000h, C004h, C008h | - |

In the shared way places 12h and 14h are closed altogether, and function 1's configuration is only read (17.8).

While looking every write is refused. Nothing exists for function 2, or for function 0's memory.

### 10.2 The speaker must be exactly this

Name `Speaker`; one output stream; one buffer; `lpcm`; rate 48000 (40E77000_00000000h); 1 frame per packet; 24 bytes per packet and per frame; 6 channels; 24 bits; flags 4 (64 may be
set too); size a multiple of 24, 14400 to 65536 frames; address aligned to 4; the ring inside BAR0 and not overlapping the table. Otherwise SE_FORMAT and no output: noise at full level is what a wrong guess would give.

| Channel | 0 | 1 | 2 | 3 | 4 | 5 |
| --- | --- | --- | --- | --- | --- | --- |
| Speaker | left woofer 1 | left woofer 2 | left tweeter | right woofer 1 | right woofer 2 | right tweeter |
| Gets | left | left | 0 | right | right | 0 |

Channels: R, twice: LDSP quotes a tuning file of macOS, KDSP treats 2 and 5 as high and 0, 1, 3, 4 as low for the 16,1. The two woofers of a side always get the same: Apple's are built
to cancel each other's force (R), so different signals would defeat that (I). Headphones are not used in this version; whether the speakers still play when some are plugged in is U.

### 10.3 Sound rules

| Rule | Value | Why |
| --- | --- | --- |
| Protection in the hardware | assume there is none | U; no source shows any. macOS limits in software (R, KDSP), and LDSP warns of permanent damage |
| High-pass | 4th order Butterworth, 300 Hz: two sections, below | low notes move the cone; also removes DC, which heats the coil unheard |
| Scale | sample * 6554 >> 8: full 16-bit scale becomes -20 dBFS | |
| Fades | 960 frames (20 ms), linear, at both ends of every sound: frame i of N times min(i, N - 1 - i, 960) / 960 | |
| Length | at most 480,000 frames (10 s) per call; the test 12,000 | bounds the heating |
| Esc | the next 960 frames fade out, then the end | |
| Error | no fade: zero what was written, STOP_IO | |

Filter coefficients, computed for this document from the usual bilinear formulas (y = b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2):

| Section | b0 = b2 | b1 | a1 | a2 |
| --- | --- | --- | --- | --- |
| 300 Hz, first | 0.964626231869 | -1.929252463739 | -1.928508485083 | 0.929996442395 |
| 300 Hz, second | 0.984818524786 | -1.969637049571 | -1.968877497386 | 0.970396601757 |
| 80 Hz, microphone | 0.992622542756 | -1.985245085512 | -1.985190657896 | 0.985299513128 |

Together the first two give -62 dB at 50 Hz, -38 at 100, -3 at 300, 0 at 2000. Double precision (SSE2), rounded once at the end. A test compares with the
same in Python, 2 units of the 24-bit result allowed.

### 10.4 Microphone

- Off by default; its ring is not even allocated before the first `/sound rec`.
- A red sign "MICROPHONE ON" drawn by fumeos in the top line, from before START_IO until STOP_IO was answered. If STOP_IO is not answered it stays, with "restart".
  A sign that could not be drawn: no recording. No light of the hardware is known (U).
- At most 5 s per call. Esc ends it.
- The ring and the driver's own copies are wiped when recording ends, also after an error, then only once function 3 can write no more (7.5); the caller wipes the recording after use.
- No service, tool or firmware function leads to it: `snd_rec` and `snd_up` are called from the command at the prompt and from nowhere else. No `sound` in
  `tools.json`. Programs do not run while a command does.
- Formats accepted, 48000, `lpcm`, 1 to 8 channels, interleaved, little-endian, 1 frame per packet: float 32; signed 16; signed 32; signed 24 packed (3 bytes); signed 24 in the low or (flag 16)
  the high three bytes of 4. The bytes per frame must fit. Anything else: SE_FORMAT, printed. The ring is made once: a later format with other bytes per frame is refused too.
- Mean of channels 0 and 1 (KDSP does so; LDSP takes 1 alone) or channel 0 if there is one; 80 Hz high-pass; times 32 (+30 dB) with limiting. The level is said to be very low: LDSP and KDSP
  add 35 to 39 dB (R); MIC speaks of normal levels (R).
- [sndpk] and [sndrms] are measured after the high-pass, before the amplification: DC would drown the rest.

## 11. The driver (D)

`src/t2.inc` (transport, the gate, the machine), `src/t2chan.inc` (the shared way) and `src/sound.inc` (look, devices, speaker, microphone, `/sound`), variables in `src/sound_bss.inc`, PC only. On ARM each routine sets SE_ARM and CF.

### 11.1 Routines

Conventions of `macros.inc`: arguments rsi, rdi, rcx; result rax; CF on failure; rbx rbp r12-r15 survive; DF clear. All run in the foreground, not from events, and
not one inside another.

| Routine | In | Out |
| --- | --- | --- |
| `snd_look` | - | rax = verdict: 0 FREE, 1 BUSY, 2 UNKNOWN, 3 NONE, 4 SHARED. CF only if it could not look. Prints |
| `snd_up` | - | CF if not up. Looks first, itself. Prints the devices |
| `snd_play` | rsi = samples, rcx = count of frames: 48 kHz, signed 16-bit, stereo | returns when played and stopped. rax = frames played (fewer after Esc) |
| `snd_rec` | rdi = room, rcx = frames, at most 240,000 | as many frames, 48 kHz signed 16-bit stereo, both sides alike, ready for `snd_play`. rax = frames; [sndpk], [sndrms] = level before amplification, 24-bit scale. On CF the room is wiped |
| `snd_poll` | - | the time, receive, answer. rax = state. Harmless in any state |
| `snd_hello` | - | 17.5: the smallest step of the shared way. CF and [snderr] |
| `snd_off` | - | always leaves the state OFF or DEAD, in the shared way 0 or DEAD; CF if something did not answer |

They do not ask: the command does, before it calls them. States in [sndst]: 0 not begun, 1 up, 2 playing, 3 recording, 4 off, 5 dead.
`snd_poll` is called at least every 10 ms while playing or recording, by the routine itself. While up, others call it: the prompt, `bcm_idle`, `tick` (every loop that waits for the network or the model
runs through it) and the loops in which a program waits for a key. **Gaps that stay**: the pause of 0.1 s between tries of a connection, any firmware call that takes long, and a program that computes without waiting while fumeos's own Wi-Fi driver does
not run. What a gap does is U; [sndgap] shows the longest.

### 11.2 Last reason: [snderr], 32 bits; [sndsts] = the T2's status, or 0

| | | |
| --- | --- | --- |
| 0 none | 1 SE_ARM not on this machine | 2 SE_NONE no T2 audio |
| 3 SE_BUSY firmware uses the channel | 4 SE_UNKNOWN cannot tell | 5 SE_STATE wrong state for this |
| 6 SE_MEM no memory, or an unfit address | 7 SE_MBOX mailbox: no or wrong reply | 8 SE_VER other version |
| 9 SE_CMD queue command failed or silent, or a message came back with a status | 10 SE_SYNC completion out of order or for no queue | 11 SE_ALIVE no ALIVE |
| 12 SE_MSG no response in 500 ms | 13 SE_STATUS a response with a status | 14 SE_BAD senseless length, count or table |
| 15 SE_DEV no such device | 16 SE_FORMAT format or ring not as required | 17 SE_NOTS no timestamp |
| 18 SE_LATE polled too late | 19 SE_CLOCK position jumped or restarted | 20 SE_LONG too many frames, or 0 |
| 21 SE_RANGE access outside the list | 22 SE_CHAN the firmware's channel failed (17) | 23 SE_LIMIT no more sessions until restart (17) |

The first reason stays until the next call of `snd_look`, `snd_up`, `snd_play`, `snd_rec`.

### 11.3 Memory

One block for function 1, 46 pages, each part starting on its own page. The microphone ring is a second block, for function 3.

| Page | What | Bytes used |
| --- | --- | --- |
| 0 | configuration block | 24 |
| 1 | CQ 0 | 768 |
| 2 | SQ 1 | 2048 |
| 3 | CQ 2 | 3072 |
| 4 | SQ 3 | 672 |
| 5 | SQ 4 | 672 |
| 6-25 | 20 buffers out | 4096 each |
| 26-45 | 20 buffers in | 4096 each |

### 11.4 Failure

After the start value was written, any of 7-12, 14 (in the transport), 21 ends the session as 7.5 says: silence, STOP_IO and access off if a device runs, the stop value, bus master off, the mark, state DEAD, no freeing, "restart the Mac". SE_FORMAT, SE_DEV,
SE_LONG, SE_STATE leave it as it was. SE_BAD does too when it is about the table or a latency. SE_NOTS, SE_LATE, SE_CLOCK: STOP_IO and back to "up". A SE_STATUS or SE_MSG from STOP_IO: DEAD.

## 12. Test seam (D)

Everything that depends on the machine goes through eight routines, and the sign. Five reach the device; `t2_now` and `t2_who` were added because a clock and the firmware's answers
have to be simulated too, `t2_mark` for 7.6. The build of fumeos defines them at the end of `src/t2.inc` (left out if T2SIM is defined), the test build in `test/sound.asm`. `tc_mem` of 17.4 is a ninth. Everything else uses no `rdtsc`, no device memory
and, but for the five calls and the two of the level in `t2chan.inc`, no `bs` and no `proto` of its own. Printing and the keyboard: `puts`, `outc`, `putdec`, `puthex*`, `flush`, and `snd_key` (CF clear if Esc was pressed), `snd_sign` (rsi = 1 on, 0 off; CF if it cannot).

### 12.1 The routines

All preserve every register but those named.

| Routine | In | Out |
| --- | --- | --- |
| `t2_rd32` | rsi = place, rdi = offset | eax. CF if there is no such place (eax = FFFFFFFFh) |
| `t2_wr32` | rsi = place, rdi = offset, ecx = value | CF if there is no such place |
| `t2_alloc` | rsi = bytes, rdi = function, 1 or 3 | rax = address for the CPU, rdx = address for the T2. Zeroed, contiguous, page-aligned, both ends below 4 GiB for the T2. CF: none |
| `t2_free` | rsi = the CPU address from `t2_alloc` | - |
| `t2_stall` | rcx = microseconds | - |
| `t2_now` | - | rax = nanoseconds, never backwards, from any start |
| `t2_who` | - | rax = bits: 0 a driver holds function 1, or the firmware offers its channel protocol. 1 USB or a keyboard is on a path through function 1. 2 a keyboard was found elsewhere. 3 a question to the firmware failed. 4 a driver holds function 3. 5, 6, 7: 17.3 |
| `t2_mark` | rsi = 0: read; else the mark to leave | rax = the mark (when reading). CF: no memory for it |

| Place | Is |
| --- | --- |
| 0h, 10h, 30h | configuration of functions 0, 1, 3 |
| 12h, 14h | function 1, BAR2 and BAR4 |
| 32h, 34h | function 3, BAR0 and BAR4 |

A write to configuration 4 is 16 bits wide: the upper half of ecx is ignored. In fumeos `t2_alloc` is AllocateBuffer and Map as in `bcm_dma`
(common buffer), through the PciIo of the function named; it frees and fails if the mapped length or address does not fit.
`t2_now` is TSC * 10^9 / [tschz] with a 128-bit product.

### 12.2 Bytes between test program and simulator

The simulator (Python) starts the test program with three open files:

| Descriptor | Is |
| --- | --- |
| 3 | pipe, program -> simulator |
| 4 | pipe, simulator -> program |
| 5 | an ordinary file, the DMA memory, opened for reading and writing |

The program sends one request of exactly 16 bytes and then blocks until the reply of exactly 16 bytes is there; reads and writes that return less are continued. One request at a time. No text, no
padding between. End of file on either side: exit, code 3 in the program.

Request:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | operation |
| 1 | 1 | place, or function for ALLOC |
| 2 | 2 | number, starting at 0, one more each time, wraps |
| 4 | 4 | A |
| 8 | 4 | B |
| 12 | 4 | 0 |

Reply:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | the operation again |
| 1 | 1 | 0 good, 1 refused (the routine sets CF) |
| 2 | 2 | the number again |
| 4 | 4 | C |
| 8 | 8 | D |

| Operation | A | B | C | D |
| --- | --- | --- | --- | --- |
| 1 HELLO, the first request | protocol: 1 | 0 | protocol: 1 | size of the file |
| 2 RD32 | offset | 0 | the value | 0 |
| 3 WR32 | offset | value | 0 | 0 |
| 4 ALLOC | bytes | 0 | offset in the file, a multiple of 4096 | address for the T2 |
| 5 FREE | offset in the file | 0 | 0 | 0 |
| 6 STALL | microseconds | 0 | 0 | 0 |
| 7 NOW | 0 | 0 | 0 | nanoseconds |
| 8 WHO | 0 | 0 | 0 | the bits |
| 9 SIGN | 1 on, 0 off | 0 | 0 | 0 |
| 10 MARK | the mark, 0: read it | 0 | 0 | the mark |
| 11 CHAN, 12 TPL, and ALLOC for function 0 | 17.10 | | | |

A reply whose operation or number is wrong: the program exits with code 4. After HELLO it maps the whole file, shared, readable and writable, anywhere; the CPU address is that base + C. The
file is at least 4 MiB and starts as zeros; ALLOC zeroes again.

**Memory and order.** The simulator touches the file only between reading a request and writing its reply, so never at the same time as the program, and every write the program made before a request is
visible to it. It gives addresses that are not file offsets, and other ones for each function: 80000000h + offset for function 1, C0000000h + offset for function 3. An address of the wrong function, of nothing allocated, or reaching past
its allocation is a failure of the test.

**Time** is simulated: it starts at 5,000,000,000 ns, every request adds 1000 ns, STALL adds its microseconds. What the T2 does by itself (replies, timestamps, reading and writing rings) happens at its simulated time, when
the next request arrives, in order of time, before that request is carried out. So every run is the same for the same seed.

### 12.3 Telling the test program what to do

Standard input: commands of 16 bytes: operation, a, b, c (32 bits each), then b bytes of data, at most 1,920,004. End of input: exit, code 0. Standard output, for each: 32 bytes: CF (4), rax (4, low half), [snderr] (4), [sndst] (4), length of text (4), length of data
(4), 1 if a preserved register or the stack was lost (4), 0 (4); then the text printed, then the data.

| Operation | Does | Data back |
| --- | --- | --- |
| 1 | `snd_look` | - |
| 2 | `snd_up` | - |
| 3 | `snd_play`, data = samples (4 bytes a frame), a = after how many polls Esc is pressed, 0 = never | - |
| 4 | `snd_rec`, a = frames, c as a above | the samples, as many as were recorded (none after a failure), then [sndpk], [sndrms] (4 each) |
| 5 | `snd_poll`, a times, STALL of c us before each | - |
| 6 | `snd_off` | - |
| 7 | nothing | all variables of the driver and the room for recordings, to look for left-overs |
| 8 | `snd_rd`, a = place, c = offset | - |
| 9 | `snd_wr`, a = place, c = offset, data = the value | - |
| 10 | `cmd_sound`, data = what follows `/sound`, a = 1: the line came over the dev link, c = the key that answers questions | - |
| 11 | a = 1: from now on the sign cannot be shown, 0: it can | - |
| 12 | `snd_hello` | - |
| 13 | `os_tick` of `protect.inc`, the clock interrupt's turn while a program runs, a times, STALL of c us before each | - |
| 14 | the real `tc_mem`, with made-up AllocatePages, FreePages, Map and Unmap; a = what they do wrong (0 nothing) | what it asked of them, 32 bytes for each call |
| 15 | nothing | [sndthn], [sndthf]: the clock |

For 13 and 14 `test/sound.py` copies the routines out of `src/` word for word while it builds the test program.

In the text `snd_sign` prints `<mic on>` and `<mic off>`; the simulator hears of it by SIGN, so that it can check the order.

### 12.4 What test/sound.py cannot see

The routines behind the seam are left out of the test build: `t2_find`, `t2_plc`, `t2_rd32`, `t2_wr32`, `t2_alloc`, `t2_free`, `t2_who`, `t2_mark`, `t2_tell`, `tc_known`, `snd_ask`, `snd_sign`, `snd_draw`, `snd_wait`. A pass says nothing about PciIo, window
addresses or firmware calls. (`tc_mem` is replaced too, but runs by itself in operation 14.) In QEMU, with the ids changed to those of other devices in a copy of the source, these ran: `t2_find` (function 2 was not read), `t2_who`, `t2_tell`, `t2_alloc`, `t2_free`, and `t2_mark` across a change of version. Never run
anywhere: the windows (`t2_rd32`, `t2_wr32` beyond configuration), and the sign during a recording. So the first step on the Mac is the look, which writes nothing.

## 13. The simulated T2 (D)

It follows sections 2 to 7 and checks the driver: it must be strict where the real one may not be. It keeps a list of all accesses.

**State at start**: function 1 and 0 decode and are bus masters; function 3's command is 0; time 0/0; nobody holds anything, keyboard elsewhere. Reads of a window that does not decode give FFFFFFFFh. All bits marked U and the two ignored words of a mailbox reply are random.

**Default machine**: devices in this order: 21h `Digital Mic` (1 input stream, 22h), 25h `Codec Output` (output 26h, 2 channels), 39h `Speaker` (output 3Ah), 3Fh `Bridge Loopback` (one of each), 44h `Codec Input` (input 45h). In the table, at offset 1000h of BAR0: Bridge Loopback,
Speaker, Codec Output, with rubbish after the end of the names. Rings of 16640 frames after the table, not overlapping. Speaker as 10.2. Microphone float 32, 3 channels, 12 bytes a frame: **an assumption**, so tests also run each other format of 10.4. These numbers are made up from LOG;
the driver must not depend on them.

**Behaviour**

- Mailbox reply after 2 ms. Version before the start value: no reply. SQ 1 before CQ 0, or a wrong configuration block: no reply.
- Commands and messages completed 1 ms after the doorbell. A doorbell takes the elements from its last tail to the new one. The number of outstanding elements never reaches the count. Receive buffers are used in order; without one, messages wait.
- After ALIVE: BOOT (29 bytes), ALIVE, and after our second ALIVE another. Other messages before ALIVE: no answer.
- START_IO: reading starts 5 ms after the message, at ring index 0. First message 4 30 ms after that, with sample time 0, `restarted` 1, host time 2 ms before its sending; then one per ring pass, sample time and host time each further by exactly one ring (or none: an option). It can come before the response. Host time is right only if the time registers were written in the last 500 ms.
- The speaker "plays" into a file of what was in the ring at each frame's time. The tests judge that file.
- The microphone writes a known signal into the ring at the address of the last message 18, only while access is on, only while IO runs.

- After the stop value the microphone **goes on writing**, for as long as function 3 is a bus master: nobody knows better.

**Must be a failure of the test, always**: function 3 a bus master after the end, or function 1's command register not as it was found; access turned on while the table holds an input address that is not ours; a session begun without the mark; a place, offset or width not in 10.1; any request for function 0 but a read of 0 or 4; a write while looking; 810h read while no reply waits or while looking; mailbox message while one is open; the 4 words out of order; time
written high half first, or going back, or older than 200 ms during IO; doorbell for an unknown queue or an index out of range; an element with segment fields not 0; a name wrong; a CQ doorbell while flags before the index are still set; message 4 not answered within 50 ms, or with another tag; a tag that is not `S` and three digits, or one of the last 200 (their order is free); SET_PROPERTY; a sample
over the cap; channel 2 or 5 not 0; a sample written where the device is or up to 10 ms ahead of it; ring not all zeros at the end; memory freed that the T2 was given; START_IO for the microphone while the sign is off; the sign off before STOP_IO was answered; microphone data in the program's memory after the end.

**Faults to inject, one per run**: every BUSY and UNKNOWN of 9.1; function 0 no bus master; function 1 decoding off and then busy; no reply, late reply, wrong type, other version; command status 1, no completion; completion with a wrong index, unknown queue; no ALIVE; response missing, late, status 5, tag of nobody; access refused, with a status, and kept; count and length too large, message of 0, 12, 20 and 4096 bytes; device list of 0, 20, 21, 2^61; name of
129 bytes; two devices whose names begin alike; table signature wrong, offset outside; each value of 10.2 off by one; ring address outside, over the table; no message 4, one only, one from the run before, host time in the future or old, sample time negative, broken, not whole, jumping, restarted; 64 messages 4 at once; completions of queues 3 and 4 with each status; stalls of 200 to 300 ms while recording with the device 60 ms ahead of its clock (all samples right, or SE_LATE); no sign;
the program stalls 50, 300 and 1000 ms while playing (50 must not be heard; 300 and 1000 must end in SE_LATE and then silence; only in the third may a piece have repeated, during the stall; the limits on time and answers do not count during a stall); STOP_IO not
answered; no memory at each `t2_alloc`; address above 4 GiB.

After every one: the right [snderr], silence, no access after the stop value, and the program goes on.

## 14. Changes needed in existing files

Not made here. Tried in a copy of the tree, in QEMU.

| File | Change |
| --- | --- |
| `src/fumeos.asm` | include `t2.inc`, `sound.inc` after `apinet.inc` and `sound_bss.inc` after `fs_bss.inc`; `/sound`, `/sound up`, `test`, `rec`, `off` in the dispatch, beside `/sound beep` and `/sound look` of `chime.inc`, which stay as they are, and `/sound ?` in `/help`; remember whether the line came from the dev link ([devcmdn] is set when one arrives; `console.inc` takes it) and pass that on; `call snd_off` in `fatal` |
| `src/fscmd.inc` | `call snd_off` as the **last** thing in `fc_shut`, after the keys are wiped; it already runs before every other restart, switch-off and change of version. Not `bcm_tick`: it runs in an interrupt and cannot |
| `src/console.inc`, `src/bcm.inc` | `snd_wait` before each WaitForEvent of `readline`; `snd_poll` in `bcm_idle` and at the start of `tick` |
| `src/apps.inc`, `src/limit.inc`, `src/setup.inc` | `snd_poll` beside each `call bcm_idle`, outside the test of [ownbcm] |
| the drawing code (`gterm.inc` or `console.inc`) | a top line for `snd_sign` that a scroll or another panel does not cover |
| `tools/check.sh` | `sound) set -- python3 -B test/sound.py;;` and `x86-sound` in the last list, x86 only |
| `docs/core.md`, `README.md` | the row on microphone and speech; the commands |
| for section 17 | done: `src/t2chan.inc`, included after `t2.inc` in `fumeos.asm` (PC only) and `test/sound.asm`; its variables in `sound_bss.inc`; `/sound hello` in `cmd_sound` and its help |

The question must read the key from ConIn itself, not through `readline`, so that no line from elsewhere can answer it.

## 15. Not known

1. What is open about the shared way: 17.11. On the user's Mac the firmware uses function 1 (R, FW).
2. The model, its formats and ring sizes, above all the microphone's.
3. Whether the T2 completes queues with MSI off, and tolerates gaps in the time or slow answers. **Whether the stop value ends IO**, and what it does when function 3 stops being a bus master.
4. Whether the T2 or the amplifiers protect the speakers, and how loud -40 dBFS is.
5. What status values mean.
6. Whether output works without registered inputs, and whether the microphone can be registered and withdrawn while up.
7. Why the microphone needed other IOMMU options on some Linux machines, and which requester id its DMA has.
8. The exact position within the ring (7.2), and whether message 4 repeats.
9. What macOS makes of a T2 that fumeos has used, with and without 7.5.
10. Whether START_IO changes what is in the ring: OLD put the samples back afterwards, NEW does not. fumeos starts with silence.

## 16. What was corrected

The two research notes this is built on were checked against OLD and NEW. Registers, sizes, layouts, message numbers and names were right. Changed:

| Note said | Source says |
| --- | --- |
| OLD uses the time of receipt for its clock | only for recording; for playing it uses the T2's host time |
| `restarted` = 1 with sample 0: stop and start again | normal on the first message of a run, a fault only later |
| Position = sample time + elapsed | the device may be some 30 ms further: two limits now (7.2) |
| The shut-down order is that of NEW | it is two sequences of NEW put together (7.5) |
| A refused registration had "status 75" in a log | dropped: the log was not found, and in both drivers the number in that message is the queue's, not a status |
| Clearing and setting command bits by a dword write | 16 bits, or the status register is written too |
| Linux "keeps running to 5 days" after loading OLD again | yes, and the Mac then switched off at that mark all the same |

Corrected when driver and simulator were run together:

| This document said | Now |
| --- | --- |
| Recording is late when more than R - 2080 frames behind | R - 3360 from P: the device may be 2880 frames further than P, so up to 800 frames overwritten in the meantime went unnoticed. Shown with the simulator |
| Nothing about a status on queues 3 and 4 | Linux ignores it (S, read again in OLD and NEW); fumeos ends the session |
| "Not in D0", nothing about a missing capability | HW lists it for all four functions, so a missing one is UNKNOWN |
| The stop value ends everything | not known; STOP_IO and access off come first now, and bus master goes off (7.5) |
| The memory stays reserved until the Mac restarts | only with RuntimeServicesData, now used |
| FREE after the stop value, whoever wrote it | the mark (7.6) |
| Nothing about input streams already in the table, holders of function 3, formats that change | 7.1 step 14, 9.1, 5.3 |
| Nothing about which reason a long stall gives, looking after `off`, the fade's first frame, where the level is measured, senseless lists | said in 7.2, 7.5, 10.3, 10.4, 5.4 |

Corrected when the firmware's drivers were read (FW), for section 17:

| This document, or a note for it, said | Now |
| --- | --- |
| The look does not ask for the firmware's protocol | it does, `t2_who`, bit 0 |
| The time registers should show the firmware's session | it never writes them |
| Direction 1 of the protocol = to the T2, 2 = from it | the other way round |
| Our queues through the firmware need its private memory | a protocol makes them |
| BarIndex 1 and 2, inferred | read in FW |

Taken from the notes without checking again: Apple's statements (lid, force-cancelling woofers), the licence of the kernel posting, the crash report's context, the reports of damaged speakers.

## 17. The shared way in

**Written, and tried with a simulator made from this section (17.10); nothing of it has run on a Mac.** A second transport under the same audio code: our two queues are opened through the firmware's own driver of the
channel, beside the keyboard's. fumeos then touches neither mailbox, command queue, doorbells and time registers nor the command register of function 1.

"R" in this section means FW: read in the disassembly of that driver and of its two users, all from the user's Mac. It says what this build does. "I" and "U" are used as everywhere:
**that the T2's audio service answers on such a channel at all is U.** No code, bytes or listing of these drivers belongs into this tree; this section is the description to work from.

### 17.1 The firmware's protocol (R)

GUID 8990535E-A196-4911-83A0-045DAB9F8976. Microsoft calling convention: rcx = the interface, rdx, r8, r9, then the stack from [rsp+20h] at the call. The driver ignores rcx: there is one instance.

| At | Function | Arguments after rcx | Result |
| --- | --- | --- | --- |
| +10h | create | rdx = name, ASCII **with a zero after it**; r8b = direction; r9w = entries N; [rsp+20h] = where to put the queue | 0, or 8000000000000007h for every kind of failure. The queue is stored only on success |
| +18h | submit | rdx = queue; r8 = token; r9 = buffer; [rsp+20h] = offset, added to it; [rsp+28h] = length | **always 0** |
| +20h | poll | rdx = queue; r8 = place for the token; r9 = place for the status; [rsp+20h] = place for the **byte count**; [rsp+28h] = place for the result word; [rsp+30h]: both users pass something, the driver does not read it: 0 | al = 1: one was finished, all four are stored. al = 0: nothing, nothing stored |
| +28h | destroy | rdx = queue | 0, or 8000000000000007h without a queue. **Says nothing about whether the T2 answered** |
| +30h | flush | rdx = queue | as destroy |

**Direction: 2 = towards the T2, 1 = from it.** An earlier note had it the other way round. Three things agree: with 2 the queue is registered with bit 0 of the flags set (4.6: from
host to T2), with 1 without; the EffaceableMessageQueue driver sends its requests in a queue made with 2 and offers empty buffers in one made with 1; the USB driver makes its `...HostCommands` with 2 and its
`...Firmware...Events` with 1.

What stands behind it:

| | |
| --- | --- |
| Session | negotiated with two mailbox messages (types 9 and 0Ah, value 10000h each; not the one of 3.2). Both sides said 10000h. Completions have **32 bytes** there: result at 0, bytes at 8, queue 24, element 26, status 28, flags 30. Submissions and registrations as in 4.3 and 4.6 |
| Function 1 | held BY_DRIVER; decoding and bus master switched on by it |
| A queue | is two: a completion queue of its own without a name, and a submission queue with the name, both N + 1 elements. So **N may be outstanding**. No sharing, so a full or slow queue of ours does not hold up another's completions |
| Name | read up to its zero, however far that is; at most 32 characters are sent. Our two have exactly 32: they need a zero behind them in the source, which `t2_nout` has not |
| Full queue | submit does nothing and still says 0. **We count** |
| Buffer | mapped by submit, unmapped by poll before it returns. So what was received is read after poll, never before, and a buffer is ours again only when poll gave its token back |
| Mapping | submit does not look whether it worked: a failed one would give the T2 the address 0. And the two operations of PciIo.Map are **swapped** (towards the T2 it says "write to memory"). Harmless while mapping copies nothing; if the firmware put a copy in between, nothing would arrive and old data would come over our buffer. So: memory below 4 GiB, and a trial (17.4) |
| Token | kept beside the element, given back by poll, then set to 0. Poll takes the element's number from the completion **without checking it** and moves its own head on by one: a completion that comes twice gives token 0; one out of order, another's token |
| Status | 0 good; error (1) and anything unknown, also overrun (4): ...07h; aborted (2): ...15h; no space (3): ...05h |
| Command | create gives two (completion queue, then submission queue), destroy two (the other way round), flush one. After each it waits, with Stall, 1 ms at first, then in steps of 25 ms, **up to 500 ms**, for *any* completion of the command queue: which command it belongs to is not compared |
| After 500 ms | create fails and frees the ring of the queue in question; destroy goes on and frees both rings; flush says 0 all the same. A completion that comes later **is taken for the answer to the next command, whoever gives it**, and from then on every answer is one off |
| A failed create | when the second half fails, the completion queue stays registered for good; its memory is not freed |
| destroy | frees the rings, not the small structure around them; what is outstanding is neither given back nor unmapped. A second destroy, or a poll after it, uses freed memory |
| Numbers | queue numbers come from a list of 128 and **are never given back**. On the user's Mac 38 were gone after start. Past the end the driver reads far outside its list: a crash is possible |
| Commands | written without looking whether that ring is full, and nothing counts them down in a way that is ever read: **no limit on their number** |
| **Left out in silence** | flush gives no command if that queue is full (N outstanding), and says 0. destroy unregisters a queue only after the same test on its ring: the submission queue not if it is full; **the completion queue not if its read index is 1, that is if the completions so far leave the rest 1 when divided by N + 1**. The ring is freed all the same: the T2 would keep a completion queue in memory that is somebody else's. Both are fast, so time does not show them: **we must keep out of both cases by counting** |
| TPL, locks | the driver has none and raises nothing. The USB driver raises to TPL_NOTIFY (10h) around its work and has events at that level, two of them periodic timers (1 ms and 3.2 ms). The other user raises nothing |
| Time | C000h and C008h are not written by the driver nor by either user |
| ExitBootServices | a mailbox message of type 16h, value 0; from then on every function refuses or does nothing |

Users seen: the USB driver (32 entries, 18 queues of all users together after start) and EffaceableMessageQueue (2 entries, buffers of 4096 bytes, polls every 10 ms, 5 s at most, and wants a byte count other than 0 in
both directions). Neither mentions BridgeAudio. The firmware's tones go another way, SMC key `AUDC`. So the names are probably free (I).

### 17.2 What follows from it (D)

| Question | Decision |
| --- | --- |
| TPL | **every** call of the five, submit and poll too, at TPL_NOTIFY: RaiseTPL(10h), call, RestoreTPL. Submit and poll use only our queue, but PciIo.Map is shared, and it costs nothing. Not higher: the driver uses Stall. At 10h no event of the USB driver can come in between. Never call from an event, or from above 10h, **nor from the clock interrupt's turn** (`os_tick`, 17.5): RestoreTPL runs the events that were held back, on whatever stack is there. Messages are handled at the level we came from, never raised |
| Entries | **N = 22** each way, so rings of 23, for the 20 buffers of 11.3 and one more at the close (17.5): never more than 21 out, never full, so submit drops nothing and flush is never left out. With N = 20 our 20 waiting receive buffers would fill the queue and every flush would be left out. [t2h], [t2t] count as before |
| Completions | `tc_submit` counts what it gave to each queue since create ([tcns]). When all came back that is the number of completions. **A queue is destroyed only if that number divided by 23 does not leave 1**; 17.5 sees to it |
| Length | up to 4096 in one element: fits; Apple's user offers as much |
| Token | 64 bits: 46554D45h in the upper half; below it, queue (3 or 4) in bits 28-31 and in bits 0-27 a number that goes up by one with every submission to that queue, from 1. Poll must give the oldest one outstanding, exactly. Anything else, also 0: SE_SYNC |
| Was a command answered? | Only time tells. `t2_now` before and after, **both at 10h**: what RestoreTPL runs afterwards (the USB driver's events, with commands of their own) is not our command's time. A create that failed, a flush or a destroy that took **400 ms or more** was not answered ("slow"). A healthy one takes a few milliseconds. (Two answers of 250 ms would count as slow too: the safe side) |
| After a slow one | **not one more call to the channel until the Mac restarts**: no flush, no destroy, no poll, no submit. The late answer would otherwise be mixed up once more, at the keyboard's cost. That the first mix-up can hit the keyboard's next command cannot be prevented; the text says so |
| Leave or destroy | A queue is destroyed only if all of it came back and no call was slow. Otherwise it is **left**: registered, with its rings (the firmware's, never freed then) and our buffers (never freed at all). That is safe for memory, and the keyboard does not notice |
| How often | **4 sessions** until the Mac restarts, counted in the mark (17.6), over all versions of fumeos. A session costs 4 numbers, also one that failed half-way; so at worst 54 of 128 are gone, and the keyboard's driver keeps its reserve. The limit protects the keyboard: past the last number the driver crashes, whoever asked. The fifth: SE_LIMIT |
| Which driver | only the one described here. See 17.3 |
| Function 3 | not the channel's business and held by nobody: as in 2 and 6, with one difference: 17.5 |

### 17.3 Choice of the way, and the look (D)

`t2_who` has three bits more: 5 = the protocol is there **and is the driver we know**; 6 = the question who holds function 3 failed; 7 = the protocol is there, but its driver is another one (printed; BUSY comes from bit 0). Bit 0 stays as it is (a driver holds function 1, or the protocol is offered).

"Known" means all of: LocateProtocol gives an interface; the five pointers lie in one loaded image (`chime_mod` finds it); submit, poll, destroy, flush stand 8Ah, 1D0h, 2F8h and 36Ch bytes behind create; and SHA-256 over the 4449 bytes from create on
(all inside the image) is

    b3b33eec970cd3fda7c1a19767c27ba378bbfe168d06537e870c9694397bda4f

These bytes hold no address that depends on where the driver was loaded (its relocations are all in its data). The reason for being so strict: 17.1 rests on this build alone, down to the free that comes after a time-out. After a firmware update
the look says "another version of the firmware's driver" and BUSY, and somebody has to read it again.

A new verdict, **SHARED = 4**. The look runs as before, but **if the protocol is offered at all (bit 0 or 5) `lk_regs` is left out**: mailbox and time registers are not even read. Then:

| The protocol | Verdict |
| --- | --- |
| not offered | the rule of 9.1, unchanged; only FREE lets the own way begin |
| offered, not known | BUSY |
| offered and known | SHARED, unless one of these holds: NONE of 9.1 → NONE; function 3 is held, or nobody can say → BUSY, UNKNOWN; function 1 not in D0, or without decoding or bus master → UNKNOWN; function 3 not in D0 → UNKNOWN; function 0 no bus master → UNKNOWN; bit 1 of the mark → UNKNOWN |

"Held" and "a keyboard goes through the bridge" are printed but are no obstacle for SHARED: they are what is expected. Bits 2 and 3 of `t2_who` do not matter for it.
[t2way]: 0 not chosen (also after BUSY because of the protocol), 1 own, 2 shared. The look sets it; it never changes during a session. There is no option to choose, and **no fall-back from one to the other**: if the shared way fails, the own way is not tried.

### 17.4 Memory (D)

`t2_alloc` is not used for function 1: it maps, and submit maps again; with an IOMMU the unmapping of the second could end the first. A new routine behind the seam, `tc_mem`:
AllocatePages, AllocateMaxAddress FFFFFFFFh, RuntimeServicesData, 46 pages, zeroed. The layout of 11.3 stays, so [t2mem], TM_OUT and TM_IN serve both ways; of the first six pages two are the spare buffers of the close, the others unused; [t2dma] is 0.

Trial, at TPL_NOTIFY, with function 1's PciIo: Map the 20 buffers of each direction as one block with the same operation the driver uses (towards the T2: 1, from it: 0), and Unmap. The length must come back whole and the
device address must **equal** the address: no copy, no translation we do not know. Then the same again with **29 bytes** at the start of each: submit maps every message with its own length, 21 to 49 bytes mostly, and a firmware may copy only what is not whole pages (I, from memory: UEFI's reference code for VT-d does).
So the trial covers one long and one short mapping in each direction, at the time it is made; not every buffer, nor that a later mapping behaves the same (I). Otherwise FreePages and SE_MEM; nothing was given to anybody yet. Map and Unmap are memory management of the host bridge; they do not touch the T2 (I).

The block is never freed after the first submit. It is used again for a later session of the same copy of fumeos if every buffer came back; if not, there is no later session (DEAD).

### 17.5 The session (D)

**Up.**

1. Look again. Only SHARED. Fewer than 4 sessions so far, else SE_LIMIT. `up` also wants a `hello` that ended well since the Mac started (17.6), else SE_STATE and "type /sound hello first".
2. Variables of the transport to zero, but for the number of the last tag and the microphone's ring, which stay. `tc_mem`, unless there is a block.
3. The mark: begun, count + 1. No memory for it: SE_MEM, nothing begun. [t2ses] = 1, state UP.
4. create IntelToARM (direction 2), then ARMToIntel (direction 1). The place for the queue is set to 0 before. What can happen:

| | Then |
| --- | --- |
| first one refused, fast | SE_CHAN; state 0; mark 2 |
| first one fails, slow | SE_CHAN; DEAD; mark 3 |
| second one refused, fast | destroy the first (nothing was submitted: count 0, so it is really unregistered). Fast: SE_CHAN, state 0, mark 2. Slow: DEAD, mark 3 |
| second one fails, slow | SE_CHAN; DEAD; mark 3; the first is left |
| success, but no queue stored | as "fails, slow" |

   A T2 that refuses the name and one short of anything look alike: fast. The milliseconds are printed.
5. Submit the 20 receive buffers. `hello` goes on with ALIVE as 7.1 step 10 and the device list, step 11; **it ends there**: print, close.
6. `up`: function 3: decoding on, **not bus master**: the speaker's ring is the T2's memory, nothing of ours is written or read by the T2 through this function. That output works without it is I. Then 7.1 steps 10 to 15, as in the own way.

**Bus master of function 3** is switched on by `snd_rec` after the ring is allocated and the sign is up, before `mic_on`; switched off after `mic_off`, whatever happened. So outside a recording an address left in the table is harmless.
If function 3 was a bus master before us: leave it on until the end, then off as in 7.5.

**Meanwhile.** `t2_poll` in the shared way: note the time (17.7); poll "out" until nothing comes, 20 at most; poll "in" likewise; each result goes through `t2_done`; then `t2_owed`. A received message is copied to t2rx, handled, and the same buffer submitted again with a new token.
`snd_poll` while only "up": at most every 20 ms (nothing is due then). Each pass costs at least six firmware calls, some callers come from inside a program's service, and many firmware calls from there once cost Apple's Wi-Fi driver its network (`apps.inc`).
While playing, recording or waiting for an answer: no such limit.

**Not from the clock interrupt.** While a program runs and fumeos' own Wi-Fi driver is on, the interrupt gives fumeos a turn (`os_tick`), with interrupts off and on a stack of 16 KB. RestoreTPL to application level would switch interrupts on there and run
every event of the firmware that is due, however deep. So in the shared way that turn leaves the T2 out (`bcm_turn` in place of `bcm_idle`). Nothing runs in state UP, so nothing is due; if the T2 sends BOOT, its ALIVE waits for the program's next service call that waits, or its end.

**Cut off.** After a program's time limit and 3 s more, fumeos cuts off whatever runs, firmware calls too. The T2 is served from such services, and an error may end the session there. So `tc_in` sets [tcstop] and only a call that came back clears it. `tc_cut`, first in `snd_poll`, `snd_off` and
`cmd_sound`, sees a session whose call or whose `t2_die` was cut off: DEAD, SE_CHAN if there was no reason yet, mark 3, no call any more. What the firmware's own driver then makes of the late answer cannot be prevented.

**Down**, `tc_close`, after STOP_IO and SET_REMOTE_ACCESS 0 as in 7.5 steps 1 and 2:

1. [t2clos] = 1: nothing is submitted any more.
2. For each queue: would its count [tcns] leave 1 when divided by 23? Then submit one more: to "out" another ALIVE, to "in" one more empty buffer, each from its own spare page (the first
   two of the six unused pages of 17.4), with the next token. That is 21 at most, and 22 fit.
3. flush "out". Slow: leave everything. Poll until all is back, 500 ms at most, else leave everything. The same for "in". Here `tc_close` takes the tokens itself and checks only their order: status "aborted" is
   expected, and messages that still come are neither handled nor answered.
4. Check the count once more, then set our pointer to the queue to 0, **then** destroy "out". Slow: leave the other. The same for "in".
5. Function 3's command register as 7.5 step 7 (function 1's was never changed, [t2c1] = 0). Wipe the block and the microphone's ring. Mark 2, state **0**: another session is possible, unlike in the own way.

Before each flush and destroy: is [t2end] over (3 s)? Then leave. One firmware call cannot be cut short: 4.1 s at worst, and what the firmware's own events take in between, which nobody can limit (I).

**After an error**, in place of the stop value: silence, `t2_plead` as before, then

| Reason | Queues |
| --- | --- |
| SE_SYNC, SE_CHAN after a slow call | left; no call to the channel any more. `t2_plead` is skipped as well |
| SE_RANGE, SE_CMD, SE_ALIVE, SE_MSG, SE_BAD | `tc_close`. The flush is at the same time the question whether the T2 still answers |

`t2_plead` has one thing more here: if no device runs but the T2 was given access ([t2acc]), it is taken away, since the session may end in good order. **Refused is as bad as unanswered**: a status other than 0 also sets [t2unan], and [t2acc] is cleared only by a good answer.
If such an error comes while `snd_off` waits for the answer to access off, `t2_die` ends the session, and `snd_off` leaves its state and mark alone and returns CF.
If an error ends a recording, message 18 is not sent again: the T2 may remember the address of our ring, also in the next session. Function 3 is no bus master then, the ring is never freed, and
the next `up` takes the entry out of the table (7.1 step 14).

Then function 3 as above. If `tc_close` did all of it and no STOP_IO or access off stayed unanswered or was refused: state 0, mark 2, and the text does **not** ask for a restart. Otherwise DEAD, mark 3 or 7, "restart the Mac".
So "no ALIVE", the likely result of a first try, costs one session and nothing else.

### 17.6 The mark

Bits 0-2 as in 7.6. New: bit 3 the session was a shared one; bit 4 a `hello` ended well; bits 8-11 how many shared sessions were begun since the Mac started. Every writer of the mark keeps bits 4 and 8-11. [t2mkhi] holds them, read by the look.
A copy of fumeos from before does not know them, but on such a Mac it says BUSY anyway.

### 17.7 The time, which nobody tells the T2

Nobody writes the time registers in this way, and fumeos must not (it could be what the keyboard's side of the T2 lives by, U). What the driver needs time for:

| Use | Shared way |
| --- | --- |
| Waiting, polling, [sndgap] | our own TSC, as before. `t2_tick` writes nothing, it only measures the gap between polls |
| Host time in message 4 | **worthless**: whatever the T2's own idea is (U). Not used, only kept and printed, to learn what it is |
| Whether message 4 comes at all, and START_IO works | U. NEW says the T2 converts its audio timestamps with that clock. If none comes: SE_NOTS, after silence |

So the clock of 7.2 gets **the time of receipt** in place of the host time; OLD does the same for recording (S). The device is then further than P says by the way of the message (1 to 3 ms, S) and by how long it lay there until we polled.
P_lo stays true. For P_hi there are 60 ms: 30 for the remark in 7.2, 3 for the way, so 20 may be spent waiting, with some left. Therefore:

- [tcemp] = the time just before the last poll of "in" that found nothing. If a message 4 is taken more than 20 ms after it, its time is not good enough: the first of a run ends it with SE_LATE; a later one is answered, a restart or a step back in it is still seen, but it does not correct the clock.
- "From the run before" (host time before START_IO) cannot be seen. In its place: the first message of a run counts only with `restarted` = 1 (normal there, S). If the T2 does not set it: SE_NOTS.
- The jump of 1920 frames allowed for later messages covers these 20 ms.

### 17.8 The seam

`src/t2chan.inc`, after `t2.inc`, PC only. In `t2.inc` and `sound.inc`:

| Routine | Shared way |
| --- | --- |
| `t2_msg`, `t2_owed`, `t2_ntag`, `t2_new`, `t2_call`, `t2_must`, `t2_okst`, `t2_prop`, `t2_hello`, `t2_done`, `t2_out`, `t2_cmdb`; all of devices, table, speaker, filters, microphone formats | untouched |
| `t2_poll` | after `t2_tick` to `tc_poll` |
| `t2_tick` | measures only |
| `t2_elem` | same bookkeeping, but `tc_submit` in place of filling the ring |
| `t2_put` | without doorbell (`t2_offer` rings none itself) |
| `t2_plead` | takes access away also if nothing runs; notes in [t2unan] that this was not answered, or refused; nothing at all if [tcstop] |
| `t2_mset` | new, for every writer of the mark: adds the bits that stay ([t2mkhi]) |
| `sg_rok`, `sg_wok` | with [t2way] = 2: places 12h and 14h refused for reading and writing, function 1's command register for writing, bit 2 of function 3's unless recording ([t2bmok]). So a forgotten path ends in SE_RANGE and not at the keyboard's queues |
| `t2_die` | `tc_down` (17.5, after an error) in place of `t2_stopv`, and the state it says |
| `t2_mbox`, `t2_mreg`, `t2_mcnt`, `t2_cq`, `t2_cmd`, `t2_cb0`, `t2_reg`, `t2_open`, `t2_flush`, `t2_close`, `t2_stopv` | own way only, never reached |
| `snd_look`, `snd_up`, `snd_off`, `snd_poll`, `snd_stamp`, `snd_rec` (bus master only), `cmd_sound` | a branch each, as above |

| New | In | Out |
| --- | --- | --- |
| `tc_begin` | - | 17.5, steps 1 to 5, without the look. CF: no session, and [snderr]; what there was of it is settled |
| `tc_poll` | - | the queues' part of `t2_poll`. CF: the session is over |
| `tc_close` | - | CF: something was left |
| `tc_bye` | ebx = 0 if the T2 answered every message of the end | `tc_close`, function 3, wiping, state and mark. CF: DEAD |
| `tc_down` | - | the same after an error, from `t2_die` |
| `tc_create` | esi = queue | CF: failed; [tcstop] = 1 if slow |
| `tc_submit` | edx = queue, rcx = bytes, rax = buffer | makes the token and counts in [tcns] |
| `tc_take` | esi = queue | CF: nothing. Else [t2cq], [t2cx], [t2cs], [t2cn] for `t2_done`: a token that is not the expected one becomes element FFFFh, which `t2_done` answers with SE_SYNC, and [tcstop] = 1; the status is the low byte, FFh if that is 0 but the rest is not. Counts in [tcnr] |
| `tc_flush`, `tc_kill` | esi = queue | CF: slow, [tcstop] = 1 |
| `tc_odd` | esi = queue | ZF if its count leaves 1 when divided by 23 |
| `tc_master` | esi = 1 or 0 | bus master of function 3 for a recording, and off again |
| `snd_hello` | - | look, `tc_begin`, ALIVE, devices, `tc_bye`. CF and [snderr] |
| `tc_in`, `tc_out` | - | to level 10h and back, with [tcstop] set in between. `tc_go`, `tc_came`: the same for a command, with the times |
| `tc_cut` | - | was a call, or `t2_die`, cut off (17.5)? Then DEAD. Preserves all |
| `tc_tell` | - | prints [tcms], how long each create, flush and destroy took, `-` for one not given. `cmd_sound` leaves it out, and the question about the keyboard, if the firmware was asked for nothing |

A queue is a number here: 1 out, 2 in. [tcq] holds the firmware's two, 0 = not there. The five that call the firmware do so with `proto` and `bs`; [tcstop] is asked before, by themselves or by their only
caller: once it is 1 nothing calls any more. During a call it is 1 as well.
Behind the seam, left out with T2SIM: `tc_mem`, and `tc_known`, which `t2_who` asks whether the driver is the one of 17.1. **The calls themselves are not**: the test has a protocol of its own (17.10), so convention, stack and TPL are tested.

New reasons: 22 SE_CHAN the firmware's channel refused, or the T2 did not answer to it; 23 SE_LIMIT no more sessions until the Mac restarts.

### 17.9 Stages on the Mac

Each typed at the Mac, one at a time, asked for as in 9. From the dev link still only `/sound` and `/sound off`.

| Command | Does | Shows | Can go wrong |
| --- | --- | --- | --- |
| `/sound` | the look | SHARED or why not; sessions so far. Reads less than before | hardly anything |
| **`/sound hello`** | **the smallest step**: both queues, ALIVE, device list, close. Function 3 is not touched, nothing can sound or listen | how long each create, flush and destroy took, whether ALIVE and BOOT came, the devices, what came back | the T2 does not know the names, or its audio service answers only a session of the newer version: a message, no harm. A command without answer: the keyboard's driver may misread its next one; keyboard and trackpad may hang until restart. A T2 that falls over takes the Mac with it (8) |
| `/sound up` | the same and function 3, the table, the ring to zero, access on. Stays up | table and ring | as 9.2, but no takeover |
| `/sound test` | 9.3 | also the raw host time of message 4 and when it was received | 9.3; no message 4: SE_NOTS |
| `/sound rec` | 9.4 | the same | 9.4 |
| `/sound off` | down | as hello | a slow answer: DEAD, restart |

After `hello` and after `off`: does the built-in keyboard still work? The text asks the user to type something. Go on to the next stage only then. `/sound hello` with the verdict FREE says that it is not needed there.

### 17.10 Tests

**In `test/sound.asm`**: an interface with five functions of its own in the Microsoft convention, put where fumeos has the located one, and a boot services table with RaiseTPL and RestoreTPL. Each of the five checks rsp (aligned, as at any call), then
spoils rax, rcx, rdx, r8-r11, xmm0-xmm5 and the 32 bytes of shadow space, as the firmware may. Operation 12 = `snd_hello`.

New requests to the simulator (12.2). The parameters go through the first page of the file, which nobody else uses:

| Operation | A | B | Page 0 | C | D |
| --- | --- | --- | --- | --- | --- |
| 11 CHAN | 10h, 18h, 20h, 28h, 30h | 0 | at 0: rcx, rdx, r8, r9 and the next three from the stack, 8 bytes each; at 64 the name (create), up to 64 bytes. A buffer as its offset in the file. Back at 128: token or queue, status, bytes, result word | 1: store the outputs | rax |
| 12 TPL | the new level | 1 raise, 0 restore | - | the old one | 0 |
| 4 ALLOC with function 0 | bytes | 0 | - | as before | the same address as the CPU's, here the offset |

C = 2 from CHAN, TPL or STALL: the call never comes back. The test program drops everything down to the command and answers it, as `xabort` does in fumeos.
WHO gives bits 5, 6 and 7. The simulated driver, the neighbour and the checks are in `test/t2chan.py`, a subclass of the simulator of 13; the cases are those named `shared:` in `test/sound.py`.

**The simulated channel driver** follows 17.1 to the letter, faults included: N out at most, more is dropped in silence; always 0 from submit; tokens by the element number of the completion, cleared after use, the head moved on blindly; 500 ms per command with Stall's steps, any completion accepted; rings freed after a time-out; flush and unregister left out in silence as in 17.1; numbers
counted from 38 and never given back; no unmapping in destroy. What a real one would do with freed memory is a failure of the test.

**The simulated T2** behind it: messages and audio as in 13; completions of 32 bytes; time never set, so the host time in message 4 is by option 0, its own clock (small numbers), far in the future, or right.
Default: as 13, command answers after 1 ms.

**A neighbour**: a keyboard with a queue each way, polled by a simulated event every 3.2 ms of simulated time whenever the level is below 10h, that also gives a command of its own every 40th time. Its queues are simpler than ours and use up no numbers. At the end it must have got every event once, in order, and every one of its commands its own answer.

**A failure of the test, always**: any read or write of places 12h or 14h, any write to function 1's configuration, any of these also while looking; function 3 touched during `hello`; a call of the five at another level than 10h, or a level not restored after each; a call after a slow one; destroy with something outstanding, before a flush of a queue that was used, or twice; a queue used after destroy;
a create beyond 4 sessions; more than 21 out; a flush or an unregister that the driver left out; a queue number past the 128; a buffer submitted that is still out, or not page-aligned, or outside the block; a name without its zero within 33 bytes; wrong direction for a name; memory freed after the first submit; the block changed while the T2 has it; function 3 a bus master outside a recording (if it was not before); START_IO for the microphone, or a message 18 that gives the T2 a ring, without it; the mark without count.
From 13 stays: everything about messages, answers within 50 ms, samples, silence, sign and wiping. The rules about the time registers fall away.

**Cases, each once**, with the result expected:

| Case | Expected |
| --- | --- |
| normal: hello, up, play, rec, play, off, up, play, off | all good, state 0, 3 sessions, neighbour unharmed |
| fifth session, also with the count left by an earlier copy; `up` without hello | SE_LIMIT; SE_STATE; no call made |
| create 1 refused; its first or second command silent; answered after 450 ms, after 700 ms | 17.5 step 4 |
| create 2: the same four | the first queue destroyed, or left |
| create says 0 but stores nothing | SE_CHAN, DEAD |
| close after 0 to 47 more messages in, and after 0 to 47 more each way, so after every rest of 23 on either queue | both completion queues really unregistered, each time |
| close with 20 messages waiting in "out" that the T2 never takes | left, DEAD |
| T2 silent from the start; after ALIVE; in the device list; while playing; while recording | SE_ALIVE, SE_MSG...; flush slow, everything left, DEAD; memory never freed or reused; sign as 10.4 |
| audio service silent, queues alive | SE_ALIVE, clean close, state 0; the next hello works |
| no device answers; statuses; senseless lists | as in the own way, but closed cleanly |
| "out" queue full: the T2 completes nothing for a while during 64 messages 4 | nothing dropped unnoticed; answers go out later, or SE_MSG |
| poll gives token 0, the token before, one of the other queue, the next but one, a foreign one | SE_SYNC, left, no further call |
| the same completion twice; element number out of range | SE_SYNC |
| byte count 0, 12, 20, 4096, 4097, 2^32 + 29, 2^64 - 1 | as in the own way |
| each status in each direction | SE_CMD, clean close |
| flush gives back nothing, or all but one | left, DEAD |
| completions after the flush's answer, up to 400 ms late | close waits for them |
| completions after destroy | not simulated: the driver frees the ring, so a T2 that did this would write into freed memory, and nothing of ours could see or prevent it |
| destroy slow, at the first and at the second queue | DEAD, no call after it |
| host time 0, small, in the future, right; no message 4; one only; first without `restarted`; first taken 25 ms late; the second 25 ms late | plays; SE_NOTS; plays; SE_NOTS; SE_LATE; plays, and the clock is not moved (within 10 ms of the truth) |
| stalls of 50, 300, 1000 ms while playing or recording | as 13 |
| no memory; none for the mark | SE_MEM, no create, count unchanged; the next hello is good |
| access off refused, and kept: before and after a recording, after an error, at `off`; always, or once | DEAD, mark 3; refused once: the session goes on, or ends cleanly |
| access off not answered after an error, queues alive | DEAD, mark 3 |
| an error while `off` waits: a senseless message, a status on either queue | CF, state 0, mark 2, each queue destroyed once |
| the firmware's events take 450 ms after a create, flush or destroy; 3.1 s after the first flush | as if nothing; left, DEAD |
| every step of the end just fast enough (485 ms an answer, 370 a flush, 340 a destroy) | the last destroy would begin after 3 s: left, DEAD |
| a call or a wait cut off: submit, poll, flush, either destroy, the events after a call, the wait for access off | DEAD, mark 3, no call after it |
| the clock interrupt's turn, 30 times, while BOOT waits | no call; answered at the next `snd_poll` |
| the real `tc_mem`: good; no memory; Map refuses, moves, shortens, moves only short ones, in either direction | a block; otherwise CF, and the pages given back |
| look: protocol unknown, function 3 held, its question failed, function 1 or 3 asleep, function 0 no bus master, marks 1, 3, 7 | 17.3, no register read |
| what the own way is tried with above the transport (messages, table, formats, playing, recording, at random) | the same reasons; state 0, not DEAD, if the T2 answered to the end |
| protocol absent | every test of the own way, unchanged |

**What this cannot show**: that 17.1 is right, that the T2 accepts the names, how the real Map behaves, finding the driver, and `xabort` itself. Finding the driver was run once in a small program outside this tree, with the
driver of the user's Mac (known; one byte changed; one function elsewhere; cut off): as expected. In QEMU they have not run.

### 17.11 Not known

1. Whether the T2's audio service accepts queues in a session of version 10000h, without a time ever told, and whether its messages are then the same ones. `hello` tells.
2. Whether it accepts a second pair after the first was destroyed, or while a pair of before is still registered.
3. What the T2 does with a name it does not know: a status, or silence until somebody listens. Silence would be a slow create, the bad case for the neighbour.
4. What the host time in message 4 is, whether message 4 comes, and whether START_IO works without a clock.
5. Whether flush brings the buffers back with "aborted" (I, as 4.6).
6. Whether output works while function 3 is no bus master.
7. Whether anything of the T2's audio is shared with the firmware's own tones.
8. How many queue numbers are gone after a longer time: the only picture of the driver's memory is from one moment (38). The USB driver uses more with every device that comes and goes on the T2's own bus.

## 18. Seen on the Mac, 23 December 2026 (`/sound`, look only)

Measured facts (M). Whoever builds or reviews the shared way in must take them into account.

- M: MacBookPro16,1; firmware 2103.100.6.0.0, iBridge 23.16.14242.0.0.
- M: Function 1: command 0006h (memory and bus master on), held BY_DRIVER by one agent, 51116915-C34B-4D8E-86DB-6A70F2E60DAC; the others only have it open to look (01h, 02h).
- M: Function 3: command **0000h**: memory decoding and bus master are both OFF, power state D0. **No driver holds it** (only 01h and 02h). I: the audio memory is free, but its registers cannot be read until memory decoding is switched on.
- M: VT-d: the unit at FED90000h is off, the one at FED91000h is **translating**. I: a buffer the T2 is to reach must be mapped through the PciIo of the very function that will access it; the address for the T2 may differ from the CPU's, and an unmapped one faults. Which function reads and writes the sound buffers, 1 or 3, therefore matters.
- M: Mailbox count register 00024401h; the four time words are all zero. I: the firmware has never given the T2 the time.
- M: The built-in keyboard and other USB devices hang on PCI 27.0/0.1, function 1. Text input is also on PCI 30.0, elsewhere.
- M: Verdict BUSY for the own way: a driver holds the bridge, USB or a keyboard goes through it, and one question stayed open (a text input without a path).

## 19. First session on the Mac, 23 December 2026, 10:30 (`/sound hello`, build 216e808d1166)

- M: The shared way works as far as `hello` goes: both queues opened, ALIVE came twice, every device answered, no message was misunderstood, both queues closed. Milliseconds, out and in: open 2 2, flush 1 1, close 2 2 (the limit for "slow" is 400). This answers 17.11 number 1: the T2's audio service accepts queues in the firmware's session, without a time ever told.
- M: Verdict before it: SHARED, sessions 0 of 4.
- M: All streams are `lpcm` at 48000, 1 frame a packet, one stream each way at most:

| Device | Latency in, out | Stream | Flags | Bytes a frame | Channels | Bits |
| --- | --- | --- | --- | --- | --- | --- |
| 21h Digital Mic | 40 + 114, 42 + 113 | in 22h | 4 | 12 | 3 | 24 |
| 25h Codec Output | 6 + 64, 41 + 90 | out 26h | 4 | 8 | 2 | 24 |
| 39h Speaker | 8 + 64, 11 + 71 | out 3Ah | 4 | 24 | 6 | 24 |
| 3Fh Bridge Loopback | 13 + 77, 30 + 90 | in 41h, out 40h | 4 | 8 | 2 | 24 |
| 48h Codec Input | 47 + 111, 0 + 64 | in 49h | 0Ch | 4 | 1 | 32 |

- M: The speaker's format is what 10.2 demands. Its ring and the table are not read by `hello`, so they are still to be seen (`up`).
- M: The microphone is signed 24 bits in the low part of 4 bytes, not the float 32 assumed in 13; 10.4 accepts it.
- Not yet known: whether the built-in keyboard went on working afterwards (the user is asked), and numbers 2 to 8 of 17.11.

## 20. SET_REMOTE_ACCESS 2 is refused, 23 December 2026, 10:31 and 10:33 (`/sound up`, build 216e808d1166)

- M: Twice, in the second and the third session since the start, everything of `up` went well until the last step: the shared memory has version 3, the mark 19870423h and its table at 4000h with 3 devices; the speaker is as 10.2 demands, its ring at 12C000h, 61800h bytes = 16640 frames. Then the T2 answered message 32 with value 2 with **status 6**. The session was closed in good order (close 2 2 ms) and the state is "not begun".
- M: No other answer had a status: `t2_must` prints any that is not 0.
- I: The same message with value 0, sent on the way out, was answered with status 0: otherwise the state would be DEAD. So the T2 knows the message, and objects to the value 2 or to the state it is in.
- By reading the code: the bytes sent are those of 5.2, the answer belongs to the question, and the status is read at the right place. The bytes on the wire were not logged.
- M: Only 3 of the 5 devices are in the table: Digital Mic and Codec Input are not.

What the 6 means is U. The Linux drivers never look at it (S), so they may get it too and work all the same. That fumeos stops there is its own decision (5.1, D).

What differs from Linux at this point: no time was ever told; function 3 is no bus master; no input stream is registered; no 0 was sent before the 2; the queues are the firmware's.

**Other drivers, read on 23 December 2026.** S: eight Linux drivers of one family (MCMrARM, t2linux, kekrby, deqrocks twice, AdityaGarg8, pierolenzo, kaiT2en) and one for illumos send the same 29 bytes with value 2 after the device list and the input streams, and none of them looks at the status in the answer: only a missing or wrong answer counts. The illumos one prints it, but no log of it was found. R: that one plays through the speakers of a MacBookPro16,1. U: whether the T2 answers them with 6 too, and what 6 means. No log of this answer was found anywhere.
A driver that asked for access without input streams is not known either (I: a possible reason, and the most expensive to try).
R (illumos): on a MacBookPro16,1 the T2 fell over at a START_IO of the microphone alone, shortly after a STOP_IO. So there is half a second between the two here.

**What fumeos does now (D)**, in `snd_accon` and `snd_play`:

1. A status for value 2 in `snd_up` is shown with the time it took, the bytes sent, the whole answer and the table's flags. The status of access off is always shown.
2. Then in the same session: 0, which must be answered with status 0, or the session ends as before; a second of polling; 2 again. If that is accepted, it was the order.
3. If it is refused again: [t2deny] keeps the status, and the session stays up. [t2acc] is 1, so every end still sends 0. Before the first sound comes one run with a silent ring: START_IO, the first message 4 (500 ms at most), STOP_IO, half a second. Only if all of that was answered well does the sound follow. A START_IO that is refused: SE_STATUS, no sound.
4. `/sound rec` is refused then (SE_STATUS) before anything is sent: no address of this Mac goes to a T2 that said no.
5. In the shared way, before going on after the second refusal: if input streams 0 to 4 of every entry are empty (`sd_empty`), 0, function 3 as bus master, 2 a third time. Accepted: it stays bus master for the session ([t2bmup]). Refused: it is switched off again.
6. If the silent run gives no clock (SE_NOTS), the sound is played blind: START_IO, at most 12000 frames written from ring frame 2880, STOP_IO after 340 ms, before the ring comes round.

**On the Mac, 23 December 2026, 11:01 (c92ce66e098b) and 11:14 (a0620a0868fe).**

- M: 2 is refused with status 6 every time, about 30 ms after it was sent; 0 is accepted each time. Neither a 0 before it, nor a pause, nor function 3 as bus master changes that. The table's flags are 0.
- M: START_IO of the speaker is accepted all the same, with status 0, and two messages 4 came within 500 ms. The last had host time 0, restarted 0 and sample time 33280.0, exactly two turns of the ring.
- M: the blind tones of `/sound test` were **heard**, 2 kHz, first left, then right. The first sound from fumeos's own driver on this T2. Function 3 was no bus master.
- M: `/sound off` was answered with status 0, and the queues closed in 2 ms each.
- I: status 6 does not stop the speaker. The host time is 0 because nobody told the T2 the time. Whether that is also why it never says restarted, and why it answers 6, is U.

**So since build 6486a7c75ea5 (D)**, in `snd_stamp`: in the shared way a first message 4 with restarted 0 is held. If the next one is a turn of the ring later, in frames exactly and in time within 40 ms, that is the clock, by our time of receipt. A message with restarted 1 is taken at once, as before. START_IO then has 1 s instead of 500 ms. A recording would lose its first turn (347 ms). `/sound test` prints when the first messages came and their frames.

**On the Mac, 11:22, build 6486a7c75ea5.** M: messages 4 came 39, 371 and 717 ms after START_IO, for frames 16640, 33280 and 49920. Both tones followed that clock and were heard clean, without clicks or gaps.

`/sound tune` (D): 8 s of music through the same path, more than 20 turns of the ring, to hear whether the clock holds. M, 11:56, build 1532fb5ad37b: played to the end, 8000 ms, no error; messages 4 at 39, 371, 718 and 1065 ms; the longest time between two looks was 22.9 ms.

Nothing is relaxed for 0, STOP_IO, START_IO or message 18.

**If the T2 refuses START_IO as well**: function 3 as bus master during message 32 alone, after a look at input streams 0 to 4 of every entry (`sd_stale` looks at stream 0 only). Registering an input is the last resort. Not: telling the T2 the time; in the shared way those registers belong to the firmware's session (17.7).

## 21. Sound for programs (`src/stream.inc`, 23 December 2026)

Service +A0, `sound(samples, frames)`: 48 kHz, 16 bits, two channels. fumeos copies the samples into a buffer of 32768 frames and returns how many it took; with 0 frames, how many were not yet heard; -1 if there is no sound. The session has to be up already (`/sound hello`, `/sound up`): a program cannot begin one.

- The first call starts the speaker with a silent ring and waits for the clock of section 20, up to a second. The end of the program, in whatever way, ends it: silence, STOP_IO. Half a second at least between a STOP_IO and the next START_IO.
- The ring is filled 50 ms ahead (beyond P_HI), in every service that waits and in the clock interrupt's turn. That turn only writes samples; it makes no call to the firmware.
- **The one exception to 17.2 (D):** a program that computes for a second without calling anything leaves the T2's messages lying. Then the turn makes one look, with all its calls to the firmware. The interrupted code was the program's, in ring 3, and the firmware's own handler is finished, so no call to the firmware is under way; it is as if the program had called a service. The turn's stack has 64 KB for the events that RestoreTPL lets in. Not tried on the Mac.
- If nobody had a turn in time, there is silence, and the sound goes on behind it. The filters and the cap at -20 dBFS are those of `/sound test`.
- When the program is over, one line in the log says how it went.

Tried in the simulator (`test/sound.py stream:`): what is heard is what was given, frame for frame. Nothing of it has run on the Mac.

- M (12:33 to 12:36, build bb73e109d8b5): four runs of programs on the Mac, among them a piano of 431392 frames (9 s): never too late, at most 23 ms between two looks, no error. What was heard has not been reported yet.

## 22. The microphone when the T2 refuses access (23 December 2026)

This Mac's T2 answers SET_REMOTE_ACCESS 2 with status 6 every time, and plays all the same (20). 10.4 closed `/sound rec` for that. It now opens under these conditions:

- `/sound test` (or another sound) has run and message 4 gave the time: [t2try] = 1. Otherwise SE_STATUS, and the T2 gets no address.
- With the microphone's entry in the table only the very same status passes, or 0. Any other ends the attempt, and the entry is taken back before anything was started.
- Half a second between any STOP_IO and the next START_IO, of either device (`snd_rest`). R (illumos): the T2 fell over at a START_IO of the microphone alone. Their later finding was that they had waited for the answer in an interrupt, which held back the answer itself; since then the microphone starts alone there. Ours waits at the prompt, not in an interrupt.
- Function 3 is a bus master only from the sign on to the end, as before.
- The rest of the ring's last page must still be zero at the end. If not, the T2 wrote too far, and `/sound rec` says so. More than that page is not looked at; behind it the IOMMU decides, if it translates for this device (U).
- `/sound rec` says that this T2 refused access and asks before it starts.

U: whether the T2 writes at all without access. Silence (peak -inf or nearly) or no message 4 would be the harmless ways to fail. The simulator cannot answer this.

## 23. Run from the other computer, 23 December 2026, 14:11 to 14:15 (build 871dc7b5044f, made once with `-DFARTEST`)

- M: `/sound hello`, `up`, `test`, `off` over the dev link, nobody at the Mac: no error, nothing misunderstood. Messages 4 at 37, 371 and 718 ms for frames 16640, 33280, 49920. Queues closed in 2 ms.
- M: SET_REMOTE_ACCESS 2 was answered with status 6 three times again, function 3 as bus master or not.
- M: with the session up the longest time between two looks was 284 ms, at the prompt, where the dev link is asked.
- `/sound rec` was not run: the stick had not been copied.

## 24. The first recording on the Mac, 23 December 2026, 16:19 (build 81aec8adc808)

- M: `/sound rec` after `/sound test`. SET_REMOTE_ACCESS 2 was answered with 6 as always. Then only one more status: 1, to message 18. fumeos ended the session with SE_STATUS, wiped the recording and showed no loudness. The Mac and its keyboard went on.
- By reading the code: `mic_on` sends message 18 before access 2, `mic_off` after it. So the refused message 18 was the second one, for the entry emptied by 7.4, and it was the first error of all. The first message 18, START_IO of the microphone, its clock and STOP_IO had therefore been accepted. M: the user saw the red sign.
- U: whether samples arrived, and how loud they were.
- S (Linux): no driver takes an input stream back that way, so nobody had seen this answer.

**So now (D)**, in `mic_off`: a status in the answer to that second message 18 is said and does not end the session. The entry is empty, function 3 stops being a bus master right after, the ring is never freed. A missing answer still ends the session.

## 25. The first complete recording on the Mac, 25 December 2026, 17:46 (build dabaeed2047d)

- M: `/sound hello`, `up`, `test`, `rec`, all by the user at the Mac. 3000 ms recorded, peak -28.1 dBFS, mean -67.0 dBFS, after the high-pass and before amplification. So the T2 writes samples although it refuses access: that U of section 22 is settled.
- M: messages 4 at 66, 414, 760 and 1107 ms for frames 16640, 33280, 49920, 66560.
- M: the second message 18 was answered with status 1 again and, as intended (24), did not end the session. Nothing was written behind the ring's last page as far as is looked at.
- M: the user chose to play it back; `snd_play` reported no error.
- M: the user, asked whether the voice was heard in the playback, said "rec worked". The low mean beside the peak (39 dB apart) was not looked into.
