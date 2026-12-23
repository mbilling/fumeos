"""The cryptography of fumefs, in plain Python with nothing to install: XChaCha20-Poly1305, HKDF, P-256, a
self-signed certificate. For the development computer: it does not hide how long it takes. test/fumefs.py
checks it against the published vectors and OpenSSL."""
import array, hashlib, hmac, os, sys, time

class Bad(Exception): 'What was read does not pass its check.'

# ---- ChaCha20: many blocks at once, one 64-bit lane of a long number for each ----
def _lanes(n): return sum(1 << 64 * i for i in range(n))
_ONES = {}
def _rounds(s, m):
    def q(a, b, c, d):
        x, y, z, w = s[a], s[b], s[c], s[d]
        x = (x + y) & m; w ^= x; w = (w << 16 | w >> 16) & m
        z = (z + w) & m; y ^= z; y = (y << 12 | y >> 20) & m
        x = (x + y) & m; w ^= x; w = (w << 8 | w >> 24) & m
        z = (z + w) & m; y ^= z; y = (y << 7 | y >> 25) & m
        s[a], s[b], s[c], s[d] = x, y, z, w
    for _ in range(10):
        q(0, 4, 8, 12); q(1, 5, 9, 13); q(2, 6, 10, 14); q(3, 7, 11, 15)
        q(0, 5, 10, 15); q(1, 6, 11, 12); q(2, 7, 8, 13); q(3, 4, 9, 14)

def _words(b): return [int.from_bytes(b[i:i + 4], 'little') for i in range(0, len(b), 4)]
_SIGMA = _words(b'expand 32-byte k')

