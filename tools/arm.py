#!/usr/bin/env python3
"""Translate fumeos's assembly to AArch64, one instruction at a time.
usage: arm.py main.asm out.bin [nasm flags...]      needs nasm (as preprocessor) and GNU as for AArch64

nasm expands the macros (with ARM defined); every x86 instruction then becomes its AArch64 equivalent.
No optimiser and no register allocator: registers are mapped one to one, rsp is an ordinary register
(x28) pointing to a stack of its own, and the carry flag keeps its x86 meaning (set on borrow).
Hand-written AArch64 comes in through `a64file "name"`; its symbols are shared, with f_ in front.
Needs ARMv8.4 (cfinv)."""
import os, re, subprocess, sys
src, out, flags = sys.argv[1], sys.argv[2], sys.argv[3:]
base = 0
if flags[:1] == ['--base']: base, flags = int(flags[1], 0), flags[2:]
here = os.path.dirname(os.path.abspath(src)) or '.'
text = subprocess.run(['nasm', '-E', '-DARM', *flags, os.path.basename(src)], cwd=here, check=True, capture_output=True, text=True).stdout

R64 = 'rax rcx rdx rbx rsp rbp rsi rdi r8 r9 r10 r11 r12 r13 r14 r15'.split()
ARM = [9, 10, 11, 19, 28, 20, 21, 22, 12, 13, 14, 15, 23, 24, 25, 26]
REG = {}                                            # name -> (arm number, size, low bit)
for n, a in zip(R64, ARM): REG[n] = (a, 64, 0)
for n, a in zip('eax ecx edx ebx esp ebp esi edi'.split(), ARM): REG[n] = (a, 32, 0)
for n, a in zip('ax cx dx bx sp bp si di'.split(), ARM): REG[n] = (a, 16, 0)
for n, a in zip('al cl dl bl spl bpl sil dil'.split(), ARM): REG[n] = (a, 8, 0)
for n, a in zip('ah ch dh bh'.split(), ARM): REG[n] = (a, 8, 8)
for i in range(8, 16):
    for s, z in (('d', 32), ('w', 16), ('b', 8)): REG[f'r{i}{s}'] = (ARM[i], z, 0)
SIZES = {'byte': 8, 'word': 16, 'dword': 32, 'qword': 64}
M64 = (1 << 64) - 1

# ---- parsing ----
def split(s, sep=','):                              # at top level, outside quotes and brackets
    r, cur, q, d, i = [], '', None, 0, 0
    while i < len(s):
        c = s[i]
        if q:
            cur += c
            if c == '\\' and q == '`': i += 1; cur += s[i]
            elif c == q: q = None
        elif c in '\'"`': q = c; cur += c
        elif c in '([': d += 1; cur += c
        elif c in ')]': d -= 1; cur += c
        elif c == sep and d == 0: r.append(cur.strip()); cur = ''
        else: cur += c
        i += 1
    if cur.strip() or r: r.append(cur.strip())
    return r
def string(s):                                      # a quoted nasm string -> bytes, or None
    if len(s) < 2 or s[0] not in '\'"`' or s[-1] != s[0] or s[0] in s[1:-1].replace('\\' + s[0], ''): return None
    if s[0] != '`': return s[1:-1].encode()
    o, i, b = bytearray(), 0, s[1:-1]
    while i < len(b):
        if b[i] != '\\': o += b[i].encode(); i += 1; continue
        c = b[i+1]; i += 2
        if c == 'x': o.append(int(b[i:i+2], 16)); i += 2
        else: o += {'n': b'\n', 'r': b'\r', 't': b'\t', '0': b'\0', 'e': b'\x1b'}.get(c, c.encode())
    return bytes(o)

equ, scope, bss = {}, '', None                      # numeric constants; last global label; bss offset
def name(s):                                        # nasm label -> assembler symbol
    if s.startswith('..@'): return 'f_m' + s[3:].replace('.', '__')
    if s.startswith('.'): s = scope + s
    return 'f_' + s.replace('.', '__').replace('$', '_').replace('~', '_')
TOK = re.compile(r"'(?:[^'])*'|\"[^\"]*\"|`[^`]*`|0[xX][0-9a-fA-F_]+|0b[01_]+|[0-9][0-9a-fA-F_]*h|\d+|\$\$|\$|[A-Za-z_.?@~][\w.$@?~#]*|<<|>>|//|%%|.")
def expr(s):                                        # -> int if it is a constant, else assembler text
    o, sym = [], False
    s = re.sub(r"('[^']*'|\"[^\"]*\"|`[^`]*`)|\?", lambda m: m.group(1) or '', s)   # nasm's ? marks, not those in quotes
    for t in TOK.findall(s):
        if t.isspace(): continue
        b = string(t)
        if b is not None: o.append(str(int.from_bytes(b, 'little')))
        elif t == '$': o.append('.'); sym = True
        elif t == '$$': o.append('f_base'); sym = True
        elif re.match(r'0[bB]|0[xX]|\d', t): o.append(str(int(t.replace('_', ''), 0)))
        elif re.match(r'~.+', t): o.append('~'); r = expr(t[1:]); o.append(f'({r})'); sym |= not isinstance(r, int)
        elif re.match(r'[A-Za-z_.@]', t):
            if t in ('rel', 'abs'): continue
            if t in equ: o.append(f'({equ[t]})')
            else: o.append(name(t)); sym = True
        else: o.append(t)
    j = ' '.join(o)
    return j if sym else int(eval(j.replace('/', '//').replace('////', '//')))

