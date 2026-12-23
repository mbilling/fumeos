# An assembler inside fumeos

Step 1 is built (`src/asm.inc`). fumeos should be able to change itself: read its own source, change it, assemble
it and try the result, without another computer.

## What there is already

`install` puts in a new version with the user's yes, runs it on trial, and goes back if it fails; `/revert` goes
back by hand. Missing are the source on the stick and something that turns it into a program.

## A subset of NASM, not all of it

The subset is what fumeos's own source uses (counted 2026-12-22): 26,800 lines, 513 KB, about 150 instructions and
25 preprocessor commands (`%macro`, `%define`, `%if...`, `%rep`, `%assign`, `%rotate`, `%defstr`, `%substr`,
`%deftok`, `%include`), local labels, `equ`, `times`, `incbin`, `absolute` with `resb`. Anything else is an error
with a line number, never a guess. NASM itself is C and needs a C library; porting that is more than this subset.

**The test is exact:** the assembler inside fumeos must turn fumeos's source into the same bytes as NASM does.
So it also has to choose the short forms of jumps and constants as NASM does. And then the version it built must
build itself, to the same bytes again.
The build time in the program must be given from outside, or no two builds are alike.

## Steps

1. **The core** (done, `test/asm.py`): labels, data, the instructions, expressions; no macros. At once useful for apps: the model writes
   assembly instead of machine code in hex, with fewer mistakes and shorter answers.
2. **The preprocessor**, until the whole source gives NASM's bytes.
3. **The source on the stick**, and tools for the model: find, read a part, change a part, build. All of it is too
   much to read at once.
4. **The loop**: change, build, show the difference, the user's yes, trial, keep or go back.
5. **ARM**: `tools/arm.py` in fumeos's own assembly, or ARM versions only from another computer.

## Step 1, as built

Source whose first word is `asm` is assembled; anything else is hex, as before, so apps kept earlier still run. The
test takes fumeos's own source, with the macros expanded by NASM, and compares every byte: all of it is the same,
the assembler included. About 4,900 single instructions and 60 made-up programs are compared as well, and 1,600 pieces
of broken source must give an error and not a crash. Differences on purpose: a number that does not fit is an
error (NASM cuts it off with a warning), and AVX is not known.

Programs have two sections: `.text`, and `.data` (with `.bss` and `.rodata` in it) from the next page on. Every part starts
in `.text`. A new program's code is locked; writing to it is a fault that says so.

## Why not NASM itself

NASM is C and could be compiled against a small C library, to run as a program in fumeos. It would know everything. But
fumeos could not rebuild it without a C compiler, so the tool for changing the system would be the one part of it that
cannot be changed from inside. As an extra program, for AVX, it remains possible.

## Risks

- **The vault.** A version the model has written can read whatever fumeos can. The limits for programs do not hold
  it. So the vault must stay locked in a version that the owner has not signed (the owner's key is never on the
  machine), or the promise that the model never reaches it is gone. To be settled before the vault holds anything.
- **A change that breaks starting** is caught by the trial. One that damages files is not: hence fumefs's two states
  and backups first.
- **Drift**: changes made on the machine have to come back to the repository, over the dev link.