def keystream(key, nonce, counter, size):
    n = -(-size // 64)
    if not n: return b''
    if n not in _ONES: _ONES[n] = (_lanes(n), sum(i << 64 * i for i in range(n)))
    one, count = _ONES[n]; m = one * 0xFFFFFFFF
    s = [w * one for w in _SIGMA + _words(key)] + [counter * one + count & m] + [w * one for w in _words(nonce)]
    t = s[:]; _rounds(t, m)
    out = array.array('I', bytes(64 * n))
    for i in range(16):
        out[i::16] = array.array('I', ((s[i] + t[i]) & m).to_bytes(8 * n, 'little'))[0::2]
    if sys.byteorder == 'big': out.byteswap()
    return out.tobytes()[:size]

def hchacha(key, nonce):
    s = _SIGMA + _words(key) + _words(nonce); _rounds(s, 0xFFFFFFFF)
    return b''.join(w.to_bytes(4, 'little') for w in s[:4] + s[12:])

def poly1305(key, data):
    r = int.from_bytes(key[:16], 'little') & 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF; p = (1 << 130) - 5; a = 0
    for i in range(0, len(data), 16):
        a = (a + int.from_bytes(data[i:i + 16] + b'\1', 'little')) * r % p
    return (a + int.from_bytes(key[16:], 'little') & (1 << 128) - 1).to_bytes(16, 'little')

def _xor(a, b): return (int.from_bytes(a, 'little') ^ int.from_bytes(b, 'little')).to_bytes(len(a), 'little')
def _pad(b): return b + bytes(-len(b) % 16)
def _tag(key, aad, ct):
    return poly1305(key, _pad(aad) + _pad(ct) + len(aad).to_bytes(8, 'little') + len(ct).to_bytes(8, 'little'))
def _stream(key, nonce, size):                  # the check's own key, and what hides the text
    s = keystream(hchacha(key, nonce[:16]), bytes(4) + nonce[16:], 0, 64 + size); return s[:32], s[64:]

def seal(key, nonce, text, aad=b''):
    """XChaCha20-Poly1305 -> what goes to the disk, tag"""
    k, s = _stream(key, nonce, len(text)); ct = _xor(text, s)
    return ct, _tag(k, aad, ct)

def unseal(key, nonce, ct, tag, aad=b''):
    k, s = _stream(key, nonce, len(ct))
    if not hmac.compare_digest(tag, _tag(k, aad, ct)): raise Bad('does not pass its check')
    return _xor(ct, s)

def hkdf(secret, salt, info, size=32):
    prk = hmac.new(salt, secret, hashlib.sha256).digest(); out = t = b''; i = 1
    while len(out) < size:
        t = hmac.new(prk, t + info + bytes([i]), hashlib.sha256).digest(); out += t; i += 1
    return out[:size]

# ---- P-256 ----
P = 2**256 - 2**224 + 2**192 + 2**96 - 1
N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
B = 0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B
G = (0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
     0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5)

def _add(a, b):
    if a is None: return b
    if b is None: return a
    if a[0] == b[0]:
        if (a[1] + b[1]) % P == 0: return None
        l = (3 * a[0] * a[0] - 3) * pow(2 * a[1], P - 2, P) % P
    else: l = (b[1] - a[1]) * pow(b[0] - a[0], P - 2, P) % P
    x = (l * l - a[0] - b[0]) % P
    return x, (l * (a[0] - x) - a[1]) % P

def mul(k, pt):
    out = None
    while k:
        if k & 1: out = _add(out, pt)
        pt = _add(pt, pt); k >>= 1
    return out

def new_private(): return 1 + int.from_bytes(os.urandom(40), 'big') % (N - 1)
def public(d): x, y = mul(d, G); return b'\4' + x.to_bytes(32, 'big') + y.to_bytes(32, 'big')
def point(b):
    x, y = int.from_bytes(b[1:33], 'big'), int.from_bytes(b[33:65], 'big')
    if len(b) != 65 or b[0] != 4 or x >= P or y >= P or (y * y - x * x * x + 3 * x - B) % P: raise Bad('not a point on P-256')
    return x, y
def ecdh(d, pub): return mul(d, point(pub))[0].to_bytes(32, 'big')

def sign(d, data):
    z = int.from_bytes(hashlib.sha256(data).digest(), 'big')
    while True:
        k = new_private(); r = mul(k, G)[0] % N; s = pow(k, N - 2, N) * (z + r * d) % N
        if r and s: return der(0x30, der_int(r) + der_int(s))

# ---- a certificate: X.509, P-256, signed with its own key ----
def der(tag, body):
    n = len(body)
    if n < 128: return bytes([tag, n]) + body
    l = n.to_bytes((n.bit_length() + 7) // 8, 'big')
    return bytes([tag, 128 | len(l)]) + l + body
def der_int(v): return der(2, v.to_bytes(v.bit_length() // 8 + 1, 'big'))
_ECDSA = bytes.fromhex('300a06082a8648ce3d040302')
_SPKI = bytes.fromhex('301306072a8648ce3d020106082a8648ce3d030107')

def certificate(d, name, years=10, now=None):
    now = time.time() if now is None else now; t = time.gmtime(now)
    def when(y):                                # to the end of a 28 February for a 29th
        s = f'{t.tm_year + y:04}{t.tm_mon:02}{28 if (t.tm_mon, t.tm_mday) == (2, 29) else t.tm_mday:02}' + time.strftime('%H%M%SZ', t)
        return der(0x17, s[2:].encode()) if t.tm_year + y < 2050 else der(0x18, s.encode())
    cn = der(0x30, der(0x31, der(0x30, bytes.fromhex('0603550403') + der(0x0C, name.encode()))))
    ext = der(0xA3, der(0x30, der(0x30, bytes.fromhex('0603551d13') + b'\1\1\xff' + der(4, der(0x30, b''))) +     # no authority
                              der(0x30, bytes.fromhex('0603551d0f') + b'\1\1\xff' + der(4, b'\3\2\3\x08'))))      # key agreement
    tbs = der(0x30, b'\xa0\3\2\1\2' + der_int(int.from_bytes(b'\1' + os.urandom(15), 'big')) + _ECDSA + cn +
              der(0x30, when(0) + when(years)) + cn + der(0x30, _SPKI + der(3, b'\0' + public(d))) + ext)
    return der(0x30, tbs + _ECDSA + der(3, b'\0' + sign(d, tbs)))

def certificate_key(cert):
    i = cert.find(_SPKI + b'\x03\x42\0\4')
    if i < 0: raise Bad('no P-256 key in the certificate')
    i += len(_SPKI) + 3; pub = cert[i:i + 65]; point(pub); return pub
