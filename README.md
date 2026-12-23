# fumeos

A UEFI program that boots a computer straight into a conversation with a model. You say
what you want to do; the model plans it, writes machine code for each step, tests it, and
launches the result. When you quit, you choose whether to keep it. There is no
kernel, libc or compiler on the machine.

There are two builds of one source, and one stick carries both:

| Build | For | Size | Made by |
| --- | --- | --- | --- |
| `BOOTX64.EFI` | PCs (x86-64) | 52 KB | `nasm`, which emits the `.EFI` file directly |
| `BOOTAA64.EFI` | 64-bit ARM machines (AArch64) | 84 KB | `tools/arm.py`, which translates the same assembly to AArch64 and uses GNU `as` and `ld` |

On each machine the model writes that machine's code.

## Download

Each [release](https://github.com/mbilling/fumeos/releases) has two ready stick images, built and tested
from this source by `.github/workflows/release.yml`: `fumeos-pc-x86_64.img.gz` for PCs and
`fumeos-arm64.img.gz` for 64-bit ARM machines with UEFI firmware. Write one to a USB stick (balenaEtcher
reads `.img.gz` directly) and boot it. They start empty: paste an Anthropic or OpenAI API key on first boot.
`make release` builds the same images locally.

## Run it

    make run         # boot the USB image on a virtual PC; paste a key, pick a model, talk
    make run-arm     # the same stick on a virtual 64-bit ARM machine
    make test        # crypto unit tests, then a full boot against a mock API
    make test-arm    # the same for the ARM build, in the ARM machine
    make test-live   # boot the real image against api.anthropic.com with a bogus key (expects a 401)
    make             # just build/BOOTX64.EFI; needs only nasm
    make usb         # build/fumeos.img, a 64 MB bootable stick with both builds; needs python3 too

`make run` quits with Ctrl-C. It also opens the machine's screen in your browser, which is where graphics
show up; the terminal carries text only. The page's "sound" button plays the PC speaker (the ARM machine has none). Both take keys. The page is reachable from this computer only, with
a new password each run; `PORT=7000 make run` moves it off port 6080. `NIC=e1000e make run` uses an Intel network card. The container runs
QEMU with OVMF firmware, blank NVRAM, no disk, and the image attached as a USB stick on an xHCI port.
`make run-arm` uses QEMU's `virt` ARM machine with AAVMF firmware, virtio network and graphics. The ARM build
needs the ARM binutils; when they are not installed, `make` builds it in the container.

For a real PC, write `build/fumeos.img` to a stick (this erases it), disable Secure Boot, enable the
UEFI network stack (often under "PXE"), plug in Ethernet and boot the stick. An ARM machine with UEFI firmware
boots the same stick. Apple Silicon Macs do not: they have no UEFI firmware (see Limits).

At the prompt, type a goal ("I would like to write a letter"), or:

| Command | Effect |
| --- | --- |
| `/apps` | list the apps you kept |
| `/run NAME`, `/drop NAME` | run one without the model, or delete it |
| `/ipconfig`, `/ping HOST` | the network address, router and card; whether a machine answers and how fast |
| `/disk`, `/disk cut` | how fast the stick is; whether it keeps what it says it saved when it is pulled out |
| `/fumefs` | open the encrypted area on the stick, for reading only (it asks for the passphrase); then `/fumefs ls [PATH]`, `/fumefs cat PATH`, `/fumefs check`, `/fumefs close`. The area is made with `tools/fumefs.py` ([plan](docs/fumefs.md)) |
| `/curl URL [NAME]` | fetch a page and show it, or save it as the document NAME |
| `/allowed` | which apps may reach which documents and hosts without asking; `/allowed reset` takes it back (PC) |
| `/sound`, `/sound hello`, `up`, `test`, `rec`, `off` | is the T2 chip's sound free to use (reading only); our own driver for it. On a MacBookPro16,1 `hello` works and `up` is refused by the T2 so far, so there is no sound of our own yet. If the firmware uses the chip, only through the firmware's own driver beside the keyboard, and `hello` has to end well first (PC) |
| `/sound beep`, `/sound look` | a tone from an Intel Mac's own firmware; find the driver of its T2 chip's channel and copy it to the dev link or the stick (PC) |
| `/help` | list the commands and keys |
| `/new` | forget the conversation |
| `/model`, `/key`, `/off` | switch model (`/model reset`: ask at the next start), replace the key, shut down |

While it works you see the model's own summary of its thinking (cyan), each line of code as it is
written, and a running timer whenever nothing else is moving. Esc cancels a request. Ctrl+Q force-quits an app. Kept apps are source text in `\apps`, and what they
save goes in `\docs`, both on the stick. Apps are machine code, so each build lists only its own
(`.hex` for PCs, `.a64` for ARM); documents are shared.

## Starting up

On a PC with a graphics screen fumeos opens with its name, ray-marched, and connects behind it. A panel asks for
what is missing: the Wi-Fi network and its password (Macs with the Broadcom chip), the provider and API key, the
model. Tab and the arrow keys move, Enter chooses, Esc goes to the terminal, which asks the same things in text.
Any key cuts the opening short. What was answered is kept on the stick and not asked again.

## How it works

| File | Contents |
| --- | --- |
| `src/fumeos.asm` | PE header by hand, startup, main loop, variables |
| `src/net.inc` | DHCP via firmware, TCP via firmware, DNS, HTTP/1.1 |
| `src/tls.inc`, `src/crypto.inc` | TLS 1.3 client: X25519, ChaCha20-Poly1305, ECDSA certificate checks |
| `src/chat.inc`, `src/json.inc` | Messages API and Responses API, streaming, conversation history |
| `src/asm.inc` | the assembler: a subset of NASM, byte for byte ([plan](docs/assembler.md); PC) |
| `src/exec.inc` | hex loader, fault and timeout handling |
| `src/apps.inc`, `src/store.inc` | parts, launching and keeping apps, services for apps, files |
| `src/blk.inc` | blocks within one file on the stick, for the encrypted file system; measuring the stick |
| `src/fs.inc`, `src/seal.inc`, `src/fscmd.inc` | reading the encrypted file system; its cryptography; the command `/fumefs` |
| [docs/core.md](docs/core.md) | what the core is, what is missing, the rules of safety |
| `src/t2.inc`, `src/t2chan.inc`, `src/sound.inc` | the T2 chip's channel; speakers and microphone over it (PC); `docs/t2-audio.md` |
| `src/chime.inc` | `/sound`: the firmware's own tone on an Intel Mac, and a look at the driver of its T2 chip (PC) |
| `src/protect.inc`, `src/limit.inc` | ring 3 and page tables for programs; the few firmware functions they may call (PC) |
| `src/journal.inc` | resuming after a crash |
| `src/gterm.inc`, `src/splash.inc`, `src/setup.inc` | the console drawn in pixels; the ray-marched opening picture, on the other cores, and the setup panel before it (PC) |
| `src/prompt.txt`, `src/prompt-arm.txt`, `src/tools.json`, `src/tools-openai.json` | what the model is told, per machine; the tools in each API's shape |
| `tools/arm.py` | the x86-64 to AArch64 translator for the ARM build |
| `tools/fumefs.py`, `tools/vaultcrypt.py` | the encrypted file system fumeos is getting ([plan](docs/fumefs.md)), on the development computer: create, list, copy on and off, check |
| `src/arm/exec.s` | the ARM parts written by hand: running a program, catching its faults, the deadline |

On a PC the model writes assembly in NASM's syntax, without macros. On ARM, and in older kept apps, it is
hex bytes plus a few tokens (`:label`, `%label`, `!label`, `&label`, `"text"`,
`'text'`), so it never has to count jump distances. On ARM, eight hex digits are one instruction word,
and `word@label` fills in the word's branch or address offset. CPU exceptions and overruns are caught and sent
back with registers, and the model can fix its code. Each program starts in cleared memory.

TLS is built in because stock OVMF firmware offers no ECDHE cipher suites, and the API requires them.

## Limits

- fumeos never calls ExitBootServices: firmware still drives the network, USB and screen.
- Network: wired through the firmware, Wi-Fi only on Macs with the Broadcom BCM4364. The key picks the API: one starting `sk-ant-` talks to Anthropic, any other to
  OpenAI (the Responses API, offering gpt-5 and later; gpt-6.3-astra comes first).
- With an Anthropic key the model can search the web and read pages (Anthropic's `web_search` and `web_fetch`, run on
  Anthropic's side), so it can look up specs instead of building from memory. fumeos shows each lookup
  as `[searching the web: ...]` or `[reading ...]`. Searches cost $10 per 1,000 on top of tokens; at most
  5 searches and 10 page reads per turn. If the key's organization has the web tools turned off,
  fumeos says so once and carries on without them.
- The key is stored unencrypted in `\fumeos.key` on the stick. You can also put it there by hand.
- Model code runs with no approval step. On a PC it cannot reach disks, files other than documents, devices
  or firmware settings. Replacing fumeos, reading or replacing a document the program did not make, seeing
  the documents' names and contacting a host each need a yes at the keyboard. On ARM only the prompt says so.
  This is new and has not been reviewed by anyone else: use a machine you can afford to lose.
- Ctrl+Q works while an app is in its own code or waiting in the `key` service, not while it is stuck
  inside a firmware call.
- Saving a document replaces the old file, so losing power mid-save can lose it.
- Programs run in ring 3 behind their own page tables and cannot read or write fumeos
  or the firmware. They may call a short list of firmware functions, each of which checks the addresses it is
  given (`src/limit.inc`). They run on one core: code on the others would have no such limits.
  If the machine does go down, the next boot offers to resume the conversation (`\fumeos.jrn`).
- The ARM build has no such isolation yet. Programs run at the firmware's own privilege level on the
  firmware's stack. Their faults and timeouts are caught and reported, but a stray store can corrupt the
  firmware, and then only the crash journal helps (`\fumeos.jra`). Its random numbers come from the
  firmware's RNG, or from timer jitter where there is none.
- Apple Silicon Macs boot neither build: they have no UEFI firmware and no driver the firmware could lend
  for their USB, keyboard or network. That needs Asahi Linux's m1n1 and U-Boot underneath, and is not done yet.
- Trusted roots are GTS Root R4 and ISRG Root X2 (`tools/gentables.py`). If the API moves to another
  CA, connections fail until that is updated.
- Conversations live in memory only; kept apps and documents survive a reboot.
- `make usb` and `make run` update fumeos inside `build/fumeos.img` and keep the key, apps and documents.
  `make clean` deletes the image with everything on it.

## License

MIT; see [LICENSE](LICENSE).
