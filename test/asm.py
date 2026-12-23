#!/usr/bin/env python3
"""The assembler in fumeos (src/asm.inc) against NASM: the same bytes for the whole of fumeos, and for every instruction it knows."""
import os, random, re, struct, subprocess, sys
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'); os.chdir(os.path.join(root, 'src'))
subprocess.run('nasm -w-all -f bin -o /tmp/at ../test/asm.asm && chmod +x /tmp/at', shell=True, check=True)
bad = 0
def fail(*a):
    global bad; bad += 1; print('FAIL', *a)
def run(sources, base=0, check=0):               # -> for each: bytes, or (message, where)
    p = subprocess.Popen(['qemu-x86_64', '/tmp/at'], stdin=subprocess.PIPE, stdout=subprocess.PIPE); out = []
    for s in sources:
        s = s if isinstance(s, bytes) else s.encode(); p.stdin.write(struct.pack('<QQQQ', len(s), base, check, 0) + s); p.stdin.flush()
        h = p.stdout.read(32)
        if len(h) < 32: out.append(('CRASHED', 0)); fail('crashed on', s[:200]); p = subprocess.Popen(['qemu-x86_64', '/tmp/at'], stdin=subprocess.PIPE, stdout=subprocess.PIPE); continue
        st, n, at, _ = struct.unpack('<QQQQ', h); d = p.stdout.read(n); out.append(d if st == 0 else (d.decode(), at))
    p.stdin.close(); p.wait(); return out
def nasm(s, flags='', name=f'/tmp/n{os.getpid()}'):
    open(name + '.asm', 'w').write(s); r = subprocess.run(f'nasm -w-all {flags} -f bin -o {name}.bin {name}.asm', shell=True, capture_output=True, text=True)
    return open(name + '.bin', 'rb').read() if r.returncode == 0 else None, r.stderr

def whole(flags):                                # all of fumeos, its macros done by NASM
    e = subprocess.run(f'nasm -E {flags} fumeos.asm', shell=True, check=True, capture_output=True, text=True).stdout
    e = re.sub(r'(?m)^%line.*\n', '', e); want, err = nasm(e, '-i ./'); assert want, err[:500]
    if flags: e = 'asm\n; first\n' + ''.join(f'{l} ; "it\'s" [a\r\n;mov eax,1\n' if i % 3 == 0 else f'\t{l}\t;\n\n' for i, l in enumerate(e.split('\n')))    # NASM's preprocessor has dropped the comments: put some in
    got, = run([e])
    if isinstance(got, tuple): return fail('fumeos', flags, got[0], '| line:', e.encode()[max(0, got[1] - 60):got[1] + 60])
    if got != want:
        i = next((i for i in range(min(len(got), len(want))) if got[i] != want[i]), -1)
        return fail(f'fumeos {flags}: {len(got)} and {len(want)} bytes, different from {i:#x}: {got[i-8:i+12].hex(" ")} | {want[i-8:i+12].hex(" ")}')
    print(f'ok   the whole of fumeos {flags}: {len(e.splitlines())} lines, {len(want)} bytes, the same as NASM\'s')

def pairs(lines, base=''):                       # one by one; NASM all at once, told apart by a listing
    lines = list(dict.fromkeys(lines))
    good, no = lines, []
    while True:                                  # NASM finds some mistakes only once others are gone
        open('/tmp/p.asm', 'w').write('bits 64\ndefault rel\n' + ''.join(f'{l}\n' for l in good)); r = subprocess.run('nasm -f bin -l /tmp/p.lst -o /tmp/p.bin /tmp/p.asm', shell=True, capture_output=True, text=True)
        if r.returncode == 0: break
        refused = {int(m) for m in re.findall(r'p\.asm:(\d+): error', r.stderr)}; assert refused, r.stderr[:500]
        no += [l for i, l in enumerate(good) if i + 3 in refused]; good = [l for i, l in enumerate(good) if i + 3 not in refused]
    cut = {good[int(m) - 3] for m in re.findall(r'p\.asm:(\d+): warning: .*(?:exceeds|does not fit)', r.stderr)}; want = {}      # NASM cuts numbers off with a warning: we refuse
    for l in open('/tmp/p.lst'):
        m = re.match(r'\s*(\d+) ([0-9A-F]{8}) ([0-9A-F\[\]()]+)(-?)', l)
        if m: want[int(m[1]) - 3] = want.get(int(m[1]) - 3, '') + re.sub(r'[\[\]()]', '', m[3])
    wrong = {}
    for i, (l, g) in enumerate(zip(good, run(['bits 64\ndefault rel\n' + l for l in good]))):
        g = g.hex().upper() if isinstance(g, bytes) else g[0]; w = want.get(i, '')
        if 'rel ' not in l and '[0x' not in l and g != w and not (l in cut and ('not fit' in g or 'only mov' in g)) and not (l.endswith(',-129') and 'not fit' in g): wrong.setdefault(l.split()[0] + ' ' + g[:30] * (not re.fullmatch('[0-9A-F]*', g)), []).append((l, g, w))
    for k in list(wrong)[:40]: fail(len(wrong[k]), 'like', *wrong[k][0])
    soft = [l for l, g in zip(no, run(['bits 64\ndefault rel\n' + l for l in no])) if isinstance(g, bytes) and 'strict' not in l]
    for l in soft[:20]: fail('NASM refuses', l)
    if len(soft) > 20: print(len(soft), 'such:', *sorted({l.split()[0] for l in soft}))
    print(f'{"ok  " if not wrong and not soft else "    "} {len(good)} instructions, the same as NASM\'s; {len(cut)} with numbers too large, cut off by NASM; {len(no)} that make no sense, refused by both')

