# fumefs: implementation plan

A small encrypted file system for fumeos. ZFS's ideas (never overwrite, check everything) at the size of LMDB.
First in one file on the stick, later on a partition of the Mac's own disk. The format is the same in both.

## Goals

- After a power cut, the files are as they were before or after the last save, never in between.
- Damage and tampering are always noticed. Nothing is returned that was not checked.
- Without the key, the stick shows only the size of the area and that it is a fumefs.
- Programs reach files only through fumeos's services, never the blocks.

Left out on purpose: users and permissions, several writers, several disks, compression, links.

Known limits: an old copy of the whole area put back later cannot be told from the present one. Damage is
noticed, but repaired only where there is a second copy (superblocks, tree nodes). Backups stay necessary.

## Before it: what programs can reach

Encryption is worth nothing while a program can ask the firmware for the disk, or for fumeos's memory.

- The gate (src/protect.inc) lets programs call a list of firmware functions, not all but a few.
- Every address a program passes to one, or to a service, must lie in the program's own memory.
- No port or device access, except for a program the user has allowed at the keyboard.
- `install` (a changed fumeos) asks the user at the keyboard.
- The `cores` service runs a program's code on the other cores with no protection at all: it can read and write
  everything. It has to run there as limited as on the first core. Until it does, it stays off while a vault exists.
- Programs can read most of the memory outside fumeos, the firmware's disk buffers included, where the plain key
  and Wi-Fi files pass through. They get their own memory and what the firmware's tables need, no more.
- Of the firmware's functions the gate now accepts any address in firmware memory, returns from callbacks
  included. A callback may return only to where it was called from.
- Attack tests: programs that try each known way to a planted secret, run with every build.
- ARM has no such isolation: there the vault is closed while a program runs.

## Layers

    services: load save list ...      names and sizes as today; programs notice nothing
    files: src/fs.inc                 tree, files, transactions
    seal: src/seal.inc                encrypt and check a block; keys
    blocks: src/blk.inc               read, write, flush, within one area and never outside it
    a file on the stick  |  a partition

## Format, version 1

Blocks of 4096 bytes, little-endian, numbered from the start of the area. `tools/fumefs.py` is the reference
for every offset; what follows is why.

**Header (block 0, copy in the last block).** Not secret: magic, version, id of this file system, size, the
vault's certificate, its private key locked with the passphrase, the master key encrypted to the certificate,
and the master key again under a recovery code the user writes down. A SHA-256 tells a damaged copy without the
key; an HMAC under a key derived from the master key tells one that somebody changed. The copies are written one
after the other, so one is always whole.

**Superblocks (blocks 1 and 2, taking turns).** Generation, time, next file number, blocks in use, pointer to
the tree's root; sealed as a whole, so that not even the number of saves shows. At start the one with the highest
generation counts whose tree is whole. If that is not the newest, the user is told.

**Pointer (64 bytes).** Block, block of the second copy (or 0), length, kind, generation, 24-byte nonce, 16-byte
tag. Block numbers have 32 bits: areas up to 16 TB. The tag is in the pointer,
not beside the data, so a swapped or old block does not pass.

**Tree.** One copy-on-write B+tree for everything, a node per block, each node written twice:

| key | value |
|---|---|
| file number | size, times, kind |
| folder number + name | file number |
| file number + offset | the data itself up to 1 KB, else a pointer to a run of up to 64 KB |

Keys begin with their kind and have numbers with the highest byte first, so that comparing bytes puts them in
order. Data goes in pieces of 64 KB; the last one may be small enough to live in the tree. Both copies of a node
are the same bytes; the pointer's tag covers both block numbers.

**Encryption.** XChaCha20-Poly1305: fumeos has ChaCha20-Poly1305 already; the longer nonce can be random for
every write. A counter could repeat after a crash, and a repeated nonce gives the contents away. File system id,
block number, generation and kind are authenticated along with the data.

**Free space.** Not stored. It is found at start by walking the tree, so it cannot disagree with it. Blocks given
up in one generation are used again only two generations later, so the older superblock's tree stays whole.
64 blocks are for deleting only, so that a full area can be emptied. When there is no room, one save that changes
nothing lets go of what the last one gave up; then it is tried once more.

**Saving.** 1. new data and nodes to free blocks. 2. flush. 3. the older superblock. 4. flush.

## Keys

- Passphrase, slowed down (PBKDF2-HMAC-SHA256 to begin with), unlocks the vault's private key (P-256).
- That key unlocks the master key (ECDH, HKDF, ChaCha20-Poly1305). Others derive from it: data, superblocks.
- The owner's certificate, whose private key is never on the machine, signs secrets and versions of fumeos.
- Expired certificates give a warning, never a locked vault.
- New code: decrypting with a P-256 private key, HKDF for this use, XChaCha20. Checked against OpenSSL and the
  published test vectors.
- The owner's certificate has its place in the header, but is not used yet (step 7).

## Steps

Each ends with something that works and is tested on PC and ARM.

1. **Programs limited** (done on PC), as above. Done when every attack test fails to get the secret and the kept apps still run.
2. **tools/fumefs.py** (done: `test/fumefs.py`): create, list, read, write and check an area on the development computer. It settles the
   format, and later serves for backups and for copying files on and off.
3. **Blocks** (done: `src/blk.inc`, tested on PC and ARM, measured on the Mac): a preallocated file on the
   stick; sizes and flushing. `/disk` measures with runs of 4 KB to 1 MB (below).
   `/disk cut` saves as fumefs will while the stick is pulled out, and tells afterwards what is left of it.
