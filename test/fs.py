#!/usr/bin/env python3
"""src/fs.inc against tools/fumefs.py: the same area, the same questions, the same answers (test/fs.asm asks them).
usage: test/fs.py [arm] [seed [part]]      runs in the container, the parts side by side

Three things that only somebody with the keys can make are refused by fumeos and not by the tool: a tree of more
than 8 levels, a root that is not a node, data that is a tree node. Ref says no to them as well. Where the tool ends
with another Python error than its own, Ref takes that for damage.
Two things fs_check finds and the tool does not, so Ref adds them: a node whose two copies pass the same tag and are not
the same, and a piece that is neither in the tree (0) nor a pointer (1).
And one that is not asked about at random: a private key of n or more, which the tool takes modulo n, is refused (headers)."""
import collections, bisect, hashlib, hmac, os, random, re, signal, struct, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, '..', 'tools'))
import fumefs as F, vaultcrypt as V
args = sys.argv[1:]; ARM = args[:1] == ['arm']; args = args[ARM:]
seed = int(args[0]) if args else int(time.time()); part = args[1] if len(args) > 1 else ''
R = random.Random(f'{seed} {part}'); t0 = time.time(); BS = F.BS; PASS = 'correct horse'
EXE = os.environ.get('FS_EXE')
def build():
    out = tempfile.mkdtemp() + '/fs'
    cmd = f'python3 -B ../tools/arm.py fs.asm {out} --base 0x400000 -i ../src/' if ARM else f'nasm -f bin -i ../src/ -o {out} fs.asm'
    subprocess.run(cmd, shell=True, check=True, cwd=HERE); os.chmod(out, 0o755); return out
def ok(s): print(f'ok   {s}  [{time.time() - t0:.0f}s]', flush=True)
def need(c, why):
    if not c: print(f'FAIL {part}: {why} (seed {seed})', flush=True); sys.exit(1)

# ---- the reference, which remembers what it has unsealed (it is slow), and takes nonsense for damage ----
_real, _known = F.unseal, {}
def unseal(key, nonce, ct, tag, aad=b''):
    k = hashlib.sha256(b''.join((key, nonce, tag, aad, ct))).digest()
    if k not in _known:
        if len(_known) > 40000: _known.clear()
        try: _known[k] = _real(key, nonce, ct, tag, aad)
        except V.Bad: _known[k] = None
    if _known[k] is None: raise V.Bad('does not pass its check')
    return _known[k]
F.unseal = unseal
SENSELESS = (struct.error, ValueError, IndexError, KeyError, TypeError, RecursionError)
def strict(f):
    def g(*a, **k):
        try: return f(*a, **k)
        except SENSELESS as e: raise V.Bad(f'senseless: {e!r}')
    return g
class Ref(F.Fs):
    def places(self, root):
        seen = set()
        def look(p, depth):
            if p.kind != F.K_NODE: raise V.Bad('not a node')
            if depth > 8: raise V.Bad('too deep')
            if (p.nonce, depth) in seen: return
            seen.add((p.nonce, depth))
            try: n = F.Node.unpack(self.fetch(p))
            except V.Bad: return                        # places finds that too
            if n.level > 7: raise V.Bad('too deep')
            for k, v in zip(n.keys, n.vals):
                if n.level: look(v, depth + 1)
                elif k[0] == F.T_DATA and v[:1] == b'\1' and F.Ptr(*F.PTR.unpack(v[1:])).kind != F.K_DATA: raise V.Bad('not data')
        def both(): keep = list(self.notes); look(root, 0); self.notes = keep; return super(Ref, self).places(root)
        return strict(both)()
    @strict
    def lookup(self, path): return super().lookup(path)
    @strict
    def list(self, path=b''): return super().list(path)
    @strict
    def contents(self, no, size):
        for k, v in self.scan(F.k_data(no, 0)[:9]):
            if v[:1] != b'\0' and F.Ptr(*F.PTR.unpack(v[1:])).kind != F.K_DATA: raise V.Bad('not data')
        return super().contents(no, size)
    @strict
    def check(self):
        bad = super().check()
        def go(p):
            c = [self.area.read(b) for b in (p.block, p.copy) if b and not any(x.startswith(f'block {b} is damaged') for x in bad)]
            if len(c) == 2 and c[0] != c[1]: bad.append(f'block {p.copy}: not the same as its other copy')
            n = F.Node.unpack(self.fetch(p))
            for k, v in zip(n.keys, n.vals):
                if n.level: go(v)
                elif k[0] == F.T_DATA and len(k) == 17 and len(v) == 65 and v[0] > 1: bad.append('a senseless entry')
        try: go(self.root)
        except V.Bad: pass                              # super().check() has said so
        return bad

class Mem:
    def __init__(self, blocks, data=None): self.blocks = blocks; self.d = bytearray(data if data is not None else R.randbytes(blocks * BS)); self.cannot = set()
    def read(self, b, n=1):
        if b < 0 or b + n > self.blocks or self.cannot & set(range(b, b + n)): raise V.Bad('outside')
        return bytes(self.d[b * BS:(b + n) * BS])
    def write(self, b, data): assert b >= 0 and b * BS + len(data) <= len(self.d); self.d[b * BS:b * BS + len(data)] = data
    def flush(self): pass
MASTER = {}
def new(blocks, phrase=PASS, iterations=2):
    m = Mem(blocks); F.create(m, phrase, iterations); h = F.read_header(m); MASTER[h.id] = h.by_pass(phrase); return m, Ref(m, MASTER[h.id], h)
def ref_open(m, phrase=PASS, quick=True):               # quick: the master key is known, finding it takes Python long
    h = strict(F.read_header)(m)
    return Ref(m, MASTER[h.id] if quick and h.id in MASTER else strict(h.by_pass)(phrase), h)

# ---- fumeos's side ----
class Answer: pass
class Machine:
    def __init__(self):
        self.p = subprocess.Popen(['qemu-aarch64' if ARM else 'qemu-x86_64', EXE], stdin=subprocess.PIPE, stdout=subprocess.PIPE); self.has = None
    def send(self, op, a=0, data=b'', c=0): self.p.stdin.write(struct.pack('<4I', op, a, len(data) if op != 1 else 0, c) + data); self.p.stdin.flush()
    def get(self, n):
        b = self.p.stdout.read(n)
        if len(b) != n: need(False, f'crashed ({self.p.wait()}) at {self.what}')
        return b
    def ask(self, op, a=0, data=b''):
        self.what = (op, a, data[:80]); signal.alarm(100); self.send(op, a, data); b = self.get(64); r = Answer()
        cf, lost, r.rax, r.no, r.size, r.changed, r.kind, r.notes, r.bad, nt, nd = struct.unpack('<BB6xQQQQQIIII', b)
        t, r.data = self.get(nt), self.get(nd); signal.alarm(0); need(not lost, f'a register, the stack or a guard was lost at {self.what}')
        r.fails = bool(cf); r.says, r.list, r.err = [], [], None; i = 0
        while i < nt:
            k, n = t[i:i + 1], int.from_bytes(t[i + 1:i + 5], 'little'); x = t[i + 5:i + 5 + n]; i += 5 + n
            if k == b'S': r.says.append(x.decode())
            elif k == b'E': r.err = x.decode()
            else: r.list.append((x[32:], *struct.unpack('<4Q', x[:32])))
        need(not r.fails or r.err, f'no reason given at {self.what}'); return r
    def area(self, m):                                  # sends only what is not there yet
        d = bytes(m.d[:m.blocks * BS])
        if self.has is None or len(self.has) != len(d): self.send(1, m.blocks, d)
        elif d != self.has:
            for b in range(m.blocks):
                x = d[b * BS:(b + 1) * BS]
                if x != self.has[b * BS:(b + 1) * BS]: self.send(2, b, x)
        self.has = d; self.send(9, 0, b''.join(struct.pack('<I', b) for b in m.cannot))
    def open(self, phrase=PASS): return self.ask(3, 0, phrase.encode())