class Mem:
    def __init__(s, body, size): s.size = size; s.base = s.index = None; s.scale = 1; s.disp = 0; s.lab = None; s.syms = []; s.parse(body)
    def parse(s, b):
        b = re.sub(r'^\s*rel\s+', '', b); parts = []; cur = ''; sign = 1; d = 0
        for c in b + '+':
            if c in '([': d += 1
            if c in ')]': d -= 1
            if c in '+-' and d == 0 and cur.strip() and cur.strip()[-1] not in '*/(': parts.append((sign, cur.strip())); cur = ''; sign = -1 if c == '-' else 1
            elif c == '-' and not cur.strip(): sign = -sign
            else: cur += c
        for sg, p in parts:
            m = re.match(r'^(\w+)\s*\*\s*(.+)$', p); m2 = re.match(r'^(.+?)\s*\*\s*(\w+)$', p)
            if p in REG:
                assert sg == 1
                if s.base is None: s.base = p
                else: assert s.index is None, b; s.index = p
            elif m and m[1] in REG: s.scaled(m[1], expr(m[2]))
            elif m2 and m2[2] in REG: s.scaled(m2[2], expr(m2[1]))
            else:
                e = expr(p)
                if isinstance(e, int): s.disp += sg * e
                else: s.syms.append((sg, e))
        pos = [e for g, e in s.syms if g > 0]; rest = [('+' if g > 0 else '-') + f' ({e})' for g, e in s.syms]
        if s.syms:                                  # one label plus a difference of others: keep the difference together
            rest.remove(f'+ ({pos[0]})'); s.lab = f'({pos[0]})' + (f' + (0 {" ".join(rest)})' if rest else '')
    def scaled(s, r, k):
        if k == 1 and s.base is None: s.base = r
        else: assert s.index is None; s.index, s.scale = r, k

def operand(s):
    s = re.sub(r'\s+', ' ', s.strip()); m = re.match(r'^(byte|word|dword|qword)\b\s*(.*)$', s); size = None
    if m: size, s = SIZES[m[1]], m[2]
    if s.startswith('['): return Mem(s[1:-1], size)
    if s in REG: return s
    if re.match(r'^xmm\d+$', s): return s
    return ('imm', expr(s), size)
isreg = lambda o: isinstance(o, str) and o in REG
isxmm = lambda o: isinstance(o, str) and o.startswith('xmm')
ismem = lambda o: isinstance(o, Mem)
isimm = lambda o: isinstance(o, tuple)