4. **Reading in fumeos** (done: `src/fs.inc`, `src/seal.inc`, `/fumefs`; tested on PC and ARM in QEMU, not yet on the
   Mac): start, check, list and load what the Python tool wrote. See below.
5. **Writing in fumeos**: save, replace, delete. The Python tool checks every result.
6. **Hardening**: the tests below, until nothing gets through.
7. **Keys and the vault**: `/vault add|list|drop`, passphrase at start. API key and Wi-Fi password move in, and
   the plain files are removed only after they were read back.
8. **Documents and apps** move in. The old ones stay on FAT until the user says otherwise.
9. **The Mac's disk**: read-only look first; then a partition the user makes in Disk Utility after a backup.
   fumeos writes only to a partition with its own type and id.

### Step 4: `/fumefs`

The area is the file `\fumeos\area` on the stick, made with `tools/fumefs.py create` and copied there. `/fumefs` asks for the
passphrase and opens it, `/fumefs ls [PATH]` lists a folder, `/fumefs cat PATH` shows a text file, `/fumefs check` reads and
checks everything, `/fumefs close` wipes the keys and all that was read. `/reboot` and `/off` close it too.

- Nothing is written. The file is opened for reading only, and only while a command runs, so `/disk` can be used in between.
- Neither the model nor programs get at it: there is no service for it. On a PC it stays open while a program runs, behind
  the page tables. Where nothing keeps programs apart (ARM, a PC without the no-execute bit) it is closed before each one.
  A program may read the screen, so if `ls` or `cat` showed anything, the screen is cleared before a program starts.
- `/fumefs close`, `/reboot`, `/off`, a new version and fumeos's own restarts wipe the keys and what was read, and clear the
  screen of it. The one exception is the watchdog that restarts a Mac whose Wi-Fi driver hangs while starting.
- What `ls` and `cat` show stays out of fumeos's log, which the dev link sends to another computer. Notes and what `check`
  finds do go into it.

Limits: areas up to 4 GB; a tree of up to 8 levels; `check` up to 131072 files; passphrases up to 256 bytes, typed as they
were on the development computer; `cat` shows the first 16000 bytes, of files up to 4 MB, and only text. The recovery code
does not open an area here yet. Esc stops the work on the passphrase, but not what comes after it, nor `check`; our own Wi-Fi
driver has to wait for these as well. What was typed and shown also passes through the firmware's keyboard and screen buffers,
which fumeos cannot wipe: on ARM a later program could find it there.

The Mac's stick, a SanDisk, with a test file of 5 MB (2026-12-22). In a row in MB/s, the rest in ms:

| at a time | write | read | a save, flushed | the longest | read anywhere |
| --- | --- | --- | --- | --- | --- |
| 4 KB | 3.1 | 16.6 | 47 | 114 | 1.7 |
| 16 KB | 3.7 | 20.6 | 47 | 61 | 2.1 |
| 64 KB | 3.7 | 16.7 | 58 | 68 | 3.0 |
| 256 KB | 4.7 | 13.3 | 84 | 104 | 16.3 |
| 1 MB | 5.9 | 11.6 | 210 | 404 | 86.3 |

So 64 KB stays the size of a piece, and a save costs about 50 ms whatever its size: several small changes belong in
one. The FAT partition is 61 MB with 9 MB free, too little for a useful area: the stick needs a larger partition first.
Not tried on the Mac: `/disk cut`.

## Tests

- Power cut: record every write, cut after each one, also with unflushed writes lost or in another order, or
  half written. Afterwards the old or the new state must be there, whole.
- Damage: flip bits in every block in turn. Either the second copy serves, or the file is reported damaged.
- Swapped blocks, old blocks put back, superblocks mixed.
- Full: every operation at every number of free blocks. A failed save leaves the old file. Deleting works when full.
- Random operations, compared with a simple model in Python, for as long as wanted.
- The two implementations read each other's areas.

## Risks

- **A stick that says "written" too early.** No format survives that fully. Measured where possible; backups.
- **Jumping about in a FAT file is slow.** The firmware finds a place by walking the file's chain of clusters from
  the start, and our sticks have clusters of 512 bytes. In QEMU a jump in a file of 57 MB takes 8 to 17 ms whatever
  is read, and about 1 ms near its beginning. So: read much at once, keep tree nodes together and in memory, make
  new sticks with larger clusters. A partition of our own has no chain to walk.
- **The firmware's FAT driver** changes FAT's own tables when it likes. The file is allocated once at full size, so
  that saving never needs that. A partition of our own ends it.
- **A stick that misses a read**: the file is opened again and asked up to three more times (`blk_read` in `src/blk.inc`), and
  the console says so with the firmware's status. Writing is never repeated by itself.
  After a failed transfer the firmware may reset the stick, which then counts as a new device. So fumeos remembers its partition and
  looks for it among all volumes when the handle it was started from no longer answers (`stick_find` in `src/store.inc`).
- **A stick pulled out in the middle of a transfer** can crash the firmware itself: OVMF did in about one of 20 `/disk cut` in QEMU, inside
  its USB driver. The numbers already on the screen still count; restart, and type `/disk`. Whether the Mac's firmware does so is not known.
- **A block of 4 KB may arrive in part**: seen in QEMU, where the block crosses the end of a piece of the firmware's FAT cache. Hence the two
  superblocks in turn: the one being written may be lost, never the one before it.
- **A forgotten passphrase** means the data is gone, but for the recovery code.
- **Two implementations** can share a misunderstanding: hence published vectors for all cryptography.