def hang(*_): need(False, f'no answer: an endless loop at {MA.what}')
signal.signal(signal.SIGALRM, hang)
NOT_DAMAGE = {'no such file', 'a folder', 'wrong passphrase', 'the file is too large'}
def attempt(f, *a):                                     # -> result, or 'no' (it cannot be done), or 'bad' (damaged); why in WHY[0]
    try: return f(*a)
    except (F.No, V.Bad) as e: WHY[0] = str(e); bad = e
    try: raise bad
    except F.No as e: return 'name' if 'a name' in str(e) or 'UTF-8' in str(e) else 'no'
    except V.Bad: return 'bad'
def mine(r, value): return value if not r.fails else 'name' if r.err == 'no file can have that name' else 'no' if r.err in NOT_DAMAGE else 'bad'
st4 = lambda st: (st['no'], st['size'], st['changed'], st['kind'])
WHY = ['']
REASONS = [('no fumefs here', 'no fumefs here'), ('damaged header', 'the header is damaged'), ('version ', 'a version of fumefs not known here'), ('senseless header', 'the header makes no sense'),
    ('made for ', 'the area does not have the size it was made with'), ('outside', 'the header cannot be read'), ('wrong passphrase', 'wrong passphrase'), ("the certificate is not the vault's", "the certificate is not the vault's"), ('no P-256 key in the certificate', "the certificate is not the vault's"),
    ('does not pass its check', 'the master key is damaged'), ('somebody changed the header', 'somebody changed the header'), ('no whole tree: nothing can be read', 'no whole tree: nothing can be read')]
def reason(why, err):                                   # does fumeos give the tool's reason?
    if why == 'not a point on P-256': return err in ("the certificate is not the vault's", 'the master key is damaged')     # the tool does not say which of the two points
    return err == next((b for a, b in REASONS if why.startswith(a)), why)
def told(ref):                                          # what the reference finds, in fumeos's words
    out = []
    for x in ref:
        m = re.match(r'file (\d+) has (\d+) names$', x)
        if m: x = f'file {m[1]} ' + ('has no name' if m[2] == '0' else 'has more than one name' if m[1] != '1' else 'is the top folder and has a name')
        m = re.match(r'(block \d+): (does not pass its check|outside)$', x)
        if m: x = m[1] + ': no copy of this node is good'
        out.append('a name for nothing' if x.endswith(' is a name for nothing') else x)
    return collections.Counter(out)
def tells(says): return collections.Counter('a name for nothing' if x.startswith('a name for nothing') else x for x in says)
def plain(notes): return [re.sub(r' \(.*\)$', '', n) for n in notes]

COUNT = dict(areas=0, refused=0, files=0, lost=0); DEEP = 'the tree has more levels than this version can read'
def bits(b): return {i for i in range(len(b) * 8) if b[i >> 3] >> (i & 7) & 1}
def state(g, what):                                     # what writing will build on
    s = MA.ask(12); h = len(s.data) // 2; need((s.no, s.size, s.changed) == (g.slot, g.gen, g.nextno), f'{what}: superblock, save, next file: {(g.slot, g.gen, g.nextno)}, but {(s.no, s.size, s.changed)}')
    need(bits(s.data[:h]) == g.now, f'{what}: the blocks in use'); need((bits(s.data[h:]) if s.kind else set()) == g.before, f'{what}: the blocks of the save before')
def compare(m, what, phrase=PASS, quick=True, exact=True, extra=()):
    """The same questions to both. exact: fs_check finds as many things wrong. -> the reference, or None if it refused"""
    COUNT['areas'] += 1; MA.area(m); g = attempt(ref_open, m, phrase, quick); why = WHY[0]; r = MA.open(phrase)
    need(mine(r, 0) == (g if isinstance(g, str) else 0), f'{what}: open: {g}, but {r.err}, {r.says}')
    if isinstance(g, str): COUNT['refused'] += 1; need(reason(why, r.err) or r.err == DEEP and exact is False or not m.blocks, f'{what}: refused because {why}, but {r.err}'); need(MA.ask(4, 0, b'').fails, f'{what}: open after a refusal'); need(MA.ask(10).rax == 0, f'{what}: refused, but keys are left'); return None
    says = r.says; need(r.notes == len(says), f'{what}: [fsnotes]'); state(g, what); need(MA.ask(10, 1).rax == 0, f'{what}: open, and what only opening needs is still there')
    def find(p):
        a, b = attempt(g.lookup, p), MA.ask(4, 0, p); says.extend(b.says)
        need((a if isinstance(a, str) else st4(a)) == mine(b, (b.no, b.size, b.changed, b.kind)), f'{what}: find {p!r}: {a}, but {vars(b)}')
        return a
    def load(p, st):
        a = attempt(g.load, p); size = st['size'] if st['size'] < 1 << 20 else 1000
        room = size + R.choice([0, 0, 1, 5000]) if size < 1 << 19 else size
        b = MA.ask(6, room, p); says.extend(b.says); COUNT['files'] += 1
        if st['size'] > room and st['kind'] == F.FILE: a = 'no'
        need((a if isinstance(a, str) else a) == mine(b, b.data), f'{what}: load {p!r}: {a if isinstance(a, str) else len(a)}, but {b.err} {b.rax}')
        if b.fails: COUNT['lost'] += 1; need(b.data == bytes(room), f'{what}: something of {p!r} is left in the buffer')
        elif room and size and R.random() < .1:
            b = MA.ask(6, size - 1, p); need(b.fails and b.err == 'the file is too large' and b.data == bytes(size - 1), f'{what}: too little room')
    def go(p, depth):
        a, b = attempt(g.list, p), MA.ask(5, 0, p); says.extend(b.says)
        need((a if isinstance(a, str) else [(n, *st4(st)) for n, st in a]) == mine(b, b.list), f'{what}: list {p!r}: {a}, but {b.err} {b.list}')
        if isinstance(a, str): return
        for n, st in a:
            q = p + b'/' + n
            if not n or b'\0' in n or b'/' in n:
                if b'\0' not in n: find(q)
                continue
            if isinstance(find(q), str): continue
            if st['kind'] == F.FOLDER and depth < 4: go(q, depth + 1)
            load(q, st)
    go(b'', 0)
    for p in extra: find(p)
    a, b = attempt(g.check), MA.ask(7); a = ['damaged'] if isinstance(a, str) else a
    need(not b.fails and b.bad == len(b.says), f'{what}: check: {b.err} {b.bad} {b.says}')
    x, y = told(a), tells(b.says)
    # the same words, but where the tool gave up at once, and for what follows from a finding that both have. With a key in
    # the wrong node a number can have two entries, and the tool goes by the last, fumeos by the first
    follows = re.compile(r'file \d+ is (not under the top folder|in something that is no folder)$|a name for nothing$|data of file \d+, which does not exist$')
    wrong = lambda c: {k: v for k, v in c.items() if k.endswith(': a key in the wrong node')}
    need(x == y or not exact and (bool(y) if a == ['damaged'] else wrong(x) == wrong(y) if wrong(x) else bool(x) and not x - y and all(map(follows.match, y - x))), f'{what}: check: {a}, but {b.says}')
    need(plain(g.notes) == plain(says), f'{what}: notes: {g.notes}, but {says}')
    if R.random() < .2:                                 # the check has used the cache for itself
        go(b'', 3)
    return g
def closed():
    r = MA.ask(8); r = MA.ask(8); r = MA.ask(10); need(r.rax == 0, 'keys or contents are left in memory'); need(r.no < 6000, f'{r.no} bytes of stack')
    for op in (4, 5, 6, 7): need(MA.ask(op, 0, b'').err == 'no area is open', 'something works when closed')
    return r.no

# ---- areas made by the reference ----
SIZES = [0, 1, 1023, 1024, 1025, 4095, 4096, 4097, 65535, 65536, 65537, 66560, 66561, 131072, 200000]
def name():
    return R.choice([b'%d' % R.randrange(400), 'æøå'.encode() * R.randrange(1, 42), b'n' * R.randrange(1, 256), '漢字'.encode() * R.randrange(1, 42), '🙂'.encode() * R.randrange(1, 63),
                     b' ' * R.randrange(1, 4), b'...', '\ufffd\ud7ff\ue000\U0010ffff\u0080\u07ff\u0800'.encode()])
