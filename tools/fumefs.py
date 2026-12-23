#!/usr/bin/env python3
"""fumefs on the development computer: the reference for docs/fumefs.md, and the way to copy files on and off.

  fumefs.py create AREA SIZE        a new area of SIZE (16M, 1G ...); shows the recovery code, once
  fumefs.py info AREA               what it is, without the key
  fumefs.py ls AREA [FOLDER]
  fumefs.py get AREA PATH [FILE]    copy off (FILE - or nothing: to the screen)
  fumefs.py put AREA FILE PATH      copy on, replacing PATH
  fumefs.py rm AREA PATH            a file or an empty folder
  fumefs.py mkdir AREA PATH
  fumefs.py check AREA              read and check everything
  fumefs.py passwd AREA             another passphrase; --recovery: with the recovery code

The passphrase is asked for. AREA is a file; disks and partitions are refused."""
import base64, bisect, errno, fcntl, getpass, hashlib, hmac, os, stat, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from vaultcrypt import Bad, certificate, certificate_key, ecdh, hkdf, new_private, public, seal, unseal

BS = 4096
RUN = 65536                             # the most data in one piece
INLINE = 1024                           # up to this much lives in the tree
RESERVE = 64                            # blocks only deleting may use
MINBLOCKS = 256
ITERATIONS = 600000
FILE, FOLDER = 1, 2
K_NODE, K_DATA = 1, 2                   # kinds of sealed blocks
T_INODE, T_NAME, T_DATA = 1, 2, 3       # kinds of keys in the tree
ROOT = 1                                # the top folder's number
MAGIC = b'FUMEFS\0\1'

class Full(Exception): 'No room.'
class No(Exception): 'It cannot be done as asked.'

# ---- blocks: read, write, flush, in one file and never outside it ----
class Area:
    def __init__(self, path, write=False):
        self.fd = os.open(path, os.O_RDWR if write else os.O_RDONLY)
        st = os.fstat(self.fd)
        if not stat.S_ISREG(st.st_mode): raise No('not a file: disks and partitions are refused')
        try: fcntl.flock(self.fd, (fcntl.LOCK_EX if write else fcntl.LOCK_SH) | fcntl.LOCK_NB)
        except OSError: raise No('in use by another fumefs.py')
        self.blocks = st.st_size // BS
    def read(self, block, count=1):
        if block < 0 or block + count > self.blocks: raise Bad('a block outside the area')
        b = os.pread(self.fd, count * BS, block * BS)
        if len(b) != count * BS: raise Bad('the file ends early')
        return b
    def write(self, block, data):
        assert len(data) % BS == 0 and 0 <= block and block + len(data) // BS <= self.blocks
        done = 0
        while done < len(data): done += os.pwrite(self.fd, data[done:], block * BS + done)
    def flush(self):
        if hasattr(fcntl, 'F_FULLFSYNC'):
            try: return fcntl.fcntl(self.fd, fcntl.F_FULLFSYNC)
            except OSError: pass
        os.fsync(self.fd)
    def close(self): os.close(self.fd)

# ---- the header ----
HEAD = struct.Struct('<8sII16sQQIHH')           # magic, version, block size, id, blocks, change, iterations, lengths of the two certificates
H_PASS, H_MASTER, H_RECOVERY, H_CERT, H_OWNER, H_MAC, H_SUM = 64, 160, 320, 512, 2048, 4032, 4064
CERTMAX = 1400

