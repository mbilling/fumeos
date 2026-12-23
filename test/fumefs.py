#!/usr/bin/env python3
"""The reference tool for fumefs (tools/fumefs.py): published vectors, OpenSSL, and everything docs/fumefs.md asks of the format.
usage: test/fumefs.py [seed [part]]"""
import hashlib, os, random, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import fumefs as F, vaultcrypt as V
seed = int(sys.argv[1]) if len(sys.argv) > 1 else int(time.time()); R = random.Random(seed); T = tempfile.mkdtemp(); t0 = time.time()
def ok(s): print(f'ok   {s}  [{time.time() - t0:.0f}s]', flush=True)
def need(c, why):
    if not c: print(f'FAIL {why} (seed {seed})'); sys.exit(1)
def fails(kind, f, *a, **k):
    try: f(*a, **k)
    except kind: return True
    return False
X = bytes.fromhex

def crypto():
    # ---- cryptography ----
    sun = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
    ct, tag = V.seal(bytes(range(0x80, 0xA0)), bytes(range(0x40, 0x58)), sun, X('50515253c0c1c2c3c4c5c6c7'))       # draft-irtf-cfrg-xchacha, A.3.1
    need(ct[:16] == X('bd6d179d3e83d43b9576579493c0e939') and tag == X('c0875924c1c7987947deafd8780acf49'), 'XChaCha20-Poly1305')
    need(V.hchacha(bytes(range(32)), X('000000090000004a0000000031415927')) == X('82413b4227b27bfed30e42508a877d73a0f9e4d58a74a853c12ec41326d3ecdc'), 'HChaCha20')
    need(V.poly1305(X('85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b'), b'Cryptographic Forum Research Group') == X('a8061dc1305136c6c22b8baf0c0127a9'), 'Poly1305')  # RFC 8439
    need(V.hkdf(b'\x0b' * 22, bytes(range(13)), bytes(range(0xF0, 0xFA)), 42) == X('3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865'), 'HKDF')   # RFC 5869
    d = int('c88f01f510d9ac3f70a292daa2316de544e9aab8afe84049c62a9c57862d1433', 16)                                # RFC 5903, 8.1
    peer = X('04d12dfb5289c8d4f81208b70270398c342296970a0bccb74c736fc7554494bf6356fbf3ca366cc23e8157854c13c58d6aac23f046ada30f8353e74f33039872ab')
    need(V.ecdh(d, peer) == X('d6840f6b42f6edafd13116e0e12565202fef8e9ece7dce03812464d04b9442de'), 'ECDH')
    from cryptography import x509
    from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
    from cryptography.hazmat.primitives.asymmetric import ec
    for n in [0, 1, 15, 16, 17, 63, 64, 65, 1024, 4096, 65536] + [R.randrange(9000) for _ in range(40)]:
        k, nonce, aad, text = os.urandom(32), os.urandom(24), os.urandom(R.randrange(50)), os.urandom(n)
        a, b = V.seal(k, nonce, text, aad); need(ChaCha20Poly1305(V.hchacha(k, nonce[:16])).encrypt(bytes(4) + nonce[16:], text, aad) == a + b, f'as OpenSSL, {n} bytes')
        need(V.unseal(k, nonce, a, b, aad) == text and fails(V.Bad, V.unseal, k, nonce, a, bytes([b[0] ^ 1]) + b[1:], aad), 'unseal')
    for _ in range(20):
        e = ec.generate_private_key(ec.SECP256R1()); n = e.public_key().public_numbers(); p = b'\4' + n.x.to_bytes(32, 'big') + n.y.to_bytes(32, 'big')
        d = V.new_private(); q = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), V.public(d)); need(V.ecdh(d, p) == e.exchange(ec.ECDH(), q), 'ECDH as OpenSSL')
    need(fails(V.Bad, V.point, b'\4' + bytes(64)), 'a point off the curve')
    for now in (None, 1835308800, 2600000000):        # 2028-02-28, 2052
        d = V.new_private(); c = V.certificate(d, 'fumefs vault', now=now); x = x509.load_der_x509_certificate(c); x.verify_directly_issued_by(x)
        n = x.public_key().public_numbers(); need(V.certificate_key(c) == V.public(d) and V.public(d)[1:33] == n.x.to_bytes(32, 'big'), 'certificate')
    open(f'{T}/c.der', 'wb').write(c); out = subprocess.run(f'openssl x509 -inform der -in {T}/c.der -noout -text', shell=True, capture_output=True, text=True)
    need(out.returncode == 0 and 'prime256v1' in out.stdout, out.stderr)
    ok('cryptography: published vectors, and the same as OpenSSL')