def fill(fs, n, sizes=SIZES):
    """n files and folders in few transactions, by the reference's own insert"""
    folders = [b'']; made = set()
    def do():
        for _ in range(min(n - len(made), 40)):
            p = R.choice(folders) + b'/' + name()
            if p in made: continue
            made.add(p); folder, nm = fs.parent(p); no = fs.nextno; fs.nextno += 1; now = R.randrange(1 << 33)
            fs.insert(F.k_name(folder, nm), struct.pack('<Q', no))
            if R.random() < .15 and p.count(b'/') < 5: folders.append(p); fs.insert(F.k_inode(no), F.INODE.pack(0, now, now, F.FOLDER, 0)); continue
            data = R.randbytes(R.choice(sizes + [R.randrange(3000)]))
            for off in range(0, len(data), F.RUN):
                d = data[off:off + F.RUN]; fs.insert(F.k_data(no, off), b'\0' + d if len(d) <= F.INLINE else b'\1' + fs.store(F.K_DATA, d).pack())
            fs.insert(F.k_inode(no), F.INODE.pack(len(data), now, now, F.FILE, 0))
    tries = 0
    while len(made) < n and tries < n: fs.change(do); tries += 1
    return made
MISSING = [b'/', b'//', b'nothing', b'/no/such', b'.', b'..', b'/a/../b', b'x' * 255, b'x' * 256, b'x' * 3000, b'a\x1fb', b'\x7f', b'\x80', b'\xc3', b'\xc0\x80', b'\xc1\xbf', b'\xe0\x80\x80', b'\xe0\x9f\xbf', b'\xe0\xa0\x80',
           b'\xed\xa0\x80', b'\xed\x9f\xbf', b'\xef\xbf\xbf', b'\xf0\x80\x80\x80', b'\xf0\x8f\xbf\xbf', b'\xf0\x90\x80\x80', b'\xf4\x8f\xbf\xbf', b'\xf4\x90\x80\x80', b'\xf5\x80\x80\x80', b'\xff', b'\xe6\xbc', b'a\xe6\xbc/b', b'\xf0\x9f\x99', b'\xc3\xc3\xa6']
def areas(kind):
    n = 0
    for i in range(14):
        phrase = R.choice([PASS, '', 'æøå 漢字', 'x' * 64, 'y' * 65, 'z' * 256])
        m, fs = new(R.choice([256, 1200, 2500]), phrase, R.choice([1, 2, 10]))
        try: fill(fs, R.choice([0, 1, 5, 30]))
        except F.Full: pass
        for p in list(attempt(lambda: [q for q, _ in fs.list(b'')]))[:3]:
            if R.random() < .5: attempt(fs.delete, b'/' + p)
        extra = MISSING + [R.randbytes(R.randrange(1, 9)).replace(b'\0', b'\1') for _ in range(40)]
        need(compare(m, f'area {i}', phrase, quick=False, extra=extra), 'refused'); n += 1
        if i < 4: need(compare(m, 'a wrong passphrase', phrase + '!' if len(phrase) < 256 else 'x', quick=False) is None, 'a wrong passphrase opens it'); need(MA.open('x' + PASS).err == 'wrong passphrase', 'that is not what it says')
    need(MA.open('x' * 257).err == 'the passphrase is too long', 'too long a passphrase')
    m = Mem(3, bytes(3 * BS)); need(compare(m, 'zeros') is None, 'zeros open'); need(MA.open().err == 'no fumefs here', 'zeros')
    for n2 in (0, 1, 2): compare(Mem(n2, bytes(n2 * BS)), f'{n2} blocks')
    m, fs = new(256, PASS, 3000); need(compare(m, '3000 iterations', quick=False), 'refused'); r = MA.ask(3, 1, PASS.encode()); need(r.fails and r.err == 'stopped' and MA.ask(10).rax == 0, 'stopped by the poll')
    MA.send(1, (1 << 20) + 1, b'', 1); need(MA.open().err == 'areas over 4 GB are too large for this version', 'too large an area'); MA.has = None
    return f'{n} areas of all kinds of files; stack {closed()} bytes'

def levels(kind):
    m, fs = new(9000); model = {}
    def do():
        for i in range(60):
            p = b'many%d' % len(model) + b'x' * R.randrange(180, 240); no = fs.nextno; fs.nextno += 1; d = R.randbytes(R.randrange(800, 1025)); model[p] = d
            fs.insert(F.k_name(1, p), struct.pack('<Q', no)); fs.insert(F.k_inode(no), F.INODE.pack(len(d), 1, 2, F.FILE, 0)); fs.insert(F.k_data(no, 0), b'\0' + d)
    while fs.node(fs.tree).level < 2 or len(model) < 500: fs.change(do)
    fill(fs, 40); g = compare(m, 'three levels'); need(g and not g.notes and all(g.load(p) == d for p, d in list(model.items())[:20]), 'three levels')
    nodes = []                                          # one copy of a node away, both away, in each level
    def walk(p):
        n = F.Node.unpack(g.fetch(p)); nodes.append((n.level, p)); [walk(v) for v in n.vals if n.level]
    walk(g.root); good = bytes(m.d)
    for l in range(fs.node(fs.tree).level + 1):
        p = R.choice([p for k, p in nodes if k == l])
        for bs in ((p.block,), (p.copy,), (p.block, p.copy)):
            for b in bs: m.d[b * BS + R.randrange(BS)] ^= 1 << R.randrange(8)
            g = compare(m, f'level {l}, blocks {bs} damaged'); need(g, 'nothing opens') if len(bs) == 1 else None; m.d[:] = good
    return f'a tree of three levels, {len(nodes)} nodes, with damage in each level'

def base():                                             # a small area with some history
    m, fs = new(500); old = [bytes(m.d)]; model = {}
    fs.mkdir('d')
    for i in range(26):
        p = R.choice([b'/f%d', b'/d/g%d']) % (i % 13); v = R.randbytes(R.choice([0, 10, 900, 1000, 5000, 9000, 70000] if i < 24 else [70000])); fs.save(p, v); model[p] = v; old.append(bytes(m.d))
    return m, fs, model, old
def damage(kind):
    m, fs, model, old = base(); good = bytes(m.d); used = sorted(Ref(m, fs.master, F.read_header(m)).now); n = 0
    need(compare(m, 'undamaged'), 'refused')
    blocks = [0, 1, 2, m.blocks - 1] + used
    if kind == 'damage':
        for b in blocks:                                # one bit of it
            m.d[b * BS + R.randrange(BS)] ^= 1 << R.randrange(8); need(compare(m, f'block {b} damaged', quick=b > 0), 'one bit, and nothing opens'); m.d[:] = good; n += 1
        for i in range(25):                             # it cannot be read
            m.cannot = set(R.sample(blocks, R.randrange(1, 6))); compare(m, f'{m.cannot} cannot be read'); m.cannot = set(); n += 1
        for i in range(25):                             # several blocks gone
            for b in R.sample(blocks, R.randrange(2, 9)): m.d[b * BS:(b + 1) * BS] = R.choice([bytes(BS), R.randbytes(BS)])
            compare(m, 'several blocks gone'); m.d[:] = good; n += 1
        return f'{n} kinds of damage, {len(blocks)} of them one bit in each block'
    def x(b): return slice(b * BS, (b + 1) * BS)
    for i in range(50):
        a, b = R.sample(blocks, 2); m.d[x(a)], m.d[x(b)] = good[x(b)], good[x(a)]; compare(m, f'blocks {a} and {b} swapped'); m.d[:] = good
        o = R.choice(old); b = R.choice(blocks); m.d[x(b)] = o[x(b)]; compare(m, f'an old block {b}'); m.d[:] = good
    for o in old:                                       # every older superblock in each place, and both
        for bs in ((1,), (2,), (1, 2)):
            for b in bs: m.d[x(b)] = o[x(b)]
            compare(m, f'old superblocks {bs}'); m.d[:] = good
        m.d[x(1)] = o[x(2)]; compare(m, 'a superblock in the other place'); m.d[:] = good
        m.d[:] = o; need(compare(m, 'an old area'), 'an old area is refused'); m.d[:] = good
    m.d[x(1)], m.d[x(2)] = good[x(2)], good[x(1)]; need(compare(m, 'superblocks swapped') is None, 'swapped superblocks open'); m.d[:] = good
    other, _ = new(500); m.d[BS:3 * BS] = other.d[BS:3 * BS]; need(compare(m, 'superblocks of another area') is None, 'they open'); m.d[:] = good
    for k in [1, 2, 3, 4, 100, 498, 499] + R.sample(range(5, 499), 8): compare(Mem(k, good[:k * BS]), f'cut to {k} blocks')
    for k in (501, 600): compare(Mem(k, good + bytes((k - 500) * BS)), f'made longer, {k} blocks')
    t = Mem(499, good[:499 * BS]); t.d[x(498)] = good[x(499)]; compare(t, 'one block less, both headers there')
    return 'swapped and old blocks, old superblocks, cut and longer areas'