class Header:
    def pack(self, hk):
        b = bytearray(BS)
        HEAD.pack_into(b, 0, MAGIC, 1, BS, self.id, self.blocks, self.change, self.iterations, len(self.cert), len(self.owner))
        b[H_PASS:H_PASS + 88] = self.locked             # salt 16, nonce 24, private key 32, tag 16
        b[H_MASTER:H_MASTER + 137] = self.master        # public key 65, nonce 24, master key 32, tag 16
        b[H_RECOVERY:H_RECOVERY + 72] = self.recovery   # nonce 24, master key 32, tag 16
        b[H_CERT:H_CERT + len(self.cert)] = self.cert
        b[H_OWNER:H_OWNER + len(self.owner)] = self.owner
        b[H_MAC:H_SUM] = hmac.new(hk, b[:H_MAC], hashlib.sha256).digest()       # nobody changed it who lacks the key
        b[H_SUM:] = hashlib.sha256(b[:H_SUM]).digest()                          # not damaged; can be told without the key
        return bytes(b)
    @classmethod
    def unpack(cls, b):
        h = cls(); h.raw = b
        magic, version, bs, h.id, h.blocks, h.change, h.iterations, nc, no = HEAD.unpack_from(b)
        if magic != MAGIC: raise Bad('no fumefs here')
        if hashlib.sha256(b[:H_SUM]).digest() != b[H_SUM:]: raise Bad('damaged header')
        if version != 1 or bs != BS: raise Bad(f'version {version}, not known here')
        if max(nc, no) > CERTMAX or not 1 <= h.iterations <= 50_000_000: raise Bad('senseless header')
        h.locked, h.master, h.recovery = b[H_PASS:H_PASS + 88], b[H_MASTER:H_MASTER + 137], b[H_RECOVERY:H_RECOVERY + 72]
        h.cert, h.owner = b[H_CERT:H_CERT + nc], b[H_OWNER:H_OWNER + no]
        return h
    # the ways to the master key
    def set_pass(self, d, phrase):
        salt, nonce = os.urandom(16), os.urandom(24)
        k = hashlib.pbkdf2_hmac('sha256', phrase.encode(), salt, self.iterations)
        ct, tag = seal(k, nonce, d.to_bytes(32, 'big'), b'fumefs private key' + self.id)
        self.locked = salt + nonce + ct + tag
    def set_pair(self, master, phrase):
        d = new_private(); self.cert = certificate(d, f'fumefs vault {self.id.hex()[:8]}'); self.set_pass(d, phrase)
        e = new_private(); pub = public(e); to = certificate_key(self.cert); nonce = os.urandom(24)
        ct, tag = seal(hkdf(ecdh(e, to), self.id, b'fumefs master key' + pub + to), nonce, master, b'fumefs master key' + self.id)
        self.master = pub + nonce + ct + tag
    def set_recovery(self, master):
        code = os.urandom(20); nonce = os.urandom(24)
        ct, tag = seal(hkdf(code, self.id, b'fumefs recovery'), nonce, master, b'fumefs recovery' + self.id)
        self.recovery = nonce + ct + tag
        s = base64.b32encode(code).decode(); return '-'.join(s[i:i + 4] for i in range(0, 32, 4))
    def private(self, phrase):
        l = self.locked; k = hashlib.pbkdf2_hmac('sha256', phrase.encode(), l[:16], self.iterations)
        try: return int.from_bytes(unseal(k, l[16:40], l[40:72], l[72:], b'fumefs private key' + self.id), 'big')
        except Bad: raise No('wrong passphrase')
    def by_pass(self, phrase):
        d = self.private(phrase); m = self.master; to = certificate_key(self.cert)
        if public(d) != to: raise Bad('the certificate is not the vault\'s')
        return unseal(hkdf(ecdh(d, m[:65]), self.id, b'fumefs master key' + m[:65] + to), m[65:89], m[89:121], m[121:], b'fumefs master key' + self.id)
    def by_code(self, code):
        try:
            c = base64.b32decode(code.upper().replace('-', '').replace(' ', '').replace('0', 'O').replace('1', 'I').replace('8', 'B')); r = self.recovery
            return unseal(hkdf(c, self.id, b'fumefs recovery'), r[:24], r[24:56], r[56:], b'fumefs recovery' + self.id)
        except (ValueError, Bad): raise No('wrong recovery code')

def read_header(area):
    good, why = [], None
    for at in (0, area.blocks - 1):
        try:
            h = Header.unpack(area.read(at))
            if h.blocks != area.blocks: raise Bad(f'made for {h.blocks} blocks, not {area.blocks}')
            good.append(h)
        except Bad as e: why = why or e
    if not good: raise why
    h = max(good, key=lambda h: h.change); h.notes = [] if len(good) == 2 and good[0].raw == good[1].raw else ['one copy of the header is damaged or old']
    return h

def write_header(area, h, hk):                  # one copy after the other: one is always whole
    b = h.pack(hk)
    for at in (area.blocks - 1, 0): area.write(at, b); area.flush()