# ---- areas in memory ----
class Mem:
    """An area that keeps every write, to replay them up to any moment."""
    def __init__(self, blocks, data=None): self.blocks = blocks; self.d = bytearray(data if data is not None else os.urandom(blocks * F.BS)); self.log = []
    read = lambda s, b, n=1: bytes(s.d[b * F.BS:(b + n) * F.BS]) if 0 <= b and b + n <= s.blocks else (_ for _ in ()).throw(V.Bad('outside'))
    def write(self, b, data):
        need(len(data) % F.BS == 0 and 0 <= b and b * F.BS + len(data) <= len(self.d), 'a write outside the area')
        self.d[b * F.BS:b * F.BS + len(data)] = data; self.log.append((b, bytes(data)))
    def flush(self): self.log.append(None)
PASS = 'correct horse'
def new(blocks):
    m = Mem(blocks); code = F.create(m, PASS, 10); return m, F.open_fs(m, PASS), code
def tree(fs):                                      # everything in it: path -> contents, None for a folder
    out = {}
    def go(p):
        for name, st in fs.list(p):
            q = p + b'/' + name
            if st['kind'] == F.FOLDER: out[q] = None; go(q)
            else: out[q] = fs.load(q)
    go(b''); return out
def again(m):                                      # opened afresh; the master key as before, as finding it takes time
    h = F.read_header(m); return F.Fs(m, MASTER[h.id], h)
MASTER = {}

def secrets():
    m, fs, code = new(600); MASTER[fs.id] = fs.master
    need(fails(F.No, F.open_fs, m, 'wrong horse'), 'a wrong passphrase'); need(F.open_fs(m, code=code.lower()).master == fs.master, 'recovery code')
    fs.save('a', b'x'); F.passwd(fs, 'battery staple', PASS); need(fails(F.No, F.open_fs, m, PASS), 'the old passphrase still opens it')
    f = F.open_fs(m, 'battery staple'); need(f.load('a') == b'x', 'after passwd'); f = F.open_fs(m, code=code); F.passwd(f, 'third one')
    need(F.open_fs(m, 'third one').load('a') == b'x' and F.open_fs(m, code=code).load('a') == b'x', 'after passwd --recovery')
    raw = bytearray(m.d)                               # a changed header, its sum put right: noticed
    for at in (0, m.blocks - 1):
        b = bytearray(raw[at * F.BS:(at + 1) * F.BS]); b[F.H_OWNER + 5] ^= 1; b[F.H_SUM:] = hashlib.sha256(b[:F.H_SUM]).digest(); raw[at * F.BS:(at + 1) * F.BS] = b
    need(fails(V.Bad, F.open_fs, Mem(m.blocks, raw), 'third one'), 'a changed header passes')
    ok('passphrase, recovery code, changing them; a changed header is refused')

    m, fs, code = new(700); secret = b'the secret in the vault ' * 300
    fs.mkdir('hiddenfolder'); fs.save('hiddenfolder/hiddenname', secret); fs.save('small', b'the secret in the vault')
    need(not any(x in m.d for x in (b'the secret', b'hidden', b'small', PASS.encode(), fs.master)), 'something shows without the key')
    ok('names and contents do not show without the key')

# ---- random operations, compared with a dictionary ----
def size(): return R.choice([0, 1, 1023, 1024, 1025, 4096, 65535, 65536, 65537, R.randrange(3000), R.randrange(200000)])
def step(fs, model):                               # one operation -> what it was
    folders = [b''] + [p for p, v in model.items() if v is None]; files = [p for p, v in model.items() if v is not None]
    r = R.random()
    if r < .62 or not files:
        p = R.choice(files) if files and R.random() < .3 else R.choice(folders) + b'/' + R.choice([b'%d' % R.randrange(400), 'æøå'.encode() * R.randrange(1, 42), b'n' * R.randrange(1, 256)])
        if p in model and model[p] is None: return 'nothing'
        v = os.urandom(size()); fs.save(p, v); model[p] = v; return f'save {len(v)}'
    if r < .70:
        p = R.choice(folders) + b'/d%d' % R.randrange(100)
        if p in model or p.count(b'/') > 5: return 'nothing'
        fs.mkdir(p); model[p] = None; return 'mkdir'
    p = R.choice(list(model))
    if any(q.startswith(p + b'/') for q in model): need(fails(F.No, fs.delete, p), 'a full folder was deleted'); return 'nothing'
    fs.delete(p); del model[p]; return 'delete'