def headers(kind):
    m, fs, model, old = base(); good = bytes(m.d); last = m.blocks - 1; n = 0
    def put(at, b, h=True, s=True):                     # with its HMAC and sum right, or not
        b = bytearray(b)
        if h: b[F.H_MAC:F.H_SUM] = hmac.new(fs.kh, b[:F.H_MAC], hashlib.sha256).digest()
        if s: b[F.H_SUM:] = hashlib.sha256(b[:F.H_SUM]).digest()
        m.d[at * BS:(at + 1) * BS] = b
    H = good[:BS]; nc = struct.unpack_from('<H', H, 52)[0]
    def edit(off, data): b = bytearray(H); b[off:off + len(data)] = data; return b
    spki = V._SPKI + b'\x03\x42\0\4'; at = H.find(spki); I = lambda v: struct.pack('<I', v); W = lambda v: struct.pack('<H', v)
    other = V.public(12345)
    edits = dict(magic=(0, b'fUMEFS'), version=(8, I(2)), blocksize=(12, I(512)), id=(16, b'x'), smaller=(32, struct.pack('<Q', 499)), larger=(32, struct.pack('<Q', 1 << 32)), change=(40, b'\xff' * 8),
        none=(48, I(0)), toomany=(48, I(50000001)), all=(48, b'\xff' * 4), others=(48, I(3)), nocert=(52, W(0)), shortcert=(52, W(at - 512 + 25)), shorter=(52, W(at - 512 + 24)), justshort=(52, W(at - 512 + 88)),
        justenough=(52, W(at - 512 + 89)), longcert=(52, W(1400)), toolong=(52, W(1401)), owner=(54, W(1400)), ownertoolong=(54, W(1401)), salt=(64, b'12'), nonce=(80, b'12'), locked=(104, b'12'), locktag=(136, b'12'),
        point=(160, b'\3'), offcurve=(170, b'12'), otherpoint=(160, other), zeropoint=(161, bytes(64)), mnonce=(230, b'12'), master=(250, b'12'), mtag=(290, b'12'), recovery=(330, b'12'), spki=(at, b'12'), certkey=(at + 24, other),
        certpoint=(at + 30, b'12'), first=(512, spki + b'x' * 70), certhead=(512, b'x' * 9), ownercert=(2048, b'an owner'), rest=(3900, b'12'))
    for what, (off, data) in edits.items():
        for ways in ((True, True), (False, True), (False, False)):
            b = edit(off, data); put(0, b, *ways); compare(m, f'{what} in the first header', quick=False)
            put(last, b, *ways); compare(m, f'{what} in both headers', quick=False); m.d[:] = good; n += 2
    F.passwd(fs, 'battery staple', PASS); two = bytes(m.d)                                # the copies of different age
    for a, b in ((good, two), (two, good), (two, two)):
        m.d[:BS] = a[:BS]; m.d[last * BS:] = b[last * BS:]
        for p in (PASS, 'battery staple'): compare(m, 'headers of different age', p, quick=False); n += 1
    d = 5; h = F.read_header(m); h.cert = V.certificate(d, 'x'); h.set_pass(d + V.N, PASS); e = V.new_private(); pub, to, nonce = V.public(e), V.public(d), R.randbytes(24)
    ct, tag = V.seal(V.hkdf(V.ecdh(e, to), h.id, b'fumefs master key' + pub + to), nonce, fs.master, b'fumefs master key' + h.id); h.master = pub + nonce + ct + tag
    for key, opens in ((d, True), (d + V.N, False)):     # the one thing here that the tool takes and fumeos does not
        h.set_pass(key, PASS); m.d[:] = good; m.d[:BS] = m.d[last * BS:] = h.pack(fs.kh); need(not isinstance(attempt(ref_open, m, PASS, False), str), 'the tool refuses it, too'); MA.area(m); r = MA.open()
        need(r.fails != opens and (opens or r.err == "the certificate is not the vault's"), f'private key {key:x}: {r.err}'); n += 1
    return f'{n} changed headers'

# ---- areas with everything sealed as it should be, by somebody who has the keys and means harm ----
class Forge:
    def __init__(self): self.m, self.fs = new(700); self.good = bytes(self.m.d); self.at = 3
    def begin(self): self.m.d[:] = self.good; self.at = 20
    def take(self, n): self.at += n; return self.at - n
    def seal(self, kind, data, change=None, single=None, places=None):
        """data -> its pointer. change(p) before it is sealed, so that the tag is right for the changed pointer"""
        p = F.Ptr(0, 0, len(data), kind, 7, R.randbytes(24), b'\0' * 16); n = max(p.count, 1); p.block = self.take(n)
        if (kind == F.K_NODE) if single is None else not single: p.copy = self.take(n)
        if places: p.block, p.copy = places
        if change: change(p)
        ct, p.tag = V.seal(self.fs.kd, p.nonce, data + bytes(-len(data) % BS), p.aad(self.fs.id))
        for b in (p.block, p.copy):
            if 3 <= b and b * BS + len(ct) <= len(self.m.d) - BS: self.m.write(b, ct)
        return p
    def raw(self, level, entries, z=0, n=None, used=None, z2=0, tail=b'', offs=None, room=None):   # a node, with any field wrong
        at = 8 + 2 * len(entries); where = []; body = b''
        for i, (k, v) in enumerate(entries):
            where.append(at + len(body)); kl, vl = (room or {}).get(i, (len(k), len(v))); body += struct.pack('<HH', kl & 65535, vl & 65535) + k + v
        for i, d in (offs or {}).items(): where[i] = where[i] + d & 65535
        b = struct.pack('<BBHHH', level, z, len(entries) if n is None else n, at + len(body) if used is None else used, z2) + b''.join(struct.pack('<H', w) for w in where) + body
        return (b + tail).ljust(BS, b'\0')[:BS]
    def node(self, level, entries, **k):
        p = {x: k.pop(x) for x in ('change', 'single', 'places') if x in k}; return self.seal(F.K_NODE, self.raw(level, entries, **k), **p)
    def supers(self, root, gen=100, nextno=50, slots=(1, 2)):
        for s in slots:
            t = F.SUPER.pack((gen + s) % 2**64, 1, nextno, 9, root if isinstance(root, bytes) else root.pack()); nonce = R.randbytes(24)
            ct, tag = V.seal(self.fs.ks, nonce, t + bytes(F.SBTEXT - len(t)), b'fumefs superblock' + self.fs.id + bytes([s])); self.m.write(s, nonce + tag + ct)
    def entries(self):                                  # d(2) with e(6, empty); a(3) in the tree; b(4) one piece; c(5) two
        f = self; A, B, C = R.randbytes(700), R.randbytes(5000), R.randbytes(65546); ino = lambda s, k=F.FILE: F.INODE.pack(s, 5, 6, k, 0); num = lambda n: struct.pack('<Q', n)
        self.b, self.c = f.seal(F.K_DATA, B), f.seal(F.K_DATA, C[:65536])
        return {F.k_inode(1): ino(0, 2), F.k_inode(2): ino(0, 2), F.k_inode(3): ino(700), F.k_inode(4): ino(5000), F.k_inode(5): ino(65546), F.k_inode(6): ino(0),
                F.k_name(1, b'a'): num(3), F.k_name(1, b'b'): num(4), F.k_name(1, b'c'): num(5), F.k_name(1, b'd'): num(2), F.k_name(2, b'e'): num(6),
                F.k_data(3, 0): b'\0' + A, F.k_data(4, 0): b'\1' + self.b.pack(), F.k_data(5, 0): b'\1' + self.c.pack(), F.k_data(5, 65536): b'\0' + C[65536:]}
    def tree(self, e, per=5, up=None):                  # entries -> root, of nodes with so many entries
        level, l = 0, sorted(e.items())
        while True:
            l = [(x[0][0], self.node(level, x).pack()) for x in (l[i:i + per] for i in range(0, len(l), per))]
            if len(l) == 1: return F.Ptr(*F.PTR.unpack(l[0][1]))
            level += 1