R = {8: 'rax rcx rdx rbx rsp rbp rsi rdi r8 r9 r10 r11 r12 r13 r14 r15'.split(), 4: 'eax ecx edx ebx esp ebp esi edi r8d r9d r10d r11d r12d r13d r14d r15d'.split(),
     2: 'ax cx dx bx sp bp si di r8w r9w r10w r11w r12w r13w r14w r15w'.split(), 1: 'al cl dl bl ah ch dh bh spl bpl sil dil r8b r9b r10b r15b'.split()}
KW = {1: 'byte', 2: 'word', 4: 'dword', 8: 'qword', 16: 'oword', 0: ''}
def everything(rnd):
    c = rnd.choice; r = lambda s: c(R[s]); xmm = lambda: f'xmm{rnd.randrange(16)}'
    def imm(s): return c(['0', '1', '-1', '5', '127', '128', '-128', '-129', '255', '256', '0x1234', '65535', '0x7fffffff', '0x80000000', '-0x80000000', '0xffffffff', '0x123456789', '0x8000000000000000', "'a'", "'ab'", "'abcd'", '3*4+2', '(1<<20)|5', '~7', '100/7', '100 % 7', '-7//2'])
    def mem(s=0):
        d = c(['', '+1', '-1', '+127', '+128', '-128', '-129', '+0x1000', '-0x12345']); f = c('1248'); x = c([q for q in R[8] if q != 'rsp'])
        return KW[s] + ' [' + c([c(R[8]) + d, f'{c(R[8])}+{x}{d}', f'{c(R[8])}+{x}*{f}{d}', f'{x}*{f}{d}', f'{x}*{c("359")}{d}', f'{x}*{f}+{c(R[8])}{d}', f'fs:{c(R[8])}{d}', 'abs 0x1234', 'gs:0x30', f'{c(R[8])}+rsp{d}']) + ']'
    L = []; add = L.append; SZ = (1, 2, 4, 8)
    for op in 'add or adc sbb and sub xor cmp test mov'.split():
        for s in SZ:
            for _ in range(12): add(f'{op} {r(s)},{r(s)}'); add(f'{op} {mem(c([0, s]))},{r(s)}'); add(f'{op} {r(s)},{mem(c([0, s]))}'); add(f'{op} {r(s)},{imm(s)}'); add(f'{op} {mem(s)},{imm(s)}')
            for i in ('5', '-5', '300', '0x1234567'): add(f'{op} {R[s][0]},{i}'); add(f'{op} {R[s][0]},strict {KW[min(s, 4)]} {i}') if op != 'mov' and s > 1 else 0
        add(f'{op} {r(8)},{r(4)}'); add(f'{op} {r(1)},{r(2)}'); add(f'{op} {mem()},5'); add(f'{op} {mem()},{mem()}')
    for op in 'inc dec not neg mul div imul idiv'.split():
        for s in SZ: [add(f'{op} {x}') for x in (r(s), r(s), r(s), mem(s), mem(s))]
        add(f'{op} {mem()}')
    for op in 'rol ror rcl rcr shl sal shr sar'.split():
        for s in SZ: [add(f'{op} {x},{n}') for x in (r(s), mem(s)) for n in ('1', '3', '7', 'cl', 'dl')]
    for op in 'shld shrd'.split():
        for s in (2, 4, 8): add(f'{op} {r(s)},{r(s)},5'); add(f'{op} {mem()},{r(s)},cl')
    for op in 'bt bts btr btc'.split():
        for s in (2, 4, 8): add(f'{op} {r(s)},{r(s)}'); add(f'{op} {mem()},{r(s)}'); add(f'{op} {r(s)},9'); add(f'{op} {mem(s)},9')
    for op in 'bsf bsr popcnt tzcnt lzcnt imul'.split() + ['cmov' + k for k in 'o no b c nae ae nb nc e z ne nz be na a nbe s ns p pe np po l nge ge nl le ng g nle'.split()]:
        for s in (2, 4, 8): add(f'{op} {r(s)},{r(s)}'); add(f'{op} {r(s)},{mem()}')
    for s in (2, 4, 8):
        for i in ('5', '-5', '127', '128', '1000'): add(f'imul {r(s)},{r(s)},{i}'); add(f'imul {r(s)},{i}'); add(f'imul {r(s)},{mem()},{i}')
        for _ in range(3): add(f'movzx {r(s)},{r(1)}'); add(f'movsx {r(s)},byte {mem()}'); add(f'lea {r(s)},{mem()}'); add(f'movzx {r(s)},{r(2)}'); add(f'movsx {r(s)},word {mem()}')
        for _ in range(8): add(f'xchg {r(s)},{r(s)}'); add(f'xchg {R[s][0]},{r(s)}'); add(f'xchg {r(s)},{R[s][0]}')
        add(f'xchg {R[s][0]},{R[s][0]}'); add(f'rdrand {r(s)}'); add(f'rdseed {r(s)}'); add(f'str {r(s)}'); add(f'sldt {r(s)}')
    for s in SZ:
        for op in 'xadd cmpxchg xchg'.split(): add(f'{op} {mem()},{r(s)}'); add(f'{op} {r(s)},{r(s)}'); add(f'lock {op} {mem()},{r(s)}')
        add(f'xchg {r(s)},{mem()}')
    for k in 'o no b c nae ae nb nc e z ne nz be na a nbe s ns p pe np po l nge ge nl le ng g nle'.split(): add(f'set{k} {r(1)}'); add(f'set{k} {mem()}'); add(f'set{k} byte {mem()}'); add(f'j{k} $+5'); add(f'j{k} $-200'); add(f'j{k} near $')
    for x in R[8] + R[2] + ['fs', 'gs', mem(8), mem(8), mem(2)]: add(f'push {x}'); add(f'pop {x}')
    for i in ('0', '127', '128', '-128', '-129', '0x12345678', '-1'): add(f'push {i}')
    for t in ('$', '$+2', '$+129', '$+130', '$-126', '$-127', '$+100000', 'short $', 'near $', r(8), r(8), mem(8), mem()): add(f'jmp {t}'); add(f'call {t}') if 'short' not in t else 0
    for l in 'loop loope loopz loopne loopnz jrcxz'.split(): add(f'{l} $'); add(f'{l} $+100')
    for l in ('ret', 'ret 8', 'int 0x80', 'int3', 'in al,dx', 'in ax,dx', 'in eax,dx', 'in al,0x60', 'in eax,0x60', 'out dx,al', 'out dx,ax', 'out dx,eax', 'out 0x80,al', 'ltr ax', 'lldt cx', 'ltr r9w', 'movsxd rax,ecx', 'movsxd r9,dword [rsi]', 'movsxd rax,[rsi]',
              'cmpxchg16b [rdi]', 'lock cmpxchg16b [r9]', 'bswap eax', 'bswap r9', 'bswap rdi', 'bswap r12d', 'rep movsb', 'rep stosq', 'repne scasb', 'repe cmpsq', 'rep stosw', 'mov rax,strict qword 5', 'nop', 'mov rax,qword 5', 'mov eax,ah', 'mov ah,r8b', 'mov ah,sil'): add(l)
    for g in 'sgdt sidt lgdt lidt invlpg fxsave fxrstor ldmxcsr stmxcsr clflush prefetchnta prefetcht0'.split(): add(f'{g} {mem()}'); add(f'{g} [r13]')
    for a in ('cr0', 'cr2', 'cr3', 'cr4', 'cr8', 'dr0', 'dr6', 'dr7'): add(f'mov {a},{r(8)}'); add(f'mov {r(8)},{a}')
    for a in 'es ss ds fs gs'.split(): add(f'mov {a},{r(2)}'); add(f'mov {a},{mem()}'); add(f'mov {mem()},{a}'); [add(f'mov {r(s)},{a}') for s in (2, 4, 8)]
    src = open('asm.inc').read()
    none = re.findall(r"(?m)^  a0 '(\w+)'", src); [add(n) for n in none]
    sse = re.findall(r"(?m)^  ai '(\w+)',AH_sse,(.*)$", src) + [(a + k, '0,0') for a in re.findall(r"(?m)^  a4 '(\w+)'", src) for k in ('ps', 'pd', 'ss', 'sd')] + [(a, '0,0') for a in re.findall(r"(?m)^  asx '(\w+)'", src)] + [('movsd', '0,0,1'), ('cmpsd', '0,0,0,1')]
    for n, a in sse:
        a = ([int(x, 0) for x in a.split(',')] + [0] * 4)[:4]; i = ',3' if a[3] & 1 else ''
        for _ in range(3):
            if a[3] & 2: [add(f'{n} {r(s)},{q}') for s in (4, 8) for q in (xmm(), mem())]
            elif a[3] & 4: [add(f'{n} {xmm()},{q}') for q in (r(4), r(8), mem(), mem(4), mem(8))]
            else: add(f'{n} {xmm()},{xmm()}{i}'); add(f'{n} {xmm()},{mem()}{i}'); add(f'{n} {mem()},{xmm()}{i}')
    for n in re.findall(r"(?m)^  ai '(\w+)',AH_ssesh", src): [add(f'{n} {xmm()},{x}') for x in ('5', xmm(), xmm(), mem())]
    for n in ('movd', 'movq'): [add(f'{n} {x}') for s in (4, 8) for x in (f'{xmm()},{r(s)}', f'{r(s)},{xmm()}', f'{xmm()},{mem()}', f'{mem()},{xmm()}', f'{xmm()},{mem(s)}')]; add(f'{n} {xmm()},{xmm()}')
    for n in re.findall(r"(?m)^  ai '(\w+)',AH_x87", src): [add(f'{n} {x}') for x in ('st0', 'st1', 'st3', mem(2), mem(4), mem(8), mem())]
    return L