def operations():
    m, fs, code = new(12000); MASTER[fs.id] = fs.master; model = {}; deepest = 0
    for i in range(170):                               # many small ones first, for a tree of several levels
        p = b'/many%d' % i + b'x' * R.randrange(180, 240); fs.save(p, v := os.urandom(R.randrange(800, 1025))); model[p] = v
    for i in range(420):
        try: step(fs, model)
        except F.Full: pass
        if i % 60 == 59: fs = again(m); need(tree(fs) == model, f'other contents after {i} operations'); need(not (b := fs.check()), b)
        deepest = max(deepest, fs.node(fs.tree).level)
    need(deepest >= 2, 'the tree stayed flat'); need(not fs.notes, fs.notes)
    for p in sorted(model, key=lambda p: -p.count(b'/')): fs.delete(p)
    fs.change(lambda: None); need(tree(again(m)) == {} and not fs.check() and len(fs.now) == 2, f'not empty after deleting all: {len(fs.now)} blocks')
    ok('420 random operations: always as in a dictionary, a tree of three levels, nothing left over')

def cuts_():
    # ---- power cuts ----
    m, fs, code = new(1500); MASTER[fs.id] = fs.master; model = {}
    for _ in range(25): step(fs, model)
    cuts = 0
    for _ in range(12):
        base, before = bytes(m.d), dict(model); m.log = []; step(fs, model); log = m.log
        if not log: continue
        for cut in range(len(log) + 1):
            safe = max((i for i in range(cut) if log[i] is None), default=0)
            for way in range(3):                       # all before the cut there; some of what was not flushed lost; the last one half written
                d = bytearray(base)
                for i, w in enumerate(log[:cut]):
                    if w is None or i > safe and way and R.random() < .5: continue
                    b, data = w
                    if way == 2 and i > safe and R.random() < .5: data = data[:R.randrange(0, len(data) + 1, 512)]
                    d[b * F.BS:b * F.BS + len(data)] = data
                try: g = again(Mem(m.blocks, d)); got = tree(g); wrong = g.check()
                except V.Bad as e: need(False, f'nothing readable after a cut at {cut} of {len(log)}: {e}')
                need(not wrong, wrong); need(got == before or got == model, f'neither before nor after, cut at {cut} of {len(log)}')
                if cut == len(log): need(got == model, 'a finished save is gone')
                if not cuts % 7:                       # and it can go on from there
                    g.save('/after', b'it goes on'); g = again(g.area); need(tree(g) == {**got, b'/after': b'it goes on'} and not g.check(), 'going on after a cut')
                cuts += 1
    ok(f'{cuts} power cuts, with writes lost or halved: always the state before or after')

def damage():
    # ---- damage, and blocks moved about ----
    m, fs, code = new(500); MASTER[fs.id] = fs.master; model = {}; old = []
    for i in range(14):
        old.append(bytes(m.d))
        p = b'/f%d' % (i % 9); v = os.urandom(R.choice([10, 900, 5000, 70000])); fs.save(p, v); model[p] = v
    good = bytes(m.d); before = tree(again(Mem(m.blocks, good)))
    def look(d, what):                                 # each file as it was, or reported; never something else
        lost = 0
        try: g = again(Mem(m.blocks, d))
        except V.Bad: return -1
        for p, v in model.items():
            try: got = g.load(p)
            except (V.Bad, F.No): lost += 1; continue
            if got != v: need(g.notes, f'{what}: {p} is wrong, and nothing said so')
        return lost
    usedup = sorted(fs.now); hit = lostn = 0
    for b in [0, 1, 2, m.blocks - 1] + usedup:
        d = bytearray(good); i = b * F.BS + R.randrange(F.BS); d[i] ^= 1 << R.randrange(8); n = look(d, f'block {b} damaged')
        need(n != -1, f'one damaged block, {b}, and nothing can be read'); hit += 1; lostn += n > 0
        if b in usedup: need(again(Mem(m.blocks, d)).check(), f'check does not see block {b}')
    ok(f'one bit changed in each of {hit} blocks: served from the other copy or reported ({lostn} times a file)')
    nodes = set()                                      # a damaged tree node costs nothing
    def walk(p):
        nodes.update((p.block, p.copy)); n = F.Node.unpack(fs.fetch(p))
        if n.level: [walk(v) for v in n.vals]
    walk(fs.root)
    for b in nodes:
        d = bytearray(good); d[b * F.BS:(b + 1) * F.BS] = bytes(F.BS); g = again(Mem(m.blocks, d)); need(tree(g) == model and g.check(), 'the other copy of a node')
    for _ in range(150):
        d = bytearray(good); a, b = R.sample(usedup + [1, 2], 2); x, y = slice(a * F.BS, (a + 1) * F.BS), slice(b * F.BS, (b + 1) * F.BS); d[x], d[y] = good[y], good[x]
        look(d, f'blocks {a} and {b} swapped')
        d = bytearray(good); o = R.choice(old); b = R.choice(usedup); x = slice(b * F.BS, (b + 1) * F.BS); d[x] = o[x]; look(d, f'an old block {b}')
    other, fs2, _ = new(500); d = bytearray(good); d[F.BS:3 * F.BS] = other.d[F.BS:3 * F.BS]; need(look(d, '') == -1, 'superblocks of another area pass')
    d = bytearray(good); d[F.BS:2 * F.BS], d[2 * F.BS:3 * F.BS] = good[2 * F.BS:3 * F.BS], good[F.BS:2 * F.BS]; need(look(d, '') == -1, 'swapped superblocks pass')
    ok('swapped blocks, old blocks put back, superblocks of another area: never wrong contents')