items = []                                          # ('label',sym) ('data',lines) ('ins',op,args)
def add(line):
    global scope, bss
    m = re.match(r'^([A-Za-z_.?@][\w.$@?~#]*)\s*:\s*(.*)$', line)
    if m and not m[1].lower() in ('times',):
        lab, line = m[1], m[2]
        if not lab.startswith('.'): scope = lab
        if bss is not None: equ_bss[name(lab)] = bss
        else: items.append(('label', name(lab)))
        if not line: return
    op, _, rest = line.partition(' '); op = op.lower(); rest = rest.strip()
    m = re.match(r'^([\w.]+)\s+equ\s+(.*)$', line)
    if m:
        if bss is not None and m[2].replace(' ', '') == '$-bss': equ[m[1]] = bss; return
        v = expr(m[2])
        if isinstance(v, int): equ[m[1]] = v
        else: items.append(('data', [f'.set {name(m[1])}, {v}']))
        return
    if op == 'times':
        m = re.match(r'^\(\(\((\w+)\) - \(\(\$-\$\$\) % \((\w+)\)\)\) % \((\w+)\)\)\s+(.*)$', rest)
        if m:                                       # the align and alignb macros
            k = int(m[1], 0)
            if bss is not None: bss = -(-bss // k) * k
            else: items.append(('data', [f'.balign {k}']))
            return
        m = re.match(r'^(\w+)\s*-\s*\(\$-\$\$\)\s+db\s+0$', rest)
        if m: items.append(('data', [f'.org {int(m[1], 0)}, 0'])); return
        n, what = re.match(r'^(\(.*\)|\S+)\s+(db.*|nop)$', rest).groups()
        if what == 'nop': return                    # alignment padding; [sectalign] does that
        n = expr(n); items.append(('data', [f'.fill {n}, 1, {expr(what[3:])}'])); return
    if op.startswith('['):
        body = line.strip('[]').split()
        if body[0] == 'section' and body[1] == '.bss': bss = 0
        elif body[0] == 'absolute': bss = 0
        elif body[0] == 'sectalign' and bss is None: items.append(('data', [f'.balign {body[1]}']))
        elif body[0] == 'sectalign': bss = -(-bss // int(body[1])) * int(body[1])
        return
    if op in ('bits', 'default', 'org'): return
    if op == 'absolute': bss = 0; return
    if op in ('resb', 'resw', 'resd', 'resq'):
        m = re.match(r'^\(\(\((\w+)\) - \(\(\$-\$\$\) % \((\w+)\)\)\) % \((\w+)\)\)$', rest)
        if m: k = int(m[1], 0); bss = -(-bss // k) * k; return      # alignb
        bss += expr(rest) * {'b': 1, 'w': 2, 'd': 4, 'q': 8}[op[3]]; return
    if op in ('db', 'dw', 'dd', 'dq'):
        size, o = {'b': 1, 'w': 2, 'd': 4, 'q': 8}[op[1]], []
        for a in split(rest):
            a = a.strip('{}'); b = string(a)
            u = re.match(r'^__\?utf16\?__\((.*)\)$', a)
            if u: b = string(u[1]).decode().encode('utf-16le')
            if b is not None:
                b = b.ljust(-(-len(b) // size) * size, b'\0'); o.append('.byte ' + ','.join(map(str, b)) if b else '')
            else:
                v = expr(a); v = v & ((1 << 8*size) - 1) if isinstance(v, int) else v
                o.append({1: '.byte', 2: '.2byte', 4: '.4byte', 8: '.8byte'}[size] + f' {v}')
        items.append(('data', o)); return
    if op == 'incbin': items.append(('data', [f'.incbin "{os.path.join(here, string(split(rest)[0]).decode())}"'])); return
    if op == 'a64file': items.append(('a64', os.path.join(here, string(rest).decode()))); return
    if op in ('rep', 'repe', 'repne'): op += ' ' + rest; rest = ''
    args = [a if op == 'armcall' else operand(re.sub(r'^(short|near)\s+', '', a)) for a in split(rest)]
    items.append(('ins', op, args, scope, line))
equ_bss = {}
pending = [m.groups() for m in re.finditer(r'^\s*([A-Za-z_][\w]*)\s+equ\s+([^$\n]*)$', text, re.M)]
for _ in range(10):                                 # constants may be defined after their first use
    for n, v in pending:
        if n not in equ:
            try:
                r = expr(v)
                if isinstance(r, int): equ[n] = r
            except Exception: pass
for line in text.split('\n'):
    line = line.strip()
    if line and not line.startswith('%'): add(re.sub(r'\t', ' ', line))

# ---- which flags matter after each instruction: C, and Z standing for Z, N and V ----
BR = {'je': 'Z', 'jz': 'Z', 'jne': 'Z', 'jnz': 'Z', 'js': 'Z', 'jns': 'Z', 'jge': 'Z', 'jl': 'Z', 'jg': 'Z', 'jle': 'Z',
      'jc': 'C', 'jb': 'C', 'jnc': 'C', 'jae': 'C', 'ja': 'CZ', 'jbe': 'CZ'}
USE = {**BR, 'adc': 'C', 'sbb': 'C', 'cmc': 'C', 'setc': 'C', 'cmovb': 'C', 'cmova': 'CZ', 'sete': 'Z', 'setnz': 'Z', 'setne': 'Z',
       'ret': 'CZ', 'call': 'CZ', 'repe cmpsb': 'CZ', 'repe cmpsq': 'CZ', 'repne scasb': 'CZ'}
DEF = {**{k: 'CZ' for k in 'add sub cmp and or xor test neg adc sbb shl shr imul mul div'.split()},
       'inc': 'Z', 'dec': 'Z', 'stc': 'C', 'clc': 'C', 'cmc': 'C', 'bt': 'C', 'armcall': 'CZ'}
where = {it[1]: i for i, it in enumerate(items) if it[0] == 'label'}
live = [set() for _ in range(len(items) + 1)]       # live before item i
after = [set() for _ in items]
changed = True
while changed:
    changed = False
    for i in range(len(items) - 1, -1, -1):
        it = items[i]; nxt = live[i + 1]
        if it[0] != 'ins': new = set(nxt); a = nxt
        else:
            op, args = it[1], it[2]; a = set()
            if op in BR or op == 'jmp':
                t = args[0]; a |= live[where[t[1]]] if isimm(t) and t[1] in where else {'C', 'Z'}
            if op not in ('jmp', 'ret'): a |= nxt
            new = (a - set(DEF.get(op, ''))) | set(USE.get(op, ''))
        after[i] = set(a)
        if new != live[i]: live[i] = new; changed = True

# ---- emission. x16 x17 x8 x7 are scratch ----
O = []
e = O.append
def x(n, size=64): return f'{"x" if size == 64 else "w"}{n}' if n != 31 else ('xzr' if size == 64 else 'wzr')
def movi(r, v, size=64):
    if not isinstance(v, int):
        e(f'ldr {x(r, size)}, 771f'); e('b 772f'); e(f'771: .{"8" if size == 64 else "4"}byte {v}'); e('772:'); return
    v &= M64 if size == 64 else 0xFFFFFFFF
    hw = [(v >> s) & 0xFFFF for s in range(0, size, 16)]
    if sum(h == 0xFFFF for h in hw) > sum(h == 0 for h in hw):
        k = next((i for i, h in enumerate(hw) if h != 0xFFFF), 0); e(f'movn {x(r, size)}, #{hw[k] ^ 0xFFFF}, lsl #{16*k}'); skip = 0xFFFF
    else:
        k = next((i for i, h in enumerate(hw) if h), 0); e(f'movz {x(r, size)}, #{hw[k]}, lsl #{16*k}'); skip = 0
    for i, h in enumerate(hw):
        if i != k and h != skip: e(f'movk {x(r, size)}, #{h}, lsl #{16*i}')
def bitmask(v, size):                               # encodable as a logical immediate?
    v &= (1 << size) - 1
    if v in (0, (1 << size) - 1): return False
    for w in (2, 4, 8, 16, 32, 64):
        if w > size: break
        p = v & ((1 << w) - 1)
        if all((v >> s) & ((1 << w) - 1) == p for s in range(0, size, w)) and p not in (0, (1 << w) - 1):
            r = p
            for _ in range(w):
                if (r & (r + 1)) == 0: return True
                r = (r >> 1) | ((r & 1) << (w - 1))
    return False
def addi(d, n, v, size=64):                         # d = n + v, no flags; clobbers d or x7
    X = lambda r: x(r, size)
    op, a = ('sub', -v) if v < 0 else ('add', v)
    if v == 0:
        if d != n or size == 32: e(f'mov {X(d)}, {X(n)}')
    elif a < 4096: e(f'{op} {X(d)}, {X(n)}, #{a}')
    elif a < 1 << 24:
        e(f'{op} {X(d)}, {X(n)}, #{a >> 12}, lsl #12')
        if a & 4095: e(f'{op} {X(d)}, {X(d)}, #{a & 4095}')
    else: movi(7, v, size); e(f'add {X(d)}, {X(n)}, {X(7)}')
def addr(m, d):                                     # address of m into x<d>
    if m.lab is not None:
        assert m.base is None and m.index is None, vars(m)
        e(f'adrp x{d}, {m.lab}+{m.disp}'); e(f'add x{d}, x{d}, :lo12:{m.lab}+{m.disp}'); return
    cur = None
    if m.base: cur = REG[m.base][0]; assert REG[m.base][1] == 64
    if m.index:
        i = REG[m.index]; assert i[1] == 64; s = m.scale
        if cur is None: e(f'mov x{d}, #0' if 0 else f'lsl x{d}, x{i[0]}, #{s.bit_length()-1}')
        else: e(f'add x{d}, x{cur}, x{i[0]}, lsl #{s.bit_length()-1}')
        cur = d
    if cur is None: movi(d, m.disp); return
    addi(d, cur, m.disp)
def ref(m, size, d=8):                              # assembler operand for m, using x<d> if needed
    if m.lab is None and m.base and not m.index:
        b = REG[m.base][0]
        if -256 <= m.disp < 256 or (0 <= m.disp < 4096 * size // 8 and m.disp % (size // 8) == 0): return f'[x{b}, #{m.disp}]'
    addr(m, d); return f'[x{d}]'
LD = {8: 'ldrb', 16: 'ldrh', 32: 'ldr', 64: 'ldr'}; ST = {8: 'strb', 16: 'strh', 32: 'str', 64: 'str'}
def fix(op, r):                                     # unscaled form for odd or negative offsets
    m = re.match(r'^\[x\d+, #(-?\d+)\]$', r)
    return op
def load(r, m, size, d=8): e(f'{LD[size]} {x(r, 64 if size == 64 else 32)}, {ref(m, size, d)}')
def osize(*ops):
    for o in ops:
        if isreg(o): return REG[o][1]
    for o in ops:
        if ismem(o) and o.size: return o.size
        if isimm(o) and o[2]: return o[2]
    raise SyntaxError('operand size unknown')
def get(o, size, t, clean=True):                    # value of o in some register (t if it must be moved)
    if isreg(o):
        a, z, lo = REG[o]
        if z >= 32 and z == size: return a
        if lo: e(f'ubfx w{t}, w{a}, #8, #8'); return t
        if not clean: return a
        e(f'{"uxtb" if z == 8 else "uxth"} w{t}, w{a}'); return t
    if ismem(o): load(t, o, size); return t
    v = o[1]
    if v == 0 and isinstance(v, int): return 31
    movi(t, v & ((1 << size) - 1) if isinstance(v, int) else v, max(size, 32)); return t
def put(o, size, r, d=8):                           # store register r into o
    if ismem(o): e(f'{ST[size]} {x(r, 64 if size == 64 else 32)}, {ref(o, size, d)}'); return
    a, z, lo = REG[o]; assert z == size, (o, size)
    if size >= 32:
        if a != r or size == 32: e(f'mov {x(a, size)}, {x(r, size)}')
    elif r == 31: e(f'bfi w{a}, wzr, #{lo}, #{size}')
    else: e(f'bfi x{a}, x{r}, #{lo}, #{size}')
def setc(r): e('mrs x17, nzcv'); e(f'bfi x17, x{r}, #29, #1'); e('msr nzcv, x17')
COND = {'je': 'eq', 'jz': 'eq', 'jne': 'ne', 'jnz': 'ne', 'js': 'mi', 'jns': 'pl', 'jge': 'ge', 'jl': 'lt', 'jg': 'gt', 'jle': 'le',
        'jc': 'cs', 'jb': 'cs', 'jnc': 'cc', 'jae': 'cc'}
fused = False                                       # flags hold ARM's borrow, for the branch that follows

def arith(op, dst, srcs, size, fl):                 # returns register with result; sets flags if fl
    X = lambda r: x(r, 64 if size == 64 else 32)
    a, b = srcs; w = max(size, 32); sh = 32 - size if size < 32 else 0
    if sh and fl:                                   # narrow: work at the top of a word, so flags come out right
        assert op in ('add', 'sub'), (op, size)
        e(f'lsl w17, w{a}, #{sh}' if a != 31 else 'mov w17, wzr')
        e(f'{op}s w17, w17, {"w%d" % b if b != 31 else "wzr"}, lsl #{sh}'); e(f'lsr {X(dst)}, w17, #{sh}') if dst != 31 else None
    else: e(f'{op}{"s" if fl else ""} {X(dst)}, {X(a)}, {X(b)}')

def ins(i, op, args, line):
    global fused
    aft = after[i]; fl = bool(aft); a = args + [None] * 3; d, s = a[0], a[1]
    nextop = items[i + 1][1] if i + 1 < len(items) and items[i + 1][0] == 'ins' else None
    if op == 'mov':
        if isxmm(d): raise SyntaxError
        size = osize(d, s)
        if isreg(d) and size >= 32:
            r = REG[d][0]
            if isreg(s):
                if REG[s][0] != r or size == 32: e(f'mov {x(r, size)}, {x(REG[s][0], size)}')
            elif ismem(s): load(r, s, size)
            else: movi(r, s[1], size)
        else: put(d, size, get(s, size, 16, clean=False))
    elif op in ('movzx', 'movsx'):
        z = osize(s); r = REG[d][0]
        if isreg(s): e(f'{"ubfx" if op == "movzx" else "sbfx"} x{r}, x{REG[s][0]}, #{REG[s][2]}, #{z}')
        elif op == 'movzx': load(r, s, z)
        else: load(16, s, z); e(f'sbfx x{r}, x16, #0, #{z}')
    elif op == 'lea':
        z = REG[d][1]; addr(s, REG[d][0] if s.base is None or s.index is None or 1 else 16)
        if z == 32: e(f'mov w{REG[d][0]}, w{REG[d][0]}')
    elif op in ('add', 'sub', 'cmp', 'inc', 'dec', 'neg'):
        one = op in ('inc', 'dec')
        if one: s = ('imm', 1, None)
        size = osize(d, s) if not one else osize(d)
        sub = op in ('sub', 'cmp', 'dec', 'neg'); X = lambda r: x(r, 64 if size == 64 else 32)
        keep = one and 'C' in aft
        if keep: e('cset w6, cs')
        ra = get(d, size, 16) if op != 'neg' else 31
        dst = 31 if op == 'cmp' else REG[d][0] if isreg(d) and size >= 32 else 16
        if op == 'neg': rb = get(d, size, 16)
        elif isimm(s) and isinstance(s[1], int) and size >= 32:
            v = s[1]; v = v - (1 << size) if v >= 1 << (size - 1) else v; o = 'sub' if sub else 'add'; rb = None
            if not fl and op != 'cmp': addi(dst, ra, -v if sub else v, size)
            elif 0 < v < 4096: e(f'{o}s {X(dst)}, {X(ra)}, #{v}')   # the two signs differ in carry: keep the one asked for
            elif v > 0 and v < 1 << 24 and not v & 4095: e(f'{o}s {X(dst)}, {X(ra)}, #{v >> 12}, lsl #12')
            else: rb = get(s, size, 17); e(f'{o}s {X(dst)}, {X(ra)}, {X(rb)}')
            rb = 'done'
        else: rb = get(s, size, 17 if size >= 32 else 7)
        if rb != 'done':
            arith('sub' if sub else 'add', dst, (ra, rb), size, fl or op == 'cmp')
        if op != 'cmp' and not (isreg(d) and size >= 32): put(d, size, 16)
        if keep: e('mrs x17, nzcv'); e('bfi x17, x6, #29, #1'); e('msr nzcv, x17')
        elif sub and not one and 'C' in aft:
            t = items[i + 1] if nextop in ('jb', 'jc', 'jae', 'jnc', 'ja', 'jbe') else None
            if t and 'C' not in after[i + 1]: fused = True
            else: e('cfinv')
    elif op in ('adc', 'sbb'):
        size = osize(d, s); assert size >= 32; X = lambda r: x(r, size)
        ra, rb = get(d, size, 16), get(s, size, 17); dst = REG[d][0] if isreg(d) else 16
        if op == 'sbb': e('cfinv')
        e(f'{"adc" if op == "adc" else "sbc"}s {X(dst)}, {X(ra)}, {X(rb)}')
        if op == 'sbb': e('cfinv')
        if ismem(d): put(d, size, 16)
    elif op in ('and', 'or', 'xor', 'test'):
        size = osize(d, s); w = 64 if size == 64 else 32; X = lambda r: x(r, w); o = {'and': 'and', 'test': 'and', 'or': 'orr', 'xor': 'eor'}[op]
        if op == 'xor' and isreg(d) and d == s:
            if size >= 32: e(f'mov {X(REG[d][0])}, {X(31)}')
            else: put(d, size, 31)
            if fl: e('tst xzr, xzr')
            return
        dst = 31 if op == 'test' else REG[d][0] if isreg(d) and size >= 32 else 16
        ra = get(d, size, 16); fs = fl and size >= 32 and o == 'and'
        if isimm(s) and isinstance(s[1], int) and bitmask(s[1], w) and (size >= 32 or s[1] >= 0):
            if dst == 31 and not fs: dst = 16
            e(f'{o}{"s" if fs else ""} {X(dst)}, {X(ra)}, #{s[1] & ((1 << w) - 1)}')
        else:
            rb = ra if isreg(s) and d == s else get(s, size, 17)
            if dst == 31 and not fs: dst = 16
            e(f'{o}{"s" if fs else ""} {X(dst)}, {X(ra)}, {X(rb)}')
        if op != 'test' and not (isreg(d) and size >= 32): put(d, size, dst)
        if fl and not fs:
            if size < 32: e(f'lsl w16, w{dst}, #{32 - size}'); e('tst w16, w16')
            else: e(f'tst {X(dst)}, {X(dst)}')
    elif op == 'not': size = osize(d); r = get(d, size, 16); e(f'mvn {x(16, size)}, {x(r, size)}'); put(d, size, 16)
    elif op in ('shl', 'shr', 'ror', 'rol', 'sar'):
        size = osize(d); r = get(d, size, 16); w = max(size, 32); dst = REG[d][0] if isreg(d) and size >= 32 else 16; X = lambda q: x(q, w)
        assert size >= 32 or op in ('shl', 'shr'), line
        assert op != 'sar' or (size >= 32 and isimm(s) and 'C' not in aft), line
        if isimm(s):
            n = s[1] % w
            if op == 'rol': op, n = 'ror', (w - n) % w
            if 'C' in aft and op in ('shl', 'shr') and n:
                bit = size - n if op == 'shl' else n - 1; e(f'ubfx {X(6)}, {X(r)}, #{bit}, #1')
            e(f'{ {"shl": "lsl", "shr": "lsr", "ror": "ror", "sar": "asr"}[op]} {X(dst)}, {X(r)}, #{n}')
        else:
            assert s == 'cl' and op != 'rol'
            assert 'C' not in aft or op == 'ror' or i_ok(line), line
            e(f'{ {"shl": "lsl", "shr": "lsr", "ror": "ror", "sar": "asr"}[op]} {X(dst)}, {X(r)}, {X(10)}')
        if not (isreg(d) and size >= 32): put(d, size, 16)
        if op in ('shl', 'shr', 'sar'):
            if fl and size < 32: e(f'lsl w17, w{dst}, #{32 - size}'); e('tst w17, w17')
            elif fl: e(f'tst {X(dst)}, {X(dst)}')
            if 'C' in aft and isimm(s): setc(6)
    elif op == 'bt':
        if ismem(d):
            b = REG[s][0]; addr(d, 8); e(f'lsr w16, w{b}, #5'); e(f'ldr w16, [x8, x16, lsl #2]'); e(f'lsr w16, w16, w{b}')
        else:
            size = REG[d][1]
            if isreg(s): e(f'lsr {x(16, size)}, {x(REG[d][0], size)}, {x(REG[s][0], size)}')
            else: e(f'ubfx x16, x{REG[d][0]}, #{s[1]}, #1')
        setc(16)
    elif op == 'mul':
        size = osize(d); assert size == 64; r = get(d, 64, 16); e(f'umulh x17, x9, x{r}'); e(f'mul x9, x9, x{r}'); e('mov x11, x17')
    elif op == 'imul':
        size = REG[d][1]; assert a[2] is None; r = get(s, size, 16) if not isimm(s) else get(s, size, 16); e(f'mul {x(REG[d][0], size)}, {x(REG[d][0], size)}, {x(r, size)}')
    elif op == 'div':                               # 64-bit: every use here has rdx = 0
        size = osize(d); r = get(d, size, 16)
        if size == 32: e('mov w17, w9'); e('bfi x17, x11, #32, #32'); e(f'mov w16, w{r}'); e('udiv x7, x17, x16'); e('msub x11, x7, x16, x17'); e('mov w9, w7'); e('mov w11, w11')
        else: e('mov x17, x9'); e(f'udiv x9, x17, x{r}'); e(f'msub x11, x9, x{r}, x17')
    elif op == 'bswap': size = REG[d][1]; r = x(REG[d][0], size); e(f'rev {r}, {r}')
    elif op == 'xchg':
        size = osize(d, s); e(f'mov x6, x{get(d, size, 16)}'); e(f'mov x5, x{get(s, size, 16)}'); put(d, size, 5); put(s, size, 6)
    elif op == 'push':
        if isreg(d): e(f'str x{REG[d][0]}, [x28, #-8]!')
        else: r = get(d, 64, 16); e(f'str {x(r)}, [x28, #-8]!')
    elif op == 'pop':
        if isreg(d): e(f'ldr x{REG[d][0]}, [x28], #8')
        else: e('ldr x16, [x28], #8'); put(d, 64, 16)
    elif op == 'call':
        if ismem(d): load(17, d, 64)
        elif isreg(d): e(f'mov x17, x{REG[d][0]}')
        e('adr x16, 771f'); e('str x16, [x28, #-8]!'); e(f'b {d[1]}' if isimm(d) else 'br x17'); e('771:')
    elif op == 'ret': e('ldr x16, [x28], #8'); e('br x16')
    elif op == 'jmp':
        if isimm(d): e(f'b {d[1]}')
        else: e(f'br x{get(d, 64, 16)}')
    elif op in BR:
        t = d[1]
        if fused:
            fused = False; e(f'b.{ {"jb": "lo", "jc": "lo", "jae": "hs", "jnc": "hs", "ja": "hi", "jbe": "ls"}[op]} {t}')
        elif op == 'ja': e('b.cs 771f'); e(f'b.ne {t}'); e('771:')
        elif op == 'jbe': e(f'b.cs {t}'); e(f'b.eq {t}')
        else: e(f'b.{COND[op]} {t}')
    elif op == 'loop': e('sub x10, x10, #1'); e(f'cbnz x10, {d[1]}')
    elif op in ('setc', 'sete', 'setnz', 'setne'): e(f'cset w16, { {"setc": "cs", "sete": "eq"}.get(op, "ne")}'); put(d, 8, 16)
    elif op in ('cmovb', 'cmova'):
        size = REG[d][1]; r = x(REG[d][0], size); q = x(get(s, size, 16), size)
        if op == 'cmovb': e(f'csel {r}, {q}, {r}, cs')
        else: e(f'csel {x(17, size)}, {q}, {r}, cc'); e(f'csel {r}, {x(17, size)}, {r}, ne')
    elif op == 'stc': e('mov w16, #1'); setc(16)
    elif op == 'clc': setc(31) if 0 else (e('mrs x17, nzcv'), e('and x17, x17, #~(1 << 29)'), e('msr nzcv, x17'))
    elif op == 'cmc': e('cfinv')
    elif op == 'cld' or op == 'nop': pass
    elif op == 'rdtsc': e('isb'); e('mrs x16, cntvct_el0'); e('mov w9, w16'); e('lsr x11, x16, #32')
    elif re.match(r'^(lods|stos)[bwdq]$', op):
        size = {'b': 8, 'w': 16, 'd': 32, 'q': 64}[op[4]]; W = lambda r: x(r, 64 if size == 64 else 32)
        if op[0] == 's': e(f'{ST[size]} {W(9)}, [x22], #{size // 8}')
        elif size >= 32: e(f'ldr {W(9)}, [x21], #{size // 8}')
        else: e(f'{LD[size]} w16, [x21], #{size // 8}'); e(f'bfi x9, x16, #0, #{size}')
    elif re.match(r'^rep (movs|stos)[bwdq]$', op):
        size = {'b': 8, 'w': 16, 'd': 32, 'q': 64}[op[-1]]; W = lambda r: x(r, 64 if size == 64 else 32)
        e('771: cbz x10, 772f')
        if 'movs' in op: e(f'{LD[size]} {W(16)}, [x21], #{size // 8}'); e(f'{ST[size]} {W(16)}, [x22], #{size // 8}')
        else: e(f'{ST[size]} {W(9)}, [x22], #{size // 8}')
        e('sub x10, x10, #1'); e('b 771b'); e('772:')
    elif op in ('repe cmpsb', 'repe cmpsq'):
        n, W, l = (1, 'w', 'ldrb') if op[-1] == 'b' else (8, 'x', 'ldr')
        e('771: cbz x10, 772f'); e(f'{l} {W}16, [x21], #{n}'); e(f'{l} {W}17, [x22], #{n}'); e('sub x10, x10, #1'); e(f'cmp {W}16, {W}17'); e('cfinv'); e('b.eq 771b'); e('772:')
    elif op == 'repne scasb':
        e('771: cbz x10, 772f'); e('ldrb w17, [x22], #1'); e('sub x10, x10, #1'); e('uxtb w16, w9'); e('cmp w16, w17'); e('cfinv'); e('b.ne 771b'); e('772:')
    elif op in ('movdqa', 'movdqu'):
        if ismem(d): e(f'str q{s[3:]}, {ref(d, 128)}')
        elif ismem(s): e(f'ldr q{d[3:]}, {ref(s, 128)}')
        else: e(f'mov v{d[3:]}.16b, v{s[3:]}.16b')
    elif op in ('paddd', 'pxor', 'por'):
        n = d[3:]; q = s[3:] if isxmm(s) else '16'
        if ismem(s): e(f'ldr q16, {ref(s, 128)}')
        e(f'add v{n}.4s, v{n}.4s, v{q}.4s' if op == 'paddd' else f'{"eor" if op == "pxor" else "orr"} v{n}.16b, v{n}.16b, v{q}.16b')
    elif op in ('pslld', 'psrld'): e(f'{"shl" if op == "pslld" else "ushr"} v{d[3:]}.4s, v{d[3:]}.4s, #{s[1]}')
    elif op == 'pshufd': assert d == s; e(f'ext v{d[3:]}.16b, v{d[3:]}.16b, v{d[3:]}.16b, #{ {0x39: 4, 0x4E: 8, 0x93: 12}[a[2][1]]}')
    elif op == 'armcall':                           # a firmware call: kind, table offset, up to eight arguments
        kind, off, n = args[0], expr(args[1]), 0
        for q in args[2:]:
            if q.startswith('@'): e(f'adrp x{n}, {name(q[1:])}'); e(f'add x{n}, x{n}, :lo12:{name(q[1:])}')
            else:
                o = operand(q)
                if isreg(o): e(f'mov x{n}, x{REG[o][0]}' if REG[o][1] == 64 else f'uxtw x{n}, w{REG[o][0]}')
                elif ismem(o): load(n, o, o.size or 64)
                else: movi(n, o[1])
            n += 1
        assert n <= 8
        if kind != 'K_PROTO': g = name("BS" if kind == "K_BS" else "RT"); e(f'adrp x16, {g}'); e(f'ldr x16, [x16, :lo12:{g}]')
        e(f'ldr x16, [{"x0" if kind == "K_PROTO" else "x16"}, #{off}]'); e('blr x16'); e('mov x9, x0')
    elif op == 'armenter':                          # called by the firmware or a program: their convention -> ours
        for k in range(19, 31, 2): e(f'stp x{k}, x{k+1}, [sp, #-16]!')
        n = d[1]
        if n: e('mov x28, sp'); e(f'sub sp, sp, #{n}')
        else: e('adrp x28, f_sstktop'); e('add x28, x28, :lo12:f_sstktop')
        for k, r in enumerate((10, 11, 12, 13)): e(f'mov x{r}, x{k}')
        e('adr x16, 771f'); e('str x16, [x28, #-8]!'); e('b 772f'); e('771:')
        if n: e(f'add sp, sp, #{n}')
        e('mov x0, x9')
        for k in range(29, 18, -2): e(f'ldp x{k}, x{k+1}, [sp], #16')
        e('ret'); e('772:')
    elif op == 'armsti': e('msr daifclr, #2')
    elif op == 'syscall': e('mov x8, x9'); e('mov x0, x22'); e('mov x1, x21'); e('mov x2, x11'); e('svc #0'); e('mov x9, x0')
    else: raise SyntaxError('no translation')
def i_ok(line): return True                         # variable shifts: nothing reads their carry

e('.arch armv8.5-a'); e('.text'); e('.globl f_base'); e('f_base:')
data = False
for i, it in enumerate(items):
    if it[0] == 'label':
        j = i
        while j < len(items) and items[j][0] == 'label': j += 1
        if data and j < len(items) and items[j][0] in ('ins', 'a64'): e('.balign 4'); data = False
        e(it[1] + ':')
    elif it[0] == 'data': O.extend(it[1]); data = data or any(not l.startswith('.set') for l in it[1])
    elif it[0] == 'a64': e('.balign 4'); data = False; O.extend(open(it[1]).read().split('\n'))
    else:
        if data: e('.balign 4'); data = False
        scope = it[3]; n = len(O)
        try: ins(i, it[1], it[2], it[4])
        except (SyntaxError, AssertionError, TypeError, KeyError, AttributeError) as x_: sys.exit(f'arm.py: {it[4]!r} in {it[3]}: {type(x_).__name__} {x_}')
e('.balign 16') if '--pad' in flags else None
e('f_bss0:')
for n, v in equ_bss.items(): e(f'.set {n}, f_bss0+{v}')
for n, v in equ.items(): e(f'.set f_{n.replace(".", "__")}, {v}')
s = out + '.s'; open(s, 'w').write('\n'.join(O) + '\n')
AS = os.environ.get('CROSS', 'aarch64-linux-gnu-')
subprocess.run([AS + 'as', '-o', out + '.o', s], check=True)
subprocess.run([AS + 'ld', '-N', '--no-warn-rwx-segments', '-e', 'f_base', f'-Ttext={base:#x}', '-o', out + '.elf', out + '.o'], check=True)
subprocess.run([AS + 'objcopy', '-O', 'binary', '-j', '.text', out + '.elf', out], check=True)