# ---- pointers and nodes ----
PTR = struct.Struct('<IIIIQ24s16s')             # block, second copy or 0, length, kind, generation, nonce, tag: 64 bytes
class Ptr:
    __slots__ = ('block', 'copy', 'length', 'kind', 'gen', 'nonce', 'tag')
    def __init__(self, *a): self.block, self.copy, self.length, self.kind, self.gen, self.nonce, self.tag = a
    def pack(self): return PTR.pack(self.block, self.copy, self.length, self.kind, self.gen, self.nonce, self.tag)
    def aad(self, id): return id + PTR.pack(self.block, self.copy, self.length, self.kind, self.gen, b'', b'')[:24]
    @property
    def count(self): return -(-self.length // BS)
    def places(self):
        for b in (self.block, self.copy):
            if b: yield from range(b, b + self.count)

NODE, ENTRY = struct.Struct('<BBHHH'), struct.Struct('<HH')     # level (0: leaf), 0, entries, bytes in use, 0; lengths of key and value
class Node:                                     # in memory; .items = [key, value] in order. Above the leaves a value is a Ptr or a changed Node
    __slots__ = ('level', 'keys', 'vals')
    def __init__(self, level, keys, vals): self.level, self.keys, self.vals = level, keys, vals
    def vlen(self, v): return 64 if self.level else len(v)
    def size(self): return NODE.size + sum(2 + ENTRY.size + len(k) + self.vlen(v) for k, v in zip(self.keys, self.vals))
    def pack(self):                             # header, where each entry is, entries
        n = len(self.keys); at = NODE.size + 2 * n; where, body = b'', b''
        for k, v in zip(self.keys, self.vals):
            if self.level: v = v.pack()
            where += struct.pack('<H', at + len(body)); body += ENTRY.pack(len(k), len(v)) + k + v
        b = NODE.pack(self.level, 0, n, at + len(body), 0) + where + body
        assert len(b) <= BS; return b + bytes(BS - len(b))
    @classmethod
    def unpack(cls, b):
        level, z, n, used, z2 = NODE.unpack_from(b); at = NODE.size + 2 * n; keys, vals = [], []
        if z or z2 or at > used or used > BS or any(b[used:]): raise Bad('senseless node')
        for i in range(n):
            if struct.unpack_from('<H', b, NODE.size + 2 * i)[0] != at or at + 4 > used: raise Bad('senseless node')
            kl, vl = ENTRY.unpack_from(b, at); at += 4
            if not kl or at + kl + vl > used or level and vl != 64: raise Bad('senseless node')
            k, v = b[at:at + kl], b[at + kl:at + kl + vl]; at += kl + vl
            if keys and k <= keys[-1]: raise Bad('node out of order')
            keys.append(k); vals.append(Ptr(*PTR.unpack(v)) if level else v)
        if at != used: raise Bad('senseless node')
        return cls(level, keys, vals)

def k_inode(n): return struct.pack('>BQ', T_INODE, n)
def k_name(folder, name): return struct.pack('>BQ', T_NAME, folder) + name
def k_data(n, off): return struct.pack('>BQQ', T_DATA, n, off)
INODE = struct.Struct('<QQQII')                 # size, made, changed (seconds since 1970), FILE or FOLDER, 0
SUPER = struct.Struct('<QQQQ64s')               # generation, time, next file number, blocks in use, the tree's root
SBTEXT = BS - 40

# ---- the file system ----
class Fs:
    def __init__(self, area, master, header):
        self.area, self.h, self.id = area, header, header.id; self.notes = list(header.notes)
        self.kd, self.ks, self.kh = keys(master, header.id)
        if hmac.new(self.kh, header.raw[:H_MAC], hashlib.sha256).digest() != header.raw[H_MAC:H_SUM]: raise Bad('somebody changed the header')
        self.master = master; self.start()

    # sealed blocks
    def fetch(self, p):
        if not p.length or p.length > RUN or p.kind == K_NODE and p.length != BS or p.kind not in (K_NODE, K_DATA): raise Bad('senseless pointer')
        why = None
        for b in (p.block, p.copy):
            if b:
                try: return unseal(self.kd, p.nonce, self.area.read(b, p.count), p.tag, p.aad(self.id))[:p.length]
                except Bad as e: why = e
                if p.copy: self.note(f'block {b} is damaged; its other copy serves')
        raise Bad(f'block {p.block}: {why}')
    def note(self, s):
        if s not in self.notes: self.notes.append(s)
    def store(self, kind, data):
        p = Ptr(0, 0, len(data), kind, self.gen + 1, os.urandom(24), b'')
        p.block = self.take(p.count)
        if kind == K_NODE: p.copy = self.take(p.count)
        ct, p.tag = seal(self.kd, p.nonce, data + bytes(-len(data) % BS), p.aad(self.id))
        for b in (p.block, p.copy):
            if b: self.area.write(b, ct)
        return p
    def take(self, count):                      # a run of free blocks, after the last one taken
        spare = 0 if self.deleting else RESERVE
        if len(self.used) + count + spare > self.h.blocks: raise Full('no room')
        end = self.h.blocks - 1
        for lo, hi in ((self.hint, end), (3, min(self.hint + count, end))):
            b, n = lo, 0
            while b < hi:
                if b in self.used: n = 0
                else:
                    n += 1
                    if n == count:
                        run = range(b - count + 1, b + 1); self.used.update(run); self.mine.update(run); self.hint = b + 1; return run[0]
                b += 1
        raise Full('no room in one piece')

    # superblocks: nonce, tag, the rest sealed; nothing of it shows
    def super_read(self, slot):
        b = self.area.read(slot); t = unseal(self.ks, b[:24], b[40:], b[24:40], b'fumefs superblock' + self.id + bytes([slot]))
        gen, when, nextno, inuse, root = SUPER.unpack_from(t)
        return gen, when, nextno, inuse, Ptr(*PTR.unpack(root))
    def super_write(self, slot, gen, root, inuse):
        t = SUPER.pack(gen, int(time.time()), self.nextno, inuse, root.pack()); nonce = os.urandom(24)
        ct, tag = seal(self.ks, nonce, t + bytes(SBTEXT - len(t)), b'fumefs superblock' + self.id + bytes([slot]))
        self.area.write(slot, nonce + tag + ct)

    def start(self):
        """The newest superblock whose tree is whole. The blocks of the one before it stay untouched as well."""
        found = []; self.seen = {}; self.recent = {}
        for slot in (1, 2):
            try: s = self.super_read(slot)
            except Bad: self.note(f'superblock {slot} is damaged'); continue
            try: found.append((s[0], slot, s, self.places(s[4])))
            except Bad as e: found.append((s[0], slot, s, None)); self.note(f'the tree of save {s[0]} is damaged ({e})')
        whole = sorted((f for f in found if f[3] is not None), key=lambda f: f[0])
        if not whole: raise Bad('no whole tree: nothing can be read')
        _, self.slot, s, self.now = whole[-1]
        self.gen = max(f[0] for f in found); self.nextno, self.root = s[2], s[4]
        if s[0] != self.gen: self.note(f'going on from save {s[0]}: what the last one changed is lost')
        self.before = whole[0][3] if len(whole) == 2 else set()
        self.hint = 3; self.begin()
    def places(self, root):                     # every block a tree uses. Two uses of one are an error
        seen = {}                               # node -> its blocks and all below; nodes seen last time need no second look
        def go(p, level):
            own = set(p.places())
            if min(own) < 3 or max(own) >= self.h.blocks - 1: raise Bad(f'block {p.block} is outside')
            if len(own) != p.count * (2 if p.copy else 1): raise Bad(f'block {p.block} is used twice')
            if p.kind == K_DATA: return own
            if p.nonce in self.seen: was = self.seen[p.nonce]
            else:
                n = Node.unpack(self.fetch(p)); was = n.level, own; below = []
                for k, v in zip(n.keys, n.vals):
                    if n.level:
                        if v.kind != K_NODE: raise Bad('senseless pointer')
                        below.append(go(v, n.level - 1))
                    elif k[0] == T_DATA and v[:1] == b'\1': below.append(go(Ptr(*PTR.unpack(v[1:])), None))
                want = len(own) + sum(map(len, below)); own.update(*below)
                if len(own) != want: raise Bad(f'blocks under {p.block} are used twice')
            if level is not None and was[0] != level: raise Bad('node at the wrong level')
            seen[p.nonce] = was; return was[1]
        used = go(root, None); self.seen = seen; return set(used)

    # transactions: changed nodes stay in memory until commit
    def begin(self):
        self.used = self.now | self.before | {0, 1, 2, self.h.blocks - 1}
        self.mine = set(); self.tree = self.root; self.deleting = False; self.nextold = self.nextno
    def commit(self):
        def put(v):
            if isinstance(v, Ptr): return v
            if v.level: v.vals = [put(c) for c in v.vals]
            return self.store(K_NODE, v.pack())
        root = put(self.tree); now = self.places(root)             # read back, so checked
        self.area.flush()
        slot = 3 - self.slot; self.super_write(slot, self.gen + 1, root, len(now)); self.area.flush()
        self.slot, self.gen, self.root, self.before, self.now = slot, self.gen + 1, root, self.now, now; self.begin()
    def abort(self): self.nextno = self.nextold; self.begin()
    def change(self, do, deleting=False):
        """do() as one transaction. If there is no room: two empty saves let go of what the last ones gave up."""
        for again in (True, False):
            self.deleting = deleting
            try: r = do(); self.commit(); return r
            except Full:
                self.abort()
                if not again or not self.before - self.now: raise
                self.commit()
            except BaseException: self.abort(); raise

    # the tree
    def node(self, v):
        if not isinstance(v, Ptr): return v
        b = self.recent.get(v.nonce)            # nodes read and checked a moment ago
        if b is None:
            b = self.fetch(v)
            if len(self.recent) >= 256: self.recent.clear()
            self.recent[v.nonce] = b
        return Node.unpack(b)
    def find(self, key):
        v = self.tree
        while True:
            n = self.node(v)
            if n.level: v = n.vals[max(bisect.bisect_right(n.keys, key) - 1, 0)]; continue
            i = bisect.bisect_left(n.keys, key)
            return n.vals[i] if i < len(n.keys) and n.keys[i] == key else None
    def scan(self, prefix):                     # entries whose key begins so, in order
        end = prefix + b'\xff' * 300
        def go(v):
            n = self.node(v)
            if not n.level: yield from ((k, x) for k, x in zip(n.keys, n.vals) if k.startswith(prefix)); return
            for i, k in enumerate(n.keys):
                if k <= end and (i + 1 == len(n.keys) or n.keys[i + 1] > prefix or n.keys[i + 1].startswith(prefix)): yield from go(n.vals[i])
        yield from go(self.tree)
    def mutable(self, v):
        if isinstance(v, Ptr): n = self.node(v); return n
        return v
    @staticmethod
    def split(n):                               # n, and its second half if it is too large
        if n.size() <= BS: return [n]
        half, at, i = (n.size() - NODE.size) / 2, 0, 0
        while i < len(n.keys) - 1 and (at < half or not i): at += 6 + len(n.keys[i]) + n.vlen(n.vals[i]); i += 1
        a, b = Node(n.level, n.keys[:i], n.vals[:i]), Node(n.level, n.keys[i:], n.vals[i:])
        return Fs.split(a) + Fs.split(b)
    def insert(self, key, val):
        assert len(key) <= 264 and len(val) <= INLINE + 1
        def go(v):
            n = self.mutable(v)
            if not n.level:
                i = bisect.bisect_left(n.keys, key)
                if i < len(n.keys) and n.keys[i] == key: n.vals[i] = val
                else: n.keys.insert(i, key); n.vals.insert(i, val)
            else:
                i = max(bisect.bisect_right(n.keys, key) - 1, 0); parts = go(n.vals[i])
                first = min(n.keys[i], key)
                n.keys[i:i + 1] = [first] + [p.keys[0] for p in parts[1:]]; n.vals[i:i + 1] = parts
            return self.split(n)
        parts = go(self.tree)
        while len(parts) > 1: parts = self.split(Node(parts[0].level + 1, [p.keys[0] for p in parts], parts))
        self.tree = parts[0]
    def remove(self, key):
        def go(v):
            n = self.mutable(v)
            if not n.level:
                i = bisect.bisect_left(n.keys, key); assert n.keys[i] == key; del n.keys[i], n.vals[i]
            else:
                i = max(bisect.bisect_right(n.keys, key) - 1, 0); c = n.vals[i] = go(n.vals[i])
                if not c.keys: del n.keys[i], n.vals[i]
                elif c.size() < BS // 4 and len(n.keys) > 1:        # small: together with a neighbour, if both fit in one
                    j = i if i + 1 < len(n.keys) else i - 1; a, b = self.mutable(n.vals[j]), self.mutable(n.vals[j + 1])
                    if a.size() + b.size() - NODE.size <= BS:
                        if b.level: b.keys[0] = n.keys[j + 1]
                        n.vals[j] = Node(a.level, a.keys + b.keys, a.vals + b.vals); del n.keys[j + 1], n.vals[j + 1]
            return n
        t = go(self.tree)
        while t.level and len(t.keys) == 1: t = self.mutable(t.vals[0])
        self.tree = t if t.keys or not t.level else Node(0, [], [])

    # files
    def stat(self, no):
        v = self.find(k_inode(no))
        if v is None: raise Bad(f'file {no} has a name but no entry')
        size, made, changed, kind, _ = INODE.unpack(v); return dict(no=no, size=size, made=made, changed=changed, kind=kind)
    def lookup(self, path):
        no = ROOT; st = self.stat(no)
        for name in parts(path):
            v = self.find(k_name(no, name)) if st['kind'] == FOLDER else None
            if v is None: raise No(f'no such file: {path}')
            no = struct.unpack('<Q', v)[0]; st = self.stat(no)
        return st
    def parent(self, path):
        p = parts(path)
        if not p: raise No('that is the top folder')
        st = self.lookup(b'/'.join(p[:-1]))
        if st['kind'] != FOLDER: raise No('not a folder')
        return st['no'], p[-1]
    def list(self, path=b''):
        st = self.lookup(path)
        if st['kind'] != FOLDER: return [(parts(path)[-1], st)]
        pre = k_name(st['no'], b''); return [(k[len(pre):], self.stat(struct.unpack('<Q', v)[0])) for k, v in self.scan(pre)]
    def contents(self, no, size):
        out, n = [], 0
        for k, v in self.scan(k_data(no, 0)[:9]):
            if struct.unpack('>Q', k[9:])[0] != n: raise Bad('a piece of the file is missing')
            d = v[1:] if v[:1] == b'\0' else self.fetch(Ptr(*PTR.unpack(v[1:]))); out.append(d); n += len(d)
        if n != size: raise Bad('the file is not as long as it should be')
        return b''.join(out)
    def load(self, path):
        st = self.lookup(path)
        if st['kind'] != FILE: raise No('a folder')
        return self.contents(st['no'], st['size'])
    def drop(self, no):
        for k in [k for k, _ in self.scan(k_data(no, 0)[:9])]: self.remove(k)
    def save(self, path, data):
        def do():
            folder, name = self.parent(path); v = self.find(k_name(folder, name)); now = int(time.time())
            if v is None: no, made = self.nextno, now; self.nextno += 1; self.insert(k_name(folder, name), struct.pack('<Q', no))
            else:
                no = struct.unpack('<Q', v)[0]; st = self.stat(no); made = st['made']
                if st['kind'] != FILE: raise No('a folder')
                self.drop(no)
            for off in range(0, len(data), RUN):
                d = data[off:off + RUN]
                self.insert(k_data(no, off), b'\0' + d if len(d) <= INLINE else b'\1' + self.store(K_DATA, d).pack())
            self.insert(k_inode(no), INODE.pack(len(data), made, now, FILE, 0))
        self.change(do)
    def mkdir(self, path):
        def do():
            folder, name = self.parent(path)
            if self.find(k_name(folder, name)) is not None: raise No('there is one already')
            no = self.nextno; self.nextno += 1; now = int(time.time())
            self.insert(k_name(folder, name), struct.pack('<Q', no)); self.insert(k_inode(no), INODE.pack(0, now, now, FOLDER, 0))
        self.change(do)
    def delete(self, path):
        def do():
            folder, name = self.parent(path); st = self.lookup(path)
            if st['kind'] == FOLDER and next(self.scan(k_name(st['no'], b'')), None): raise No('the folder is not empty')
            self.drop(st['no']); self.remove(k_inode(st['no'])); self.remove(k_name(folder, name))
        self.change(do, True)
    @property
    def free(self): return max(self.h.blocks - 4 - RESERVE - len(self.now), 0) * BS

    def check(self):
        """Everything, both copies of nodes included -> what is wrong, one line each."""
        bad = []; inodes, names, data = {}, {}, {}
        def copies(p):
            for b in (p.block, p.copy):
                if b:
                    try: unseal(self.kd, p.nonce, self.area.read(b, p.count), p.tag, p.aad(self.id))
                    except Bad: bad.append(f'block {b} is damaged' + ('; there is another copy' if p.copy else ''))
        def go(p, lo, hi):
            copies(p); n = Node.unpack(self.fetch(p))
            if not n.keys and p is not self.root: bad.append(f'block {p.block}: an empty node')
            for i, (k, v) in enumerate(zip(n.keys, n.vals)):
                if k < lo or hi is not None and k >= hi: bad.append(f'block {p.block}: a key in the wrong node')
                if n.level: go(v, k, n.keys[i + 1] if i + 1 < len(n.keys) else hi)
                elif k[0] == T_INODE: inodes[struct.unpack('>Q', k[1:])[0]] = INODE.unpack(v)
                elif k[0] == T_NAME: names.setdefault(struct.unpack('<Q', v)[0], []).append((struct.unpack('>Q', k[1:9])[0], k[9:]))
                elif k[0] == T_DATA:
                    no, off = struct.unpack('>QQ', k[1:]); q = None if v[:1] == b'\0' else Ptr(*PTR.unpack(v[1:]))
                    if q: copies(q)
                    data.setdefault(no, []).append((off, q.length if q else len(v) - 1))
                else: bad.append('a key of an unknown kind')
        try: go(self.root, b'', None)
        except Bad as e: return bad + [str(e)]
        for no, (size, _, _, kind, _) in inodes.items():
            at = 0
            for off, n in data.pop(no, []):
                if off != at or n > RUN: bad.append(f'file {no}: a piece is missing')
                at = off + n
            if at != size: bad.append(f'file {no}: {at} bytes, not {size}')
            if len(names.get(no, [])) != (no != ROOT): bad.append(f'file {no} has {len(names.get(no, []))} names')
            if no >= self.nextno: bad.append(f'file {no}: a number not given out yet')
            seen, up = set(), no                # every folder leads to the top
            while up != ROOT and up in names and up not in seen: seen.add(up); up = names[up][0][0]
            if up != ROOT: bad.append(f'file {no} is not under the top folder')
        for no, w in names.items():
            if no not in inodes: bad.append(f'{w[0][1]!r} is a name for nothing')
            for f, _ in w:
                if f not in inodes or inodes[f][3] != FOLDER: bad.append(f'file {no} is in something that is no folder')
        bad += [f'data of file {no}, which does not exist' for no in data]
        return bad

def parts(path):
    p = [x for x in (path.encode() if isinstance(path, str) else path).split(b'/') if x]
    for x in p:
        try: x.decode()
        except UnicodeDecodeError: raise No('names are UTF-8')
        if len(x) > 255 or x in (b'.', b'..') or min(x) < 32 or 127 in x: raise No(f'not a name: {x!r}')
    return p

def keys(master, id): return tuple(hkdf(master, id, b'fumefs ' + n) for n in (b'data', b'superblocks', b'header'))

def create(area, phrase, iterations=ITERATIONS):
    """-> the recovery code"""
    if area.blocks < MINBLOCKS: raise No('at least 1 MB')
    if area.blocks > 1 << 32: raise No('at most 16 TB')
    h = Header(); h.id, h.blocks, h.change, h.iterations, h.owner, h.notes = os.urandom(16), area.blocks, 1, iterations, b'', []
    master = os.urandom(32); h.set_pair(master, phrase); code = h.set_recovery(master)
    fs = Fs.__new__(Fs); fs.area, fs.h, fs.id, fs.notes, fs.master = area, h, h.id, [], master
    fs.kd, fs.ks, fs.kh = keys(master, h.id); now = int(time.time())
    fs.slot, fs.gen, fs.nextno, fs.now, fs.before, fs.hint, fs.root, fs.seen, fs.recent = 2, 0, ROOT + 1, set(), set(), 3, None, {}, {}
    fs.begin(); fs.tree = Node(0, [k_inode(ROOT)], [INODE.pack(0, now, now, FOLDER, 0)]); fs.commit(); fs.commit()
    write_header(area, h, fs.kh); return code   # last: until then it is no fumefs

def open_fs(area, phrase=None, code=None):
    h = read_header(area); return Fs(area, h.by_pass(phrase) if code is None else h.by_code(code), h)

def passwd(fs, new, old=None):
    """Another passphrase. Without the old one (the recovery code was used) also another key pair."""
    h = fs.h
    if old is not None: h.set_pass(h.private(old), new)
    else: h.set_pair(fs.master, new)
    h.change += 1; write_header(fs.area, h, fs.kh)

# ---- the command line ----
def ask(what, twice=False):
    p = os.environ.get('FUMEFS_PASSPHRASE') if what != 'Recovery code' else os.environ.get('FUMEFS_CODE')      # for tests and scripts
    if p is not None: return p
    p = getpass.getpass(what + ': ')
    if twice and getpass.getpass('Again: ') != p: raise No('not the same')
    return p
def new_pass(what):
    p = ask(what, True)
    if len(p) < 8: raise No('at least 8 characters')
    return p

def main(a):
    if len(a) < 2: print(__doc__); return 2
    cmd, path, rest = a[0], a[1], a[2:]
    need = dict(create=(1, 1), info=(0, 0), ls=(0, 1), get=(1, 2), put=(2, 2), rm=(1, 1), mkdir=(1, 1), check=(0, 0), passwd=(0, 1))
    if cmd not in need or not need[cmd][0] <= len(rest) <= need[cmd][1]: print(__doc__); return 2
    if cmd == 'create':
        unit = {'K': 1 << 10, 'M': 1 << 20, 'G': 1 << 30, 'T': 1 << 40}.get(rest[0][-1:].upper())
        num = rest[0][:-1] if unit else rest[0]
        if not num.isdigit(): raise No('the size as in 16M or 1G')
        size = int(num) * (unit or 1) // BS * BS
        if size < MINBLOCKS * BS: raise No('at least 1 MB')
        phrase = new_pass('New passphrase')
        fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_RDWR, 0o600)          # never over a file that is there
        try:
            left = size
            while left: left -= os.write(fd, os.urandom(min(left, 1 << 20)))    # noise: what is in use does not show
            os.close(fd); fd = None
            area = Area(path, True); code = create(area, phrase); area.close()
        except BaseException:
            if fd is not None: os.close(fd)
            os.unlink(path); raise
        print(f'{path}: {size >> 20} MB\n\nRecovery code: {code}\nWrite it down and keep it away from the computer. It is not shown again,\nand without it a forgotten passphrase cannot be replaced.'); return 0
    area = Area(path, cmd in ('put', 'rm', 'mkdir', 'passwd'))
    if cmd == 'info':
        h = read_header(area)
        print(f'fumefs version 1, id {h.id.hex()}, {h.blocks * BS >> 20} MB, passphrase slowed {h.iterations} times,\n'
              f'certificate {len(h.cert)} bytes, owner certificate {"none" if not h.owner else str(len(h.owner)) + " bytes"}')
        for n in h.notes: print('note:', n)
        return 0
    if cmd == 'passwd' and rest not in ([], ['--recovery']): print(__doc__); return 2
    old = None
    if rest == ['--recovery'] and cmd == 'passwd': fs = open_fs(area, code=ask('Recovery code'))
    else: old = ask('Passphrase'); fs = open_fs(area, old)
    for n in fs.notes: print('note:', n, file=sys.stderr)
    if cmd == 'ls':
        for name, st in fs.list(rest[0] if rest else ''):
            print(f'{st["size"]:>12}  {time.strftime("%Y-%m-%d %H:%M", time.localtime(st["changed"]))}  {name.decode()}{"/" if st["kind"] == FOLDER else ""}')
    elif cmd == 'get':
        d = fs.load(rest[0])
        if len(rest) < 2 or rest[1] == '-': sys.stdout.buffer.write(d)
        else:
            with open(rest[1], 'xb') as f: f.write(d)                           # never over a file that is there
    elif cmd == 'put':
        with open(rest[0], 'rb') as f: d = f.read()
        fs.save(rest[1], d)
    elif cmd == 'rm': fs.delete(rest[0])
    elif cmd == 'mkdir': fs.mkdir(rest[0])
    elif cmd == 'passwd':
        new = os.environ.get('FUMEFS_NEW') or new_pass('New passphrase'); passwd(fs, new, old)
    elif cmd == 'check':
        bad = fs.check()
        for b in bad: print(b)
        print(f'save {fs.gen}, {len(fs.now) * BS >> 10} KB in use, {fs.free >> 10} KB free: ' + ('DAMAGED' if bad else 'all well')); return 1 if bad else 0
    return 0

if __name__ == '__main__':
    try: sys.exit(main(sys.argv[1:]))
    except (Bad, No, Full) as e: print('fumefs:', e, file=sys.stderr); sys.exit(1)
    except OSError as e: print('fumefs:', e, file=sys.stderr); sys.exit(1)