def data():                                      # not in the listing as they are: one at a time
    D = ("db 1,2,'abc',0", 'db "it\'s",10', 'db `a\\n\\x41\\0\\\\`', "dw 'abc'", "dd 'ab','abcdefg'", 'dq 1,-1', 'dd 1.5,-2.25,1e10,3.14159265,0.1,1.0e-5', 'dq 1.5,3.141592653589793,1e22,0.1,-1e-20,6.02214076e23', "dw __?utf16?__('hej æ€')", 'times 5 db 7', 'times 3 nop', "db 'a'+1", 'dd 0x10,10h,0b101,101b,1_000,0ffh', 'resb 3', 'align 16', 'align 16, db 0', 'dq __?float64?__(2.5)', 'mov eax,__?float32?__(1.5)', "mov rax,'abcdefgh'", 'db -128,255', 'db ((1+2)*3)<<2', 'dd 7 ^ 2, 6 & 3, 6 | 1')
    for d, g in zip(D, run(['default rel\n' + d for d in D])):
        w, err = nasm('bits 64\ndefault rel\n' + d)
        if g != w: fail(d, g if isinstance(g, tuple) else g.hex(), w.hex() if w else err)
    print(f'ok   {len(D)} kinds of data')

def programs():                                  # labels, jumps that push each other, equ ahead of its use; at an address
    rnd = random.Random(5); cases = []
    for n in range(60):
        k = rnd.randrange(5, 60); two = n % 4 == 1; t = ['bits 64', 'default rel', f'org {0x123400000}' if n % 2 else 'org 0']
        if two: t += ['section .text', 'section .data align=4096 follows=.text', 'section .text']
        for i in range(k):
            if two and rnd.random() < .2: t.append(rnd.choice(['section .data', 'section .text']))
            t.append(rnd.choice([f'l{i}:', f'l{i}: nop', f'l{i} db 1']))
            if rnd.random() < .5: t.append('.a:'); t.append(f'jmp {rnd.choice([".a", f"l{i}.a"])}')
            for _ in range(rnd.randrange(4)):
                j = rnd.randrange(k); t.append(rnd.choice([f'call l{j}', f'lea rax,[l{j}]', f'mov byte [l{j}],5', f'cmp dword [l{j}],0x1234', f'dq l{j}', f'mov rax,l{j}', 'dq $-$$', f'times {rnd.randrange(600)} nop']) if two else rnd.choice([f'jmp l{j}', f'je l{j}', f'call l{j}', f'lea rax,[l{j}]', f'mov byte [l{j}],5', f'cmp dword [l{j}],0x1234', f'mov eax,l{j}-l0', f'dq l{j}', f'mov rax,l{j}', f'dd l{j}-$', f'times {rnd.randrange(60)} nop', f'add ecx,C{rnd.randrange(3)}', f'mov rdx,[rbx+C{rnd.randrange(3)}]', f'cmp rax,l{j}-l0', f'dd (l{j}-$$)*2+1']))
        if two: t += ['section .data', 'db 1']    # (NASM leaves an empty section out)
        t += ['C0 equ 5', 'C1 equ 200', 'C2 equ l3-l1' if not two else 'C2 equ 7']; cases.append('\n'.join(t) + '\n')
    n = 0
    for b in (0, 0x123400000):
        cs = [c for c in cases if f'org {b}\n' in c]
        for c, g in zip(cs, run([re.sub(r'org.*\n', '\n', c) for c in cs], b)):
            w, err = nasm(c)
            if g != w: fail('a program with labels', g if isinstance(g, tuple) else '', err[:200], c if len(c) < 900 else c[:900]); return
            n += 1
    print(f'ok   {n} programs of labels and jumps, at two addresses, some in sections')

