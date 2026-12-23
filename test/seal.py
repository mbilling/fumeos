"""Check src/seal.inc against tools/vaultcrypt.py, hashlib, the `cryptography` package and published vectors.
usage: test/seal.py [arm] [speed]      in the test container, from the top folder"""
import hashlib, hmac, os, random, struct, subprocess, sys, tempfile, time
sys.path.insert(0, 'tools')
import vaultcrypt as V
from cryptography.hazmat.primitives import hashes, serialization as ser
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.kdf.hkdf import HKDF
ARM = 'arm' in sys.argv[1:]; H = bytes.fromhex; rnd = os.urandom
exe = tempfile.mkdtemp() + '/seal'
if ARM: subprocess.run(f'python3 tools/arm.py test/seal.asm {exe} --base 0x400000 -i ../src/ && chmod +x {exe}', shell=True, check=True)
else: subprocess.run(f'nasm -f bin -i src/ -o {exe} test/seal.asm && chmod +x {exe}', shell=True, check=True)
p = subprocess.Popen(['qemu-aarch64' if ARM else 'qemu-x86_64', exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
bad = count = 0
def eq(what, a, b):
    global bad, count
    count += 1
    if a != b: bad += 1; print('FAIL', what, *(v[:80].hex() if isinstance(v, bytes) else v for v in (a, b)))
def read(n):
    r = p.stdout.read(n); assert len(r) == n, f'crashed ({p.wait()})'; return r
class R: pass
def call(op, m, fields, data=b'', off=0):           # fields: {offset: bytes}
    h = bytearray(1024); struct.pack_into('<IIII', h, 0, op, len(data), m, off)
    for o, b in fields.items(): assert o + len(b) <= 1024; h[o:o + len(b)] = b
    p.stdin.write(bytes(h) + data); p.stdin.flush()
    a = read(128); r = R(); r.cf, lost, r.polls, r.out, r.data = a[0], a[1], struct.unpack_from('<Q', a, 8)[0], a[16:], read(len(data))
    eq(f'op {op}: registers kept', lost, 0); return r
def dump():
    p.stdin.write(struct.pack('<IIII', 9, 0, 0, 0).ljust(1024, b'\0')); p.stdin.flush(); return read(128)[16], read(32768)
spread = lambda t: t[:4] + bytes(4) + t[4:] + bytes(4)       # as sha256 has its words: each in 8 bytes
def clean(what, *secrets):                          # no 8 bytes of any of them left in the storage or on the stack
    d = dump()[1]
    for i, s in enumerate(secrets):
        for t in (s, s[::-1], b''.join(s[j:j + 4][::-1] for j in range(0, len(s), 4))):
            eq(f'{what}: secret {i} wiped', any(t[j:j + 8] in d or spread(t[j:j + 8]) in d for j in range(0, len(t) - 7, 4)), False)
def seal(k, n, d, a=b'', off=0):
    r = call(1, len(a), {16: k, 48: n, 96: a}, d, off); eq('xseal CF', r.cf, 0); return r.data, r.out[:16]
def unseal(k, n, d, t, a=b'', off=0): return call(2, len(a), {16: k, 48: n, 72: t, 96: a}, d, off)
def hkdf(s, salt, info): return call(3, len(info), {16: salt, 96: info}, s)
def pbkdf2(pw, salt, it, stop=0): return call(4, it, {16: salt, 32: struct.pack('<I', stop)}, pw)
def ecdh(d, pub): return call(5, 0, {16: d, 48: pub})
def pub(d): return call(6, 0, {16: d})
def poly(r, s, d, a=b''): return call(7, len(a), {16: r + s, 96: a}, d).out[:16]
def flip(b, i): return b[:i >> 3] + bytes([b[i >> 3] ^ 1 << (i & 7)]) + b[(i >> 3) + 1:]
be = lambda v: v.to_bytes(32, 'big'); le = lambda v, n=16: v.to_bytes(n, 'little')

def aead():
    # HChaCha20: draft-irtf-cfrg-xchacha 2.2.1
    k = bytes(range(32)); n = H('000000090000004a0000000031415927')
    eq('hchacha vector', call(8, 0, {16: k, 48: n}).out[:32], H('82413b4227b27bfed30e42508a877d73a0f9e4d58a74a853c12ec41326d3ecdc'))
    for _ in range(20): k, n = rnd(32), rnd(24); eq('hchacha', call(8, 0, {16: k, 48: n}).out[:32], V.hchacha(k, n[:16]))
    # draft A.3.1
    k, n, a = bytes(range(0x80, 0xa0)), bytes(range(0x40, 0x58)), H('50515253c0c1c2c3c4c5c6c7')
    text = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
    ct = H('bd6d179d3e83d43b9576579493c0e939572a1700252bfaccbed2902c21396cbb731c7f1b0b4aa6440bf3a82f4eda7e39ae64c6708c54c216cb96b72e1213b452'
           '2f8c9ba40db5d945b11b69b982c1bb9e3f3fac2bc369488f76b2383565d3fff921f9664c97637da9768812f615c68b13b52e')
    tag = H('c0875924c1c7987947deafd8780acf49')
    eq('A.3.1 seal', seal(k, n, text, a), (ct, tag)); r = unseal(k, n, ct, tag, a); eq('A.3.1 unseal', (r.cf, r.data), (0, text))
    lengths = [0, 1, 15, 16, 17, 63, 64, 65, 127, 128, 129, 4095, 4096, 65535, 65536]
    cases = [(n, random.randrange(65)) for n in lengths * 2] + [(random.choice((0, 5, 64, 100)), a) for a in range(65)] + [(random.randrange(5000), random.randrange(65)) for _ in range(60)]
    for size, an in cases:
        k, n, a, d = rnd(32), rnd(24), rnd(an), random.choice((rnd(size), bytes(size), b'\xff' * size)); off = random.randrange(64)
        want = V.seal(k, n, d, a); o = ChaCha20Poly1305(V.hchacha(k, n[:16])).encrypt(bytes(4) + n[16:], d, a)
        eq('the two references', want, (o[:-16], o[-16:]))
        eq(f'seal {size} {an}', seal(k, n, d, a, off), want); ct, tag = want
        r = unseal(k, n, ct, tag, a, off); eq(f'unseal {size} {an}', (r.cf, r.data), (0, d))
        def no(what, k=k, n=n, ct=ct, tag=tag, a=a): r = unseal(k, n, ct, tag, a, off); eq(f'refused: {what} {size} {an}', (r.cf, r.data), (1, ct))
        no('tag', tag=flip(tag, random.randrange(128))); no('key', k=flip(k, random.randrange(256))); no('nonce', n=flip(n, random.randrange(192)))
        if size: no('data', ct=flip(ct, random.randrange(8 * size))); no('last byte', ct=flip(ct, 8 * size - 1)); no('shorter', ct=ct[:-1])
        if an: no('associated data', a=flip(a, random.randrange(8 * an))); no('shorter associated data', a=a[:-1])
        if an < 64: no('longer associated data', a=a + b'\0')
    k, n, a, d = rnd(32), rnd(24), rnd(20), rnd(40); ct, tag = V.seal(k, n, d, a)
    for i in range(128): r = unseal(k, n, ct, flip(tag, i), a); eq(f'tag bit {i}', (r.cf, r.data), (1, ct))
    for i in range(192): r = unseal(k, flip(n, i), ct, tag, a); eq(f'nonce bit {i}', (r.cf, r.data), (1, ct))
    for i in range(256): r = unseal(flip(k, i), n, ct, tag, a); eq(f'key bit {i}', (r.cf, r.data), (1, ct))
    for i in range(320): r = unseal(k, n, flip(ct, i), tag, a); eq(f'data bit {i}', (r.cf, r.data), (1, flip(ct, i)))
    for i in range(160): r = unseal(k, n, ct, tag, flip(a, i)); eq(f'associated data bit {i}', (r.cf, r.data), (1, ct))
    sub = V.hchacha(k, n[:16]); otk = V.keystream(sub, bytes(4) + n[16:], 0, 128)
    call(2, 20, {16: k, 48: n, 72: tag, 96: a}, ct); clean('unseal', k, sub, otk[:64], otk[64:])
    unseal(k, n, ct, flip(tag, 3), a); clean('unseal refused', k, sub, otk[:64], otk[64:], tag)
    seal(k, n, d, a); clean('seal', k, sub, otk[:64], otk[64:])
    d = rnd(65537); t = rnd(16)
    for op in (1, 2):
        r = call(op, 0, {16: k, 48: n, 72: t}, d); eq('65537 bytes refused', (r.cf, r.data), (1, d))
        r = call(op, 65, {16: k, 48: n, 72: t}, d[:50]); eq('65 bytes of associated data refused', (r.cf, r.data), (1, d[:50]))

def poly1305():                                     # as one long message the reference understands
    mask = 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF
    def check(what, r, s, d, a=b''):
        msg = V._pad(a) + V._pad(d) + le(len(a), 8) + le(len(d), 8); r = le(r & mask)
        eq('poly1305 ' + what, poly(r, le(s), d, a), V.poly1305(r + le(s), msg))
    ones = 2**128 - 1; P = 2**130 - 5
    for r in (0, 1, 2, 4, mask, 1 << 127, mask & ones << 64, mask & 2**64 - 1, 0x0FFFFFFC << 96, 0x0FFFFFFC << 64):
        for s in (0, 1, ones, 1 << 127, 2**64 - 1):
            for n in (0, 1, 2, 3, 4, 5, 64): check(f'all ones r={r:x} s={s:x} {n}', r, s, b'\xff' * 16 * n)
            for last in (0, 1, 2, 3, 4, 5, 6, ones - 5, ones - 1): check('near the edges', r, s, b'\xff' * 32 + le(last))
    # with r = 1 the sum is that of the blocks: make it end at every place around p, 2p and 2^130
    for goal in [P * m + x for m in (1, 2) for x in range(-8, 9)] + [2**128 * m + x for m in (1, 2, 3, 4, 5) for x in range(-8, 9)]:
        for s in (0, 5, ones):
            for blocks in (2, 3, 4, 5, 6, 7, 8):
                rest = goal - (blocks + 1) * 2**128 - 16 * blocks * 2**64    # each block brings 2^128; the last is the lengths
                if 0 <= rest <= blocks * ones:
                    ds = []
                    for i in range(blocks): v = min(rest, ones); ds.append(le(v)); rest -= v
                    d = b''.join(ds); msg = d + le(0, 8) + le(len(d), 8)
                    eq('the sum aimed at', sum(int.from_bytes(msg[i:i + 16], 'little') + 2**128 for i in range(0, len(msg), 16)), goal); check(f'sum {goal:x}', 1, s, d)
    for _ in range(400):
        w = lambda n: b''.join(random.choice((b'\0' * 8, b'\xff' * 8, rnd(8), b'\xfb' + b'\xff' * 7, b'\1' + bytes(7))) for _ in range(n))
        n = random.randrange(0, 200); check('random', int.from_bytes(w(2), 'little'), int.from_bytes(w(2), 'little'), w(25)[:n], w(8)[:random.randrange(65)])

def kdf():
    # RFC 5869 A.1 and A.3 have salts of 13 and 0 bytes: the same as filled up with zeros. First 32 bytes of theirs.
    r = hkdf(b'\x0b' * 22, H('000102030405060708090a0b0c').ljust(16, b'\0'), H('f0f1f2f3f4f5f6f7f8f9'))
    eq('RFC 5869 A.1', (r.cf, r.out[:32]), (0, H('3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf')))
    r = hkdf(b'\x0b' * 22, bytes(16), b''); eq('RFC 5869 A.3', (r.cf, r.out[:32]), (0, H('8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d')))
    for sn, n in [(s, random.randrange(161)) for s in range(65)] + [(32, i) for i in range(161)]:
        s, salt, info = rnd(sn), rnd(16), rnd(n); r = hkdf(s, salt, info); want = V.hkdf(s, salt, info)
        if sn: eq('the two references', want, HKDF(hashes.SHA256(), 32, salt, info).derive(s))
        eq(f'hkdf {sn} {n}', (r.cf, r.out[:32], r.data), (0, want, s))
    prk = hmac.digest(salt, s, 'sha256'); inner = [hashlib.sha256(bytes(b ^ 0x36 for b in k.ljust(64, b'\0')) + t).digest() for k, t in ((salt, s), (prk, info + b'\1'))]
    eq('hkdf by hand', hmac.digest(prk, info + b'\1', 'sha256'), want); clean('hkdf', s, prk, want, *inner, *(bytes(b ^ x for b in v) for v in (prk, salt) for x in (0x36, 0x5c)))
    eq('hkdf secret too long', hkdf(rnd(65), salt, b'').cf, 1); eq('hkdf info too long', hkdf(rnd(32), salt, rnd(161)).cf, 1)
    # PBKDF2: RFC 7914 has no salt of 16 bytes, so OpenSSL (hashlib) is the judge
    for it in (1, 2, 3, 10, 1023, 1024, 1025, 2048, 2049, 5000):
        for n in (0, 1, 8, 55, 63, 64, 65, 128, 255, 256) if it < 1023 else (0, 64, 65, 256):
            pw, salt = rnd(n), rnd(16); r = pbkdf2(pw, salt, it)
            eq(f'pbkdf2 {it} {n}', (r.cf, r.out[:32], r.polls, r.data), (0, hashlib.pbkdf2_hmac('sha256', pw, salt, it), (it - 1) // 1024, pw))
    pw, salt = b'correct horse battery staple', rnd(16); key = hashlib.pbkdf2_hmac('sha256', pw, salt, 2000)
    pbkdf2(pw, salt, 2000)
    states = [pw, bytes(b ^ 0x36 for b in pw), bytes(b ^ 0x5c for b in pw)]
    def last_u(it):
        u = hmac.digest(pw, salt + b'\0\0\0\1', 'sha256')
        for _ in range(it - 1): u = hmac.digest(pw, u, 'sha256')
        return u
    clean('pbkdf2', key, last_u(2000), *states)
    for stop in (1, 2, 3):
        r = pbkdf2(pw, salt, 5000, stop); eq(f'stopped at poll {stop}', (r.cf, r.polls, r.out[:32]), (1, stop, bytes(32)))
        clean('pbkdf2 stopped', hashlib.pbkdf2_hmac('sha256', pw, salt, 1024 * stop), last_u(1024 * stop), *states)
    r = pbkdf2(pw, salt, 1024, 1); eq('no poll after the last iteration', (r.cf, r.polls), (0, 0))
    eq('0 iterations', pbkdf2(pw, salt, 0).cf, 1); eq('phrase too long', pbkdf2(rnd(257), salt, 1).cf, 1)

def curve():
    enc = lambda pt: b'\4' + be(pt[0]) + be(pt[1])
    # RFC 5903 8.1
    i, r = H('C88F01F510D9AC3F70A292DAA2316DE544E9AAB8AFE84049C62A9C57862D1433'), H('C6EF9C5D78AE012A011164ACB397CE2088685D8F06BF9BE0B283AB46476BEE53')
    gi = H('04DAD0B65394221CF9B051E1FECA5787D098DFE637FC90B9EF945D0C37725811805271A0461CDB8252D61F1C456FA3E59AB1F45B33ACCF5F58389E0577B8990BB3')
    gr = H('04D12DFB5289C8D4F81208B70270398C342296970A0BCCB74C736FC7554494BF6356FBF3CA366CC23E8157854C13C58D6AAC23F046ADA30F8353E74F33039872AB')
    z = H('D6840F6B42F6EDAFD13116E0E12565202FEF8E9ECE7DCE03812464D04B9442DE')
    eq('RFC 5903 public', (pub(i).out[:65], pub(r).out[:65]), (gi, gr)); eq('RFC 5903 secret', (ecdh(i, gr).out[:32], ecdh(r, gi).out[:32]), (z, z))
    G = enc(V.G); N, P = V.N, V.P
    def one(d, q):
        a = pub(be(d)); eq(f'public {d:x}', (a.cf, a.out[:65]), (0, V.public(d))); a = ecdh(be(d), q); eq(f'ecdh {d:x}', (a.cf, a.out[:32]), (0, V.ecdh(d, q)))
    def rq(): return V.public(V.new_private())
    for d in (1, 2, 3, 4, 5, 7, 8, N - 1, N - 2, N - 3, N // 2, N // 2 + 1, 1 << 255, (1 << 255) - 1, 1 << 64, 1 << 128, (1 << 128) - 1, 1 << 192, N - 2**32): one(d, G); one(d, rq())
    for _ in range(25): one(V.new_private(), rq())
    for _ in range(25):                             # and with OpenSSL
        k, o = ec.generate_private_key(ec.SECP256R1()), ec.generate_private_key(ec.SECP256R1()).public_key()
        x962 = lambda q: q.public_bytes(ser.Encoding.X962, ser.PublicFormat.UncompressedPoint); d = be(k.private_numbers().private_value)
        eq('OpenSSL public', pub(d).out[:65], x962(k.public_key())); eq('OpenSSL ecdh', ecdh(d, x962(o)).out[:32], k.exchange(ec.ECDH(), o))
    for d in (0, N, N + 1, N + 2, P, 2**256 - 1):
        a = pub(be(d)); eq(f'scalar refused {d:x}', (a.cf, a.out[:65]), (1, bytes(65))); a = ecdh(be(d), G); eq(f'scalar refused, ecdh {d:x}', (a.cf, a.out[:32]), (1, bytes(32)))
    q = rq(); x, y = V.point(q); d = be(5)
    def no(what, b): a = ecdh(d, b); eq('point refused: ' + what, (a.cf, a.out[:32]), (1, bytes(32)))
    for f in (0, 1, 2, 3, 5, 6, 7, 0x84, 255): no(f'format {f}', bytes([f]) + q[1:])
    for _ in range(40): no('one bit wrong', q[:1] + flip(q[1:], random.randrange(512)))
    no('0 0', enc((0, 0))); no('x = p', enc((P, y))); no('y = p', enc((x, P))); no('all ones', b'\4' + b'\xff' * 64); no('x y exchanged', enc((y, x)))
    no('y of the twist', enc((x, y ^ 1)))
    found = 0; v = 0                                # points with a small x or y: the same number plus p is not the same point
    while found < 8:
        c = (v**3 - 3 * v + V.B) % P; s = pow(c, (P + 1) // 4, P)
        if s * s % P == c:
            found += 1; eq(f'small x {v}', ecdh(d, enc((v, s))).out[:32], V.ecdh(5, enc((v, s)))); eq(f'small x {v}, -y', ecdh(d, enc((v, P - s))).out[:32], V.ecdh(5, enc((v, P - s))))
            no(f'x + p, x = {v}', enc((v + P, s)))
            if s + P < 2**256: no('y + p', enc((v, s + P)))
        v += 1
    k = V.new_private(); one(k, q); pt = V.mul(k, (x, y)); clean('ecdh', be(k), be(pt[0]), be(pt[1]))
    pub(be(k)); clean('public', be(k)); ecdh(be(k), enc((x, y ^ 1))); clean('ecdh refused', be(k))

def same_way():
    """The code goes the same way whatever the secrets are: the blocks qemu runs, in order. (Not which memory it touches.)"""
    def way(op, m, fields, data=b''):
        h = bytearray(1024); struct.pack_into('<IIII', h, 0, op, len(data), m, 0)
        for o, b in fields.items(): h[o:o + len(b)] = b
        q = subprocess.Popen(['qemu-aarch64' if ARM else 'qemu-x86_64', '-d', 'exec,nochain', '-D', '/dev/stderr', exe], stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        q.stdin.write(bytes(h) + data); q.stdin.close(); s = hashlib.sha256(); n = 0
        for l in q.stderr:
            if l.startswith(b'Trace'): s.update(l.split(b'[')[1].split(b'/')[1]); n += 1
        q.wait(); return s.digest(), n
    def same(what, runs): runs = [way(*r) for r in runs]; eq(f'{what}: blocks run', runs[0][1] > 50, True); eq(f'{what}: the same way for all secrets', len(set(runs)), 1)
    ones, k, d, q = b'\xff' * 32, rnd(32), rnd(300), V.public(12345); ds = [be(v) for v in (1, V.N - 1, V.new_private())]
    same('p256_pub', [(6, 0, {16: v}) for v in ds]); same('p256_ecdh', [(5, 0, {16: v, 48: q}) for v in ds])
    same('xseal', [(1, 20, {16: a}, t) for a, t in ((bytes(32), d), (ones, bytes(300)), (k, b'\xff' * 300))])
    ct, tag = V.seal(k, bytes(24), d, bytes(20))    # wrong tags: all of it, only the first half, only the second, one bit
    same('xunseal, refused', [(2, 20, {16: k, 72: t}, ct) for t in (rnd(16), flip(tag, 3), rnd(8) + tag[8:], tag[:8] + rnd(8), flip(tag, 127))])
    same('poly1305', [(7, 0, {16: a}, t) for a, t in ((bytes(32), d), (le(0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF) + ones[:16], b'\xff' * 300), (b'\1' + bytes(31), b'\xff' * 300))])
    same('hkdf32', [(3, 40, {}, a) for a in (bytes(32), ones, k)]); same('pbkdf2', [(4, 50, {}, a) for a in (bytes(20), ones[:20], k[:20])])
    eq('a different length does show', way(4, 50, {}, bytes(70)) != way(4, 50, {}, bytes(20)), True)

def speed():
    def t(f, n):
        a = time.perf_counter()
        for _ in range(n): f()
        return (time.perf_counter() - a) / n
    pw, salt, k, n = rnd(20), rnd(16), rnd(32), rnd(24); d = rnd(65536); ct, tag = V.seal(k, n, d)
    pbkdf2(pw, salt, 5000); unseal(k, n, ct, tag)   # let qemu translate it first
    print(f'     pbkdf2: {t(lambda: pbkdf2(pw, salt, 100000), 2) / 1e5 * 1e6:.2f} us an iteration')
    print(f'     64 KB unseal: {(t(lambda: unseal(k, n, ct, tag), 100) - t(lambda: call(2, 65, {}, ct), 100)) * 1e3:.2f} ms')
    e = be(V.new_private()); q = V.public(7); print(f'     ecdh: {t(lambda: ecdh(e, q), 10) * 1e3:.1f} ms')

seed = random.randrange(1 << 32); random.seed(seed)
eq('SL_SEC', dump()[0], 1)
if 'speed' in sys.argv[1:]: speed()
else:
    for part in (aead, poly1305, kdf, curve, same_way):
        a = time.time(); b = bad; part(); print(f'     {part.__name__}: {"ok" if bad == b else "FAILED"}, {time.time() - a:.1f} s', flush=True)
if bad: print('seed', seed)
print('FAILED' if bad else f'ok   seal: {count} checks' + (' (ARM)' if ARM else '')); sys.exit(bad > 0)