def forged(kind):
    f = Forge(); n = [0, 0]; Q = struct.pack; ino = F.INODE.pack
    def look(root, what, **k):
        f.supers(root, **k); g = compare(f.m, what, exact=False, extra=[b'a', b'b', b'c', b'd/e', b'a/b', b'zz']); n[0] += 1; n[1] += g is None; return g
    def case(what, change, per=5, **k): f.begin(); e = f.entries(); change(e); return look(f.tree(e, per), what, **k)
    need(case('nothing wrong', lambda e: None), 'refused'); need(not f.fs.notes, 'notes')
    if kind == 'entries':
        num = lambda v: Q('<Q', v); i, nm, dk = F.k_inode, F.k_name, F.k_data
        def up(**k): return lambda e: e.update({eval(a, dict(i=i, nm=nm, dk=dk)): v for a, v in k.items()})
        def setk(k, v): return lambda e: e.update({k: v})
        def out(*ks): return lambda e: [e.pop(k) for k in ks]
        def ptr(k, **c):                                # the pointer of a piece changed, tag made to fit or not
            def do(e):
                p = F.Ptr(*F.PTR.unpack(e[k][1:])); fit = c.pop('fit', False)
                if fit: d = R.randbytes(p.length); p = f.seal(F.K_DATA, d, lambda p: [setattr(p, a, v) for a, v in c.items()])
                else: [setattr(p, a, v) for a, v in c.items()]
                e[k] = b'\1' + p.pack()
            return do
        cases = {'no top folder': out(i(1)), 'top folder a file': setk(i(1), ino(0, 1, 1, 1, 0)), 'top folder of no kind': setk(i(1), ino(0, 1, 1, 9, 0)), 'an entry missing': out(i(4)), 'a folder entry missing': out(i(2)),
            'a name missing': out(nm(1, b'a')), 'no names': out(nm(1, b'a'), nm(1, b'b'), nm(1, b'c'), nm(1, b'd'), nm(2, b'e')), 'a name for nothing': setk(nm(1, b'q'), num(77)), 'two names': setk(nm(1, b'q'), num(3)),
            'a name for the top': setk(nm(2, b'q'), num(1)), 'in itself': setk(nm(2, b'q'), num(2)), 'a huge number': setk(nm(1, b'q'), b'\xff' * 8), 'a name without letters': setk(nm(1, b''), num(3)),
            'a circle': lambda e: (e.pop(nm(1, b'd')), e.update({i(7): ino(0, 1, 1, 2, 0), nm(2, b'x'): num(7), nm(7, b'y'): num(2)})), 'its own folder only': lambda e: (e.pop(nm(1, b'd')), e.update({nm(2, b'x'): num(2)})),
            'a name with /': setk(nm(1, b'a/b'), num(3)), 'a name with 0': setk(nm(1, b'a\0'), num(3)), 'dots': setk(nm(1, b'..'), num(3)), 'not UTF-8': setk(nm(1, b'\xff\xfe'), num(3)), 'a very long name': setk(nm(1, b'n' * 900), num(3)),
            'a very long name of ff': setk(nm(1, b'\xff' * 280), num(3)), 'in a file': setk(nm(3, b'q'), num(6)), 'in nothing': setk(nm(44, b'q'), num(6)), 'a name of 7 bytes': setk(nm(1, b'a'), b'\3' + bytes(6)), 'of 9': setk(nm(1, b'a'), b'\3' + bytes(8)), 'of none': setk(nm(1, b'a'), b''),
            'entry too short': setk(i(3), ino(700, 5, 6, 1, 0)[:31]), 'too long': setk(i(3), ino(700, 5, 6, 1, 0) + b'\0'), 'empty': setk(i(3), b''), 'entry of a folder too short': setk(i(2), b'x'),
            'size too large': setk(i(3), ino(701, 5, 6, 1, 0)), 'too small': setk(i(3), ino(699, 5, 6, 1, 0)), 'zero': setk(i(3), ino(0, 5, 6, 1, 0)), 'huge': setk(i(3), ino(2**64 - 1, 5, 6, 1, 0)), 'half huge': setk(i(4), ino(2**32 + 5000, 5, 6, 1, 0)),
            'size of c without its end': setk(i(5), ino(65536, 5, 6, 1, 0)), 'an empty file with a size': setk(i(6), ino(1, 5, 6, 1, 0)), 'a folder with data': setk(i(3), ino(700, 5, 6, 2, 0)), 'no kind': setk(i(3), ino(700, 5, 6, 0, 0)), 'kind 1 and more': setk(i(3), ino(700, 5, 6, 257, 0)),
            'the last word set': setk(i(3), ino(700, 5, 6, 1, 9)), 'the first piece missing': out(dk(5, 0)), 'the last': out(dk(5, 65536)), 'both': out(dk(5, 0), dk(5, 65536)), 'the only one': out(dk(4, 0)),
            'a piece too much': setk(dk(3, 700), b'\0more'), 'an empty piece at the end': setk(dk(3, 700), b'\0'), 'an empty piece of an empty file': setk(dk(6, 0), b'\0'), 'a piece further on': lambda e: e.update({dk(3, 1): e.pop(dk(3, 0))}),
            'a piece in between': setk(dk(5, 100), b'\0abc'), 'a value of nothing': setk(dk(3, 0), b''), 'kind 2 of value': lambda e: e.update({dk(4, 0): b'\2' + e[dk(4, 0)][1:]}), 'kind 255': setk(dk(3, 0), b'\xff' + bytes(700)), 'kind 2 of value, a node': lambda e: e.update({dk(4, 0): b'\2' + f.node(0, []).pack(), i(4): ino(4096, 1, 1, 1, 0)}), 'kind 2 of value, two files, one run': lambda e: (e.update({dk(4, 0): b'\2' + e[dk(4, 0)][1:]}), e.update({dk(6, 0): e[dk(4, 0)], i(6): e[i(4)]})), 'kind 2 of value, too long': lambda e: e.update({dk(4, 0): b'\2' + e[dk(4, 0)][1:] + b'x'}),
            'a node as data': lambda e: e.update({dk(4, 0): b'\1' + f.node(0, []).pack(), i(4): ino(4096, 1, 1, 1, 0)}), 'pointer too short': lambda e: e.update({dk(4, 0): e[dk(4, 0)][:-1]}), 'too long a pointer': lambda e: e.update({dk(4, 0): e[dk(4, 0)] + b'x'}), 'pointer of nothing': setk(dk(4, 0), b'\1'), 'pointer of zeros': setk(dk(4, 0), b'\1' + bytes(64)),
            'data of nobody': setk(dk(30, 0), b'\0abc'), 'data of nobody, twice': up(**{'dk(30,0)': b'\0abc', 'dk(30,3)': b'\0abc'}), 'two files, one run': lambda e: e.update({dk(6, 0): e[dk(4, 0)], i(6): e[i(4)]}), 'data in the tree, long': lambda e: e.update({dk(3, 0): b'\0' + bytes(3500), i(3): ino(3500, 1, 1, 1, 0)}),
            'an unknown kind of key': setk(b'\4abc', b'abc'), 'kind 0': setk(b'\0', b'abc'), 'kind 255 of key': setk(b'\xff' * 9, b''), 'a short key': setk(b'\1', b'abc'), 'a short name key': setk(b'\2\0\0\0\0\0\0\0', num(3)), 'a short data key': setk(dk(3, 0)[:16], b'\0abc'), 'a long one': setk(dk(3, 0) + b'\0', b'\0abc'), 'only a long one': lambda e: e.update({dk(3, 0) + b'\0': e.pop(dk(3, 0))}), 'a long entry key': setk(i(3) + b'\0', ino(1, 1, 1, 1, 1)), 'a short data key at the end': setk(dk(6, 0)[:9], b'\0abc')}
        for c in (dict(block=0), dict(block=1), dict(block=2), dict(block=699), dict(block=698), dict(block=700), dict(block=2**32 - 1), dict(copy=1), dict(copy=699), dict(copy=600), dict(length=0), dict(length=4999), dict(length=5001), dict(length=8192), dict(length=8193), dict(length=65537),
                  dict(length=100000), dict(length=2**32 - 1), dict(kind=0), dict(kind=1), dict(kind=3), dict(kind=2**31), dict(gen=0), dict(nonce=bytes(24)), dict(tag=bytes(16)), dict(block=0, copy=600), dict(block=600, copy=601), dict(block=600, copy=600), dict(block=697, copy=600)):
            for fit in (False, True): cases[f'pointer with {c}, {fit}'] = ptr(dk(4, 0), fit=fit, **c)
        def longer(e, d=R.randbytes(65537)): e[dk(4, 0)] = b'\1' + f.seal(F.K_DATA, d).pack(); e[i(4)] = ino(65537, 1, 1, 1, 0)
        cases['a piece of 65537 bytes'] = longer
        for what, c in cases.items():
            for per in (5, 40): case(what, c, per) if not (per == 40 and 'long' in what and 'data' in what) else None
        case('numbers not given out', lambda e: None, nextno=4)
        ks = list(f.entries())
        for _ in range(60):                             # a few of them, by chance
            def some(e):
                for _ in range(R.randrange(1, 4)):
                    k = R.choice(ks)
                    if k not in e: continue
                    v = e.pop(k); w = R.randrange(5)
                    if w == 0: continue
                    b = bytearray(k if w == 1 else v)
                    if w in (1, 2) and b: b[R.randrange(min(len(b), 70))] = R.randrange(256)
                    if w == 3: b = b[:R.randrange(len(b) + 1)]
                    if w == 4: b += R.randbytes(R.randrange(1, 9))
                    if w == 1: e[bytes(b)] = v
                    else: e[k] = bytes(b)
            case('entries changed by chance', some, R.choice([3, 5, 40]))
        return f'{n[0]} sealed areas with senseless entries, {n[1]} refused at once'

    def leaf(entries=None, **k): return f.node(0, entries if entries is not None else [], **k)
    def nodecase(what, **k):                            # such a leaf as the only node, and as one below
        f.begin(); l = sorted(f.entries().items())[:11]; look(f.node(0, l, **k), what); f.begin(); l = sorted(f.entries().items())
        look(f.node(1, [(l[0][0], f.node(0, l[:5]).pack()), (l[5][0], f.node(0, l[5:11], **k).pack()), (l[11][0], f.node(0, l[11:]).pack())]), what + ', below')
    full = lambda l: 8 + sum(6 + len(k) + len(v) for k, v in l)
    for what, k in {'second byte': dict(z=1), 'last word': dict(z2=1), 'no entries said': dict(n=0), 'one less': dict(n=10), 'one more': dict(n=12), 'very many': dict(n=65535), 'nothing in use': dict(used=0), 'all in use': dict(used=4096), 'more than all': dict(used=4097), 'a lot': dict(used=65535), 'something behind': dict(tail=b'\1'),
                    'at the very end': dict(tail=bytes(3000) + b'\1' * 1000), 'first offset': dict(offs={0: 1}), 'offset less': dict(offs={3: -1}), 'last offset': dict(offs={-1: 4}), 'offset of another': dict(offs={2: 40}), 'offset of its neighbour': dict(offs={2: 45}), 'offset far away': dict(offs={2: 40000}),
                    'no key': dict(room={0: (0, 41)}), 'key longer': dict(room={0: (10, 31)}), 'key shorter': dict(room={0: (8, 33)}), 'key huge': dict(room={2: (65535, 32)}), 'value huge': dict(room={2: (9, 65535)}), 'last value longer': dict(room={5: (10, 9)}), 'both huge': dict(room={4: (65535, 65535)})}.items(): nodecase(what, **k)
    f.begin(); l = sorted(f.entries().items()); two = l[:5], l[5:]
    look(f.node(0, l[1::-1] + l[2:]), 'out of order'); look(f.node(0, [l[0], l[0]] + l[1:]), 'the same key twice'); look(leaf(), 'an empty tree'); look(leaf(l), 'one leaf')
    look(leaf(l, single=True), 'a node without a copy')
    A, B = f.node(0, two[0]), f.node(0, two[1]); a, b = (two[0][0][0], A.pack()), (two[1][0][0], B.pack()); m0 = bytes(f.m.d)
    def inner(what, entries, level=1, **k): f.m.d[:] = m0; f.at = 300; r = f.node(level, entries, **k); return look(r, what)
    need(inner('two leaves', [a, b]), 'refused')
    for lv in (0, 2, 7, 8, 200): inner(f'level {lv} above leaves', [a, b], lv)
    inner('no children', []); inner('one', [a]); inner('one leaf twice', [a, (b[0], A.pack())]); inner('leaves the other way round', [(a[0], B.pack()), (b[0], A.pack())]); inner('a first key too high', [(b'\1' + bytes(7) + b'\3', A.pack()), b]); inner('too low', [a, (b'\1' + bytes(7) + b'\3', B.pack())])
    inner('a key between', [a, (b[0][:-1], B.pack())]); inner('high keys', [(b'\xfe', A.pack()), (b'\xff', B.pack())]); inner('short pointer', [a, (b[0], B.pack()[:63])]); inner('long pointer', [a, (b[0], B.pack() + b'\0')]); inner('a pointer of zeros', [a, (b[0], bytes(64))])
    inner('data as a node', [a, (b[0], f.b.pack())])
    f.m.d[:] = m0; f.at = 300; look(f.node(1, [a, b, (b'\3' + b'\xff' * 9, leaf().pack())]), 'an empty leaf')
    f.m.d[:] = m0; f.at = 300; look(f.node(1, [(l[0][0], f.node(0, l[:11]).pack()), (F.k_name(1, b''), f.node(0, l[11:]).pack())]), 'names left of where they belong')
    # a senseless node where a good one of the older save is in the cache: that one must not be taken for it
    f.m.d[:] = m0; f.at = 300; root = f.node(1, [a, b]); where = struct.unpack_from('<I', A.tag)[0] % 768; f.at = 310; bad = None
    while not bad or struct.unpack_from('<I', bad.tag)[0] % 768 != where: f.at = 310; bad = leaf(l[:3], z=1)
    f.at = 320; f.supers(root, slots=(1,)); f.supers(f.node(1, [(a[0], bad.pack())]), slots=(2,)); n[0] += 1
    need(compare(f.m, 'one place in the cache for a good and a bad node'), 'the older save')
    f.m.d[:] = m0; look(f.b, 'data as the root'); look(bytes(64), 'no root'); look(b'\xff' * 64, 'a root of ff')
    f.m.d[:] = m0; look(f.seal(F.K_DATA, f.raw(1, [a, b])), 'a root called data')
    x = f.node(1, [a]); look(f.node(2, [(a[0], x.pack()), b]), 'leaves on two levels'); y = f.node(1, [b]); look(f.node(2, [(a[0], x.pack()), (b[0], y.pack())]), 'three levels')
    for c in (dict(block=0), dict(block=2), dict(block=699), dict(block=700), dict(block=2**32 - 1), dict(copy=0), dict(copy=2), dict(copy=699), dict(copy=A.block), dict(block=B.copy), dict(length=0), dict(length=4095), dict(length=4097), dict(length=8192), dict(length=2**32 - 1), dict(kind=0), dict(kind=2), dict(kind=3), dict(gen=2**64 - 1)):
        f.m.d[:] = m0; f.at = 300; r = f.seal(F.K_NODE, f.raw(1, [a, b]), lambda p: [setattr(p, k, v) for k, v in c.items()]); look(r, f'root with {c}')
        q = f.seal(F.K_NODE, f.raw(0, two[1]), lambda p: [setattr(p, k, v) for k, v in c.items()]); look(f.node(1, [a, (b[0], q.pack())]), f'child with {c}')
        q = F.Ptr(*F.PTR.unpack(b[1])); [setattr(q, k, v) for k, v in c.items()]; inner(f'child changed, {c}', [a, (b[0], q.pack())])
    f.m.d[:] = m0; f.at = 300; s = f.seal(F.K_NODE, f.raw(1, [a, b]), places=(300, 300)); look(s, 'both copies in one place'); s = f.node(1, [a, b], places=(400, 401)); look(s, 'copies side by side')
    for depth in (7, 8, 9, 12):                         # levels one above the other
        f.m.d[:] = m0; f.at = 300; p = leaf(l)
        for i in range(1, depth): p = f.node(i, [(l[0][0], p.pack())])
        g = look(p, f'{depth} levels'); need(bool(g) == (depth <= 8), f'{depth} levels')
        if depth > 8:
            need(MA.open().err == DEEP, 'the reason')
            for slot in (1, 2): f.m.d[slot * BS + 99] ^= 1
            need(compare(f.m, 'after that, no superblock') is None and MA.open().err == 'no whole tree: nothing can be read', 'the reason given is that of the area before')
    # a node that points to itself: with the key a tag can be chosen first, and 16 free bytes made to fit it
    f.m.d[:] = m0; f.at = 300
    def loop(level, others, before=0):
        for _ in range(400):
            p = F.Ptr(300, 301, BS, F.K_NODE, 7, R.randbytes(24), R.randbytes(16)); key = b'\1' + bytes(8)
            head = 8 + 2 * (1 + others); pad = -(head + 4 + 9 + 64 + 4 + 1) % 16                # where the free bytes begin: at a multiple of 16
            ents = [(key, p.pack())] + ([(b'\2' + bytes(pad) + bytes(16) + b'k', a[1])] if others else [])
            if not others: ents = [(b'\1' + bytes(-(8 + 2 + 4 + 1) % 16) + bytes(16), p.pack())]
            raw = bytearray(f.raw(level, ents)); free = (head + 4 + 9 + 64 + 4 + 1 + pad) if others else 8 + 2 + 4 + 1 + (-(8 + 2 + 4 + 1) % 16)
            k, s = V._stream(f.fs.kd, p.nonce, BS); ct = bytearray(V._xor(bytes(raw), s)); ct[free:free + 16] = bytes(16); aad = p.aad(f.fs.id)
            r = int.from_bytes(k[:16], 'little') & 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF; P = 2**130 - 5
            text = V._pad(aad) + bytes(ct) + struct.pack('<QQ', len(aad), BS); acc = 0
            for i in range(0, len(text), 16): acc = (acc + int.from_bytes(text[i:i + 16] + b'\1', 'little')) * r % P
            power = (len(text) - len(V._pad(aad)) - free) // 16; back = pow(pow(r, power, P), P - 2, P)
            t = (int.from_bytes(p.tag, 'little') - int.from_bytes(k[16:], 'little')) % 2**128
            for j in range(4):
                if t + (j << 128) >= P: break
                x = (t + (j << 128) - acc) * back % P
                if x < 2**128:
                    ct[free:free + 16] = x.to_bytes(16, 'little')
                    try: out = V.unseal(f.fs.kd, p.nonce, bytes(ct), p.tag, aad); nd = F.Node.unpack(out)
                    except V.Bad: continue
                    q = nd.vals[0]; need(q.pack() == p.pack(), 'the loop does not close'); f.m.write(300, bytes(ct)); f.m.write(301, bytes(ct)); return p
        need(False, 'no loop could be made')
    for lv in (1, 3, 7):
        for o in (0, 1): need(look(loop(lv, o), f'a loop at level {lv}, {o} other children') is None, 'a loop opens'); f.m.d[:] = m0
    f.at = 310; p = loop(1, 0); look(f.node(2, [(a[0], p.pack())]), 'a loop below'); f.m.d[:] = m0
    f.at = 300; good = f.node(1, [a, b])                # the newer save senseless, the older one good; and the numbers of the saves
    for bad in (bytes(64), f.b.pack(), leaf(l, z=1).pack()):
        for g1, g2 in ((5, 6), (6, 5), (5, 5), (2**64 - 1, 1), (0, 2**63)):
            for x, y in ((good.pack(), bad), (bad, good.pack()), (good.pack(), good.pack())):
                f.supers(x, g1 - 1, slots=(1,)); f.supers(y, g2 - 2, slots=(2,)); compare(f.m, f'saves {g1} and {g2}', exact=False); n[0] += 1
    for i in range(150):                                # bytes of a node changed by chance, before it is sealed
        f.m.d[:] = m0; f.at = 300; raw = bytearray(f.raw(0, two[1])); up = bytearray(f.raw(1, [a, b])); t = R.choice([raw, up])
        for _ in range(R.randrange(1, 4)): t[R.choice([R.randrange(8), R.randrange(60), R.randrange(BS)])] = R.choice([0, 1, 255, R.randrange(256)])
        if t is raw: q = f.seal(F.K_NODE, bytes(raw)); r = f.node(1, [a, (b[0], q.pack())])
        else: r = f.seal(F.K_NODE, bytes(up))
        look(r, f'node changed by chance, {i}')
    return f'{n[0]} sealed areas with senseless nodes and pointers, {n[1]} refused at once'