def errors():                                    # said clearly, at the right place, and never a crash
    for s, msg, at in [('mov rax', 'do not go', 'mov'), ('foo rax', 'unknown instruction', 'foo'), ('jmp nowhere', 'undefined label', 'nowhere'), ('a:\na:', 'exists already', None), ('mov [rax],5', 'how many bytes', None), ('mov eax,rbx', 'different sizes', None),
                       ('add rax,0x123456789', '32 bits', None), ('lea rax,[rbx', '] is missing', None), ('db "abc', 'does not end', None), ('mov rax,[tab+rbx]\ntab: dq 0', 'does not reach', None), ('%define A 1', 'macros', None), ('db 300', 'does not fit', None), ('add al,300', 'does not fit', None),
                       ('mov ah,r8b', 'cannot be used together', None), ('jmp short a\ntimes 200 nop\na:', 'too far', None), ('mov rax,1 2', 'left over', None), ('x: times x-$ db 0\ntimes -1 nop', 'negative', None), ('mov eax,5/0', 'division', None), ('vaddps ymm0,ymm1,ymm2', 'AVX', 'vaddps'), ('incbin "x"', 'no such file', None), ('mov eax,1.5', 'point', None),
                       ('dd a\na:', 'address needs 8', None), ('push eax', '64-bit', None), ('section .foo\nret', 'sections here', None), ('mov rax,[ebx]', '64-bit general', None), ('48 89 E5', 'expected a label', None), ('mov eax,', 'value is expected', None), ('mov eax,(5', ') is missing', None)]:
        g, = run([s], 0x100000)
        if not isinstance(g, tuple) or msg not in g[0] or at and not s[g[1]:].startswith(at) or not 0 <= g[1] <= len(s): fail('error for', repr(s), g)
    g, = run(['mov rax,[other_part]\ncall somewhere\n'], 0, 1)
    if isinstance(g, tuple): fail('a part with labels from elsewhere', g)
    rnd = random.Random(int(os.environ.get('SEED', 3))); good = open('blk.inc').read(); junk = []
    for i in range(1500):                        # broken source
        a = rnd.randrange(len(good)); t = bytearray(good[a:a + rnd.randrange(400)].encode())
        for _ in range(rnd.randrange(1, 12)):
            if t: t[rnd.randrange(len(t))] = rnd.choice(b'[]()+-*/%,.:;\'"`$~ \n0129abxr\x01\xff')
        junk.append(bytes(t).replace(b'\0', b' '))
    for t in 'mov add lea db dq times equ [ ( " rep movss jmp in shl align resb'.split(): junk += [t, t + ' ', t + ' [', t + ' (', t + ' rax,', t + ' ,', 'a ' + t + ' ' + '(' * 200, t + ' -' * 500 + '1']
    run(junk, 0x100000, 1); print(f'ok   errors are explained; {len(junk)} pieces of broken source, no crash')

what = sys.argv[1:] or ['whole', 'marks', 'each', 'programs', 'errors']
if 'whole' in what: whole('')
if 'marks' in what: whole('-DMARKS -DFAKEWIFI')
if 'each' in what: data(); pairs(everything(random.Random(int(os.environ.get('SEED', 1)))))
if 'programs' in what: programs()
if 'errors' in what: errors()
print('FAILED' if bad else 'all passed'); sys.exit(bad > 0)
