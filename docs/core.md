# The core of fumeos

The aim: a small core that can be trusted, and everything else added from inside the running system, by typing or
speaking to the model. "No limits" applies to what can be added. It does not apply to what an addition may reach.

## What belongs to it

| Part | There | Missing |
| --- | --- | --- |
| Disk: create, read, change, delete | documents and apps as plain files on the stick; `list`, `load`, `save` | deleting from a program; fumefs, so that a power cut or damage cannot lose files ([plan](fumefs.md), steps 4 to 9) |
| Keyboard | yes, by the firmware | a driver of our own; mouse and trackpad |
| Microphone, speech | nothing | a sound driver (on a T2 Mac all sound goes through the T2 chip), then speech to text |
| Graphics | terminal, pixels at full resolution | acceleration; not needed for the core |
| Network | Wi-Fi by our own driver (Broadcom BCM4364), wired by the firmware, TCP, TLS 1.3 | drivers for wired USB adapters; the cause of the Wi-Fi drops; faster DHCP |
| Assembler | instructions, labels, data, byte for byte as NASM (`src/asm.inc`, PC only) | macros, the source on the stick, building fumeos in itself ([plan](assembler.md)) |
| LLM | Anthropic and OpenAI, tools, resuming after a crash | one that runs without a network, much later if at all |

Not in the list, but the rest leans on them:

- **Limits**: what a program can reach. There on PC, not on ARM.
- **Going back**: a new fumeos runs on trial and is undone if it fails. There for fumeos, missing for drivers.
- **The vault**, with a passphrase at start. Missing.
- **Extensions**: a way to add a driver or a feature without replacing fumeos. Missing.
- **Clock**: the right time, which certificates need. There, from the firmware and corrected from the network.
- **A log** of what was added, by whom and what it was allowed. There is a log, but not of this.
- **Backup** of the stick, off the machine. Missing.
- **Power and heat**: restart is there; battery, sleep and fans are the firmware's.

## Rules of safety

What must hold, and whether it does.

1. **The model never gets a secret.** It sees only what a tool returns, and no tool returns the API key, the Wi-Fi
   password or the vault. *Now:* programs cannot reach the files or fumeos's memory on PC. On ARM they can.
2. **Secrets are in the vault from the first start**, never in plain files. *Now: no.* `\fumeos.key` and
   `\fumeos\wifi` are plain text; whoever has the stick has them.
3. **Nothing left over from one program reaches the next.** *Now:* so on PC. Program memory, stack,
   output buffer and registers are cleared before each start, memory a program asks for is zeroed, and when a
   service returns the program finds its own values in the registers again. Two gaps: a program can read the screen, with what was written there before;
   and on ARM only program memory and output buffer are cleared.
4. **Reading is granted, not assumed.** *Now:* so on PC (`src/ask.inc`). fumeos asks at the keyboard before a program
   reads or replaces a document it did not make, sees the names of the documents, or contacts a host; also for each
   host a redirect leads to. Yes and no hold for the run. A kept app can get "always", which is tied to the SHA-256 of
   its source, so a changed app is asked about again; `/allowed` lists these, `/allowed reset` takes them back. What is
   left: a program that was given a document and a host can send the one to the other. Whether a missing document
   exists is told without asking. The list is a plain file on the stick, so whoever has the stick can change it.
   On ARM nothing is asked: programs there could go around it.
5. **What comes from outside is data.** Web pages, files and what programs print can contain instructions meant for
   the model. *Now:* nothing marks them. The defence cannot be the model's good sense; it is that rules 1, 2 and 4
   hold even when the model is fooled.
6. **The user's yes is given at the keyboard**, to a question fumeos writes itself, and no program can press the key.
   Not by voice: a loudspeaker can say yes as well. *Now:* so for a new fumeos, documents and hosts.
7. **A changed fumeos gets no secrets** until the owner has signed it, with a key that is never on the machine.
   *Now:* no such check. It has to be there before the vault holds anything.
8. **Everything added can be taken out again**, also when the machine no longer starts. *Now:* so for fumeos.

9. **Code in memory cannot be changed, and data cannot be run.** *Now:* so on PC for new programs. The assembler puts
   `.text` and `.data` on separate pages; code is readable and runs, data is writable and does not. No service or
   firmware function writes to the code for a program either. Exceptions: hex, and kept apps without sections (from
   before this), where both are one region; and fumeos's own image, which is writable to itself.

Speech is sent to a provider if it is turned into text there: a microphone that is on needs a light on the screen that
no program can hide, and a key to talk rather than listening all the time.

## Extending it: three kinds

1. **Programs**, as now: limited, stopped with Ctrl+Q, kept if liked.
2. **Drivers**: also limited, each with a list of what it may touch: one device, its registers, its own memory.
   A device that moves data by itself (DMA) can write anywhere unless the machine's IOMMU (VT-d) holds it. Without
   that, a driver is as powerful as fumeos and must be treated like kind 3. Whether the Mac's firmware leaves VT-d
   usable is not known yet.
3. **fumeos itself**: from source, built by its own assembler, on trial, signed by the owner to open the vault.

## Order

1. Programs start with clean memory and see nothing of the one before (rule 3). Done on PC, but for the screen.
2. Documents and hosts are granted to a program (rule 4). Done on PC.
3. fumefs steps 4 to 7: reading, writing, hardening, the vault (rules 2 and 7). After it no secret is in a plain file.
4. The assembler's macros, then the source on the stick: fumeos builds itself.
5. Drivers as extensions; the first one a wired USB adapter, since a second way to the network helps everything else.
6. Sound on the T2, then the microphone, then speech.
7. ARM gets the same limits.

Speech comes late because it depends on the hardest driver, not because it matters less.