def faces(kind):
    """Nodes whose two copies pass the same tag and say different things: who has the keys can choose 16 bytes so.
    What the walk saw in the first copy is then no promise about the second."""
    f = Forge(); f.m, f.fs = new(1200); f.good = bytes(f.m.d); n = 0; P = 2**130 - 5
    def forge(p, text, at):                             # text sealed, with 16 bytes from at on such that the tag is that of p. None: not with this nonce
        k, s = V._stream(f.fs.kd, p.nonce, len(text)); ct = bytearray(V._xor(text, s)); ct[at:at + 16] = bytes(16); aad = V._pad(p.aad(f.fs.id))
        r = int.from_bytes(k[:16], 'little') & 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF; data = aad + bytes(ct) + struct.pack('<QQ', 40, len(ct)); acc = 0
        for i in range(0, len(data), 16): acc = (acc + int.from_bytes(data[i:i + 16] + b'\1', 'little')) * r % P
        back = pow(pow(r, (len(data) - len(aad) - at) // 16, P), P - 2, P); want = (int.from_bytes(p.tag, 'little') - int.from_bytes(k[16:], 'little')) % 2**128
        for t in range(want, P, 2**128):
            x = (t - acc) * back % P
            if x < 2**128: ct[at:at + 16] = x.to_bytes(16, 'little'); V.unseal(f.fs.kd, p.nonce, bytes(ct), p.tag, p.aad(f.fs.id)); return bytes(ct)
    def two(first, second, at):
        for _ in range(400):
            keep = f.at; p = f.seal(F.K_NODE, first); ct = forge(p, second(p), at)
            if ct: f.m.write(p.copy, ct); return p
            f.at = keep
        need(False, 'no such node could be made')
    top = F.k_inode(1), F.INODE.pack(0, 1, 1, 2, 0); wide = b'\1' + bytes(39)      # the free bytes lie in this key
    def run(b):                                         # a pointer to b blocks (this node is not one of them), said to be a node
        return lambda p: f.raw(1, [(wide, F.Ptr(100, 0, b * BS, F.K_NODE, 7, bytes(24), bytes(16)).pack())])
    def itself(p): return f.raw(1, [(wide, p.pack())] + [(bytes([2 + i]), p.pack()) for i in range(54)])
    def shared(levels):                                 # 57 pointers to the same node, on each level: no loop, but no end either
        q = f.node(0, [top, (F.k_name(1, b'x'), struct.pack('<Q', 1))])
        for l in range(1, levels): q = f.node(l, [(F.k_name(1, bytes([i + 1])), q.pack()) for i in range(50)])
        return lambda p: f.raw(levels, [(wide, q.pack())] + [(F.k_name(1, bytes([i + 1])), q.pack()) for i in range(45)])
    for what, second, at in (('a node of 17 blocks', lambda: run(17), 16), ('of 900 blocks', lambda: run(900), 16), ('of 4 GB', lambda: run(2**20 - 1), 16), ('of none', lambda: run(0), 16),
                             ('itself', lambda: itself, 128), ('2 levels', lambda: shared(2), 128), ('7 levels', lambda: shared(7), 128)):
        f.begin(); e = f.entries(); root = two(f.raw(0, sorted(e.items())), second(), at); f.supers(root)
        g = compare(f.m, f'two faces: {what}'); need(g, 'refused'); n += 1; r = MA.ask(7); need(r.says == [f'block {root.copy}: not the same as its other copy'], f'{what}: {r.says}')
        for op, arg in ((7, b''), (5, b''), (6, b'c'), (4, b'd/e')):        # and once it is open, only the other copy can be read
            f.m.cannot = set(); MA.area(f.m); need(not MA.open().fails, 'open'); MA.ask(7)      # which empties the cache
            f.m.cannot = {root.block}; MA.area(f.m); r = MA.ask(op, 100000 if op == 6 else 0, arg); need(r.bad if op == 7 else r.fails, f'{what}, the other copy, op {op}: {vars(r)}')
        f.m.cannot = set(); n += 4
    return f'{n} times a node with two faces'

SPREAD = lambda s: b''.join(s[i:i + 4] + bytes(4) for i in range(0, len(s), 4))
def residue(kind):
    """Which secrets are left in the storage of crypto.inc, seal.inc, fs.inc and on the stack"""
    m, fs = new(256, 'zebra quartz lantern 0417', 1500); pw = b'zebra quartz lantern 0417'; text = R.randbytes(900); big = R.randbytes(70000); fs.save('/a', text); fs.save('/big', big); h = F.read_header(m); l = h.locked
    k1 = hashlib.pbkdf2_hmac('sha256', pw, l[:16], 1500); d = h.private(pw.decode()); to = F.certificate_key(h.cert); z = V.ecdh(d, h.master[:65]); be = lambda v: v.to_bytes(32, 'big')
    kek = V.hkdf(z, h.id, b'fumefs master key' + h.master[:65] + to); extra = lambda s: hmac.digest(h.id, s, 'sha256')
    opening = dict(passphrase=pw, slow=k1, private=be(d), shared=z, montgomery=be((int.from_bytes(z, 'big') << 256) % V.P), kek=kek, master=fs.master, header=fs.kh, prk1=extra(z), prk2=extra(fs.master))
    for k in list(opening): opening.update({f'{k} ^ {x:x}': bytes(b ^ x for b in opening[k]) for x in (0x36, 0x5c)})
    using = dict(data=fs.kd, superblocks=fs.ks); read = dict(text=text[:64], end=text[-64:], big=big[:64], bigend=big[-64:]); n = 0
    def left(what, secrets, a_key=0):
        nonlocal n; n += 1; mem = MA.ask(11).data; got = set()
        for k, v in secrets.items():
            for t in (v, v[::-1], b''.join(v[i:i + 4][::-1] for i in range(0, len(v), 4))):
                for i in range(0, len(t) - 7, 4):
                    if t[i:i + 8] in mem or SPREAD(t[i:i + 8]) in mem: got.add(k)
        need(got == (set(using) if a_key else set()), f'{what}: left in memory: {sorted(got)}')
    every = opening | using | read; MA.area(m); need(not MA.open(pw.decode()).fails, 'open'); left('open', every, 1)
    for p, want in ((b'a', text), (b'big', big)): need(MA.ask(6, 80000, p).data == want, 'load')
    MA.ask(5, 0, b''); MA.ask(7); left('used', opening | using, 1); MA.ask(8); left('closed', every)
    for what, phrase, stop in (('a wrong passphrase', 'zebra quartz lantern 0418', 0), ('stopped', pw.decode(), 1)): need(MA.ask(3, stop, phrase.encode()).fails, what); left(what, every)
    good = bytes(m.d); at = 512 + h.cert.find(V._SPKI) + 30
    for what, off in (('another certificate', at), ('another master key', 160 + 95), ('another point', 170), ('another HMAC', 4032), ('another number', 40)):
        b = bytearray(good[:BS]); b[off] ^= 1; b[F.H_SUM:] = hashlib.sha256(b[:F.H_SUM]).digest(); m.d[:BS] = m.d[-BS:] = b; MA.area(m); need(MA.open(pw.decode()).fails, what); left(what, every); m.d[:] = good
    m.d[BS:3 * BS] = bytes(2 * BS); MA.area(m); need(MA.open(pw.decode()).fails, 'no superblock'); left('no superblock', every)
    return f'{n} times no secret left in memory that is not needed'

def many(kind):                                         # more files than the table of fs_check holds
    f = Forge(); f.m = Mem(11000, bytes(11000 * BS)); f.m, f.fs = new(11000); f.good = bytes(f.m.d); LIMIT = 131072
    for count, fits in ((LIMIT, True), (LIMIT + 1, False)):
        f.begin(); e = [(F.k_inode(1), F.INODE.pack(0, 1, 1, 2, 0))] + [(F.k_inode(i), F.INODE.pack(0, 1, 1, 1, 0)) for i in range(2, count + 1)] + [(F.k_name(1, b'%06d' % i), struct.pack('<Q', i)) for i in range(2, count + 1)]
        l, level = e, 0
        while level == 0 or len(l) > 1:
            up, cur, size = [], [], 8
            for k, v in l + [(None, None)]:
                if k is None or size + 6 + len(k) + len(v) > BS: up.append((cur[0][0], f.node(level, cur, single=True).pack())); cur, size = [], 8
                if k is not None: cur.append((k, v)); size += 6 + len(k) + len(v)
            l = up; level += 1
        f.supers(F.Ptr(*F.PTR.unpack(l[0][1])), nextno=count + 1); MA.area(f.m); r = MA.open(); need(not r.fails and not r.notes, f'{r.err} {r.says}')
        r = MA.ask(7); need(r.fails != fits and r.bad == 0 and (fits or r.err == 'more files than this version can check'), f'{count} files: {r.err} {r.says[:5]}')
        for i in R.sample(range(2, count + 1), 5) + [2, count]: r = MA.ask(4, 0, b'%06d' % i); need(not r.fails and r.no == i, f'file {i}: {r.err}')
    f.begin(); e = f.entries(); p = F.Ptr(*F.PTR.unpack(e[F.k_data(4, 0)][1:])); p.block, p.length = 1000, 9000 * BS; e[F.k_data(4, 0)] = b'\1' + p.pack()
    f.supers(f.tree(e)); MA.area(f.m)             # not asked of the tool, which would take minutes
    need(not MA.open().fails, 'a piece of 36 MB: open'); need(MA.ask(6, 5000, b'b').err == 'a senseless pointer', 'a piece of 36 MB'); r = MA.ask(7); need(r.bad == 2, r.says)
    return f'{LIMIT} files are checked, one more is refused politely'

PARTS = dict(areas=areas, levels=levels, damage=damage, swaps=damage, headers=headers, entries=forged, nodes=forged, faces=faces, residue=residue, many=many)
if part:
    MA = Machine(); s = PARTS[part](part); ok(f'{s}' + (f' ({COUNT["areas"]} compared, {COUNT["refused"]} refused; {COUNT["files"]} loads, {COUNT["lost"]} failed)' if COUNT['areas'] else '')); closed(); sys.exit()
os.environ['FS_EXE'] = build(); print(f'seed {seed}' + (', ARM' if ARM else ''), flush=True)
runs = [subprocess.Popen([sys.executable, '-B', __file__] + ['arm'] * ARM + [str(seed), p]) for p in PARTS]
if any([r.wait() for r in runs]): print(f'FAIL, seed {seed}'); sys.exit(1)
print(f'all passed, seed {seed}')