def full_():
    # ---- full ----
    for blocks in range(256, 330, 18):
        m, fs, code = new(blocks); MASTER[fs.id] = fs.master; model = {}; full = 0
        for i in range(400):
            p = b'/%d' % R.randrange(60); v = os.urandom(size() if full < 3 else R.randrange(3000))
            try: fs.save(p, v); model[p] = v
            except F.Full: full += 1
            if full > 12: break
        for _ in range(2):                         # to the last block: nothing waits to be let go of, and even the smallest file finds no room
            fs.change(lambda: None); fs.change(lambda: None); n = 0
            while n < 4:
                p = b'/s%d' % len(model); v = os.urandom(R.choice([1000, 1100]))
                try: fs.save(p, v); model[p] = v
                except F.Full: n += 1
            while True:                            # an empty file takes less than deleting one with something in it
                try: fs.save(p := b'/s%d' % len(model), b''); model[p] = b''
                except F.Full: break
        need(full, 'never full'); g = again(m); need(tree(g) == model and not g.check(), 'a save that failed changed something')
        for p in sorted(model, key=lambda p: -len(model[p])): g.delete(p); del model[p]
        need(tree(again(m)) == {}, 'deleting when full'); g.save('/x', bytes(100000)); need(g.load('/x') == bytes(100000), 'room again')
    ok('full areas: a failed save changes nothing, deleting always works, and the room comes back')

def commands():
    # ---- the command line ----
    env = dict(os.environ, FUMEFS_PASSPHRASE=PASS); A = f'{T}/area'; tool = os.path.join(os.path.dirname(os.path.abspath(F.__file__)), 'fumefs.py')
    def run(*a, code=0, **e):
        r = subprocess.run([sys.executable, '-B', tool, *a], capture_output=True, env={**env, **e}); need(r.returncode == code, f'{a}: {r.returncode} {r.stdout[-500:]} {r.stderr[-500:]}'); return r.stdout
    rec = run('create', A, '2M').decode().split('Recovery code: ')[1].split()[0]; run('create', A, '2M', code=1)
    open(f'{T}/in', 'wb').write(blob := os.urandom(300000)); run('mkdir', A, 'docs'); run('put', A, f'{T}/in', 'docs/blob'); run('get', A, 'docs/blob', f'{T}/out')
    need(open(f'{T}/out', 'rb').read() == blob and run('get', A, 'docs/blob') == blob, 'put and get'); run('get', A, 'docs/blob', f'{T}/out', code=1)
    need(b'blob' in run('ls', A, 'docs') and b'docs/' in run('ls', A), 'ls'); run('ls', A, code=1, FUMEFS_PASSPHRASE='something else')
    run('rm', A, 'docs', code=1); run('rm', A, 'docs/blob'); run('rm', A, 'docs'); need(b'all well' in run('check', A), 'check'); need(b'version 1' in run('info', A), 'info')
    run('passwd', A, '--recovery', FUMEFS_CODE=rec, FUMEFS_NEW='a new passphrase'); run('ls', A, code=1); run('ls', A, FUMEFS_PASSPHRASE='a new passphrase')
    run('info', '/dev/null', code=1); need(os.stat(A).st_mode & 0o77 == 0, 'others may read the area')
    ok('the command line')

PARTS = dict(crypto=crypto, secrets=secrets, operations=operations, cuts=cuts_, damage=damage, full=full_, commands=commands)
if len(sys.argv) > 2: PARTS[sys.argv[2]](); sys.exit()
runs = [subprocess.Popen([sys.executable, '-B', __file__, str(seed), p]) for p in PARTS]      # they have nothing to do with each other
if any([r.wait() for r in runs]): print(f'FAIL, seed {seed}'); sys.exit(1)
print(f'all passed, seed {seed}')
