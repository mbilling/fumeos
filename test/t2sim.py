"""A simulated T2 with sound, after docs/t2-audio.md (sections 2 to 7, 12 and 13). Used by test/sound.py.
usage: test/t2sim.py      tests the simulator itself, with a small driver in Python and with deliberate mistakes

It is strict where the real chip may not be: every breach of the document is a line in Sim.wrong. It shows that a driver
does what the document says, not that the document is right about the chip."""
import collections, fcntl, heapq, math, mmap, os, random, select, signal, struct, sys, tempfile, time

MS = 1000000; ONES = 0xFFFFFFFF; START = 0xFFFFFFFFFFFFFFFC; STOP = 0xFFFFFFFFFFFFFFFE; T0 = 5000000000
CAP = 838860; FCH = 6; TABLE = 0x1000; TSIZE = 0xED680; DEV = 48620; STREAM = 4836; OUTS = 24312
C0, F1, F3, DOOR, BOX, SHARED, WORDS = 0x00, 0x10, 0x30, 0x12, 0x14, 0x32, 0x34       # places
HELLO, RD, WR, ALLOC, FREE, STALL, NOW, WHO, SIGN, MARK = range(1, 11)                              # operations
code = lambda s: int.from_bytes(s.encode(), 'big')
GLOB, INPT, OUTP, UID, LTNC, SAFT, PFT, JACK, LPCM = map(code, ('glob', 'inpt', 'outp', 'uid ', 'ltnc', 'saft', 'pft ', 'jack', 'lpcm'))
KNOWN = {0: 21, 2: 21, 7: 49, 11: 41, 18: 21, 24: 21, 26: 21, 32: 29, 101: 21}         # commands of the host: length
NAMES = {3: b'com.apple.BridgeAudio.IntelToARM', 4: b'com.apple.BridgeAudio.ARMToIntel'}

def message(tag, kind, dev, num, payload=b'', status=0): return struct.pack('<4sBQII', tag, kind, dev, num, status) + payload
def pcm(rate=48000.0, ch=2, size=4, flags=4, bits=24, frames=1, tag=LPCM, packet=None, frame=None):
    return struct.pack('<dIIIIIIII', rate, tag, flags, ch * size if packet is None else packet, frames, ch * size if frame is None else frame, ch, bits, 0)
MIC = {'f32': (4, 1, 32), 's16': (2, 4, 16), 's32': (4, 4, 32), 's24p': (3, 12, 24), 's24l': (4, 4, 24), 's24h': (4, 20, 24)}   # size, flags, bits

class Stream:
    def __init__(s, id, fmt, latency=0): s.id, s.fmt, s.latency = id, fmt, latency
class Device:
    def __init__(s, id, name, ins=(), outs=(), lat=(0, 0), saft=(0, 0)): s.id, s.name, s.ins, s.outs, s.lat, s.saft = id, name.encode(), list(ins), list(outs), lat, saft
class Queue: pass

class Sim:
    """Faults and options, all by name:
    setup(sim), after(sim)        change the machine before and after it is built
    who, time, moves, waiting     answers of the firmware; (high, low) of the time; ns after which another owner writes the time; replies waiting
    mbox(n, value)                a mailbox reply (n from 0): a list of (delay in ns, value) in place of it, or None
    complete(sq, n, fields)       a completion, fields = [result, bytes, sq, index, status, flags]: a list of (delay, fields), or None
    send(num, n, bytes)           a message of the T2, the nth of its number: a list of (delay, bytes), or None
    spill                         the microphone also writes one byte behind its ring
    lazy                          message 4 may be answered late
    stamp(k, host, restarted, sample)   message 4 number k of a run: a list of (delay, host, restarted, sample) or (..., device), or None
    hang = (ms after START_IO, ms)      the program stands still, once
    deaf                          STOP_IO is not carried out and not answered: the device goes on
    mark                          what an earlier copy of fumeos left in the firmware's memory
    denies(n, v)                  true: the T2 refuses the nth SET_REMOTE_ACCESS, v = 0 or 2: a status, and access stays as it was
    lies(n, v)                    true: the same, but access is as it was asked for
    alloc(n, function, address)   the nth allocation: None refuses it, a number is the address for the T2"""
    def __init__(s, seed=1, size=8 << 20, mic='f32', mic_ch=3, mic_level=0.004, mic_dc=0.0, **fault):
        s.f = fault; s.rnd = random.Random(seed); s.wrong = []; s.log = []; s.now = T0; s.heap = []; s.order = 0; s.t = T0
        s.file = tempfile.TemporaryFile(); s.file.truncate(size); s.mem = mmap.mmap(s.file.fileno(), size); s.size = size
        s.next = 0; s.allocs = {}; s.nalloc = 0; s.freed = {}; s.top = 4096; s.given = set()
        s.looking = False; s.gone = False; s.began = False; s.stopped = False; s.writes = 0
        s.cmdreg = {0: 6, 1: 6, 3: 0}; s.power = {1: 0, 3: 0}; s.caps = {0x34: 0x50, 0x50: 0x00036001, 0x60: 0x00800005}
        s.base = {1: (0x90000000, 0x90400000, 0x90480000), 3: (0x90800000, 0x90C00000, 0x90C80000)}
        s.ids = {0: 0x2005106B, 1: 0x1801106B, 3: 0x1803106B}
        hi, lo = fault.get('time', (0, 0)); s.clock = hi << 32 | lo; s.low = None; s.lastset = None; s.offset = None; s.maxgap = 0
        s.inbox = [s.rnd.getrandbits(64) for _ in range(fault.get('waiting', 0))]; s.pop = 0; s.push = []; s.open = False; s.nmbox = 0; s.version = False
        s.q = {}; s.ncomp = collections.Counter(); s.nsend = collections.Counter(); s.out = collections.deque(); s.flushed = set(); s.registered = []
        s.alive = 0; s.boots = 0; s.tags = collections.deque(maxlen=200); s.command = None; s.owed = {}; s.maybe = set(); s.access = None; s.naccess = 0; s.seen = collections.Counter(); s.refused = set()
        s.words_read = set(); s.words = [3, 19870423, TABLE]; s.io = {}; s.runs = []; s.capture = bytearray(); s.hung = None; s.grace = 0; s.mic = None
        s.words[1] = 0x19870423
        size, flags, bits = MIC[mic]; s.micfmt, s.micch, s.level, s.dc, s.micframe = mic, mic_ch, mic_level, mic_dc, size * mic_ch
        s.micrnd = random.Random(seed + 1); s.micraw = bytearray(); s.micval = []
        two = lambda: pcm(ch=2)
        s.devs = [Device(0x21, 'Digital Mic', [Stream(0x22, pcm(ch=mic_ch, size=size, flags=flags, bits=bits), 30)], lat=(200, 0)),
                  Device(0x25, 'Codec Output', outs=[Stream(0x26, two(), 10)]), Device(0x39, 'Speaker', outs=[Stream(0x3A, pcm(ch=6), 50)], lat=(0, 120), saft=(0, 32)),
                  Device(0x3F, 'Bridge Loopback', [Stream(0x40, two())], [Stream(0x41, two())]), Device(0x44, 'Codec Input', [Stream(0x45, pcm(ch=1))])]
        s.speaker = s.devs[2]; s.microphone = s.devs[0]
        s.table = [[b'Bridge Loopback', 8, 16640, None, 1, 1], [b'Speaker', 24, 16640, None, 1, 1], [b'Codec Output', 8, 16640, None, 1, 1]]
        s.version_t2 = 0x20001; s.bartype = 12; s.count_raw = None
        s.mark = fault.get('mark', 0)
        if 'setup' in fault: fault['setup'](s)          # name, bytes a frame, frames, address (None: laid out here), output streams, buffers
        s.found = dict(s.cmdreg); s.build()
        if 'after' in fault: fault['after'](s)
    def build(s):
        b = s.bar0 = bytearray(4 << 20); t = s.toff = TABLE; at = 0xF0000
        struct.pack_into('<IIII', b, t, 3, 0x19870423, s.rnd.getrandbits(32), len(s.table) if s.count_raw is None else s.count_raw)
        s.ring = None
        for d, (name, size, frames, addr, streams, buffers) in enumerate(s.table):
            e = t + 16 + d * DEV; rub = bytes([s.rnd.choice((0, 1, 0xC3, 0xFF))]) + bytes(s.rnd.getrandbits(8) for _ in range(128)); b[e:e + 128] = (name + rub)[:128]
            b[e + 129] = streams; o = e + OUTS; b[o] = buffers; length = size if frames is None else size * frames
            if addr is None: addr = at; at += length + 4095 & -4096
            struct.pack_into('<QQ', b, o + 4, addr, length)
            if name == b'Speaker': s.ring, s.ringsize = addr, length
        s.R = max(1, (s.ringsize if s.ring is not None else 24) // 24); s.entries = s.count_raw if s.count_raw in range(21) else len(s.table)
        s.mineat = next((i for i, x in enumerate(s.table) if x[0] == s.microphone.name), s.entries)
        s.mine = t + 16 + s.mineat * DEV                # the only entry the host may fill
    def bad(s, *what):
        if len(s.wrong) < 40: s.wrong.append(f'{(s.now - T0) / 1e6:.3f} ms: ' + ' '.join(str(w) for w in what))
    # ---- time and events
    def at(s, t, f, *a): s.order += 1; heapq.heappush(s.heap, (t, s.order, f, a))
    def run(s):
        while s.heap and s.heap[0][0] <= s.now:
            t, _, f, a = heapq.heappop(s.heap)
            if not (s.gone or s.stopped): s.t = max(t, s.t); f(*a)
        s.t = s.now
    def vanish(s): s.play_to(s.t); s.gone = True
    def t2time(s, t):                                   # what the T2 thinks the host's clock says
        return s.clock + (t - s.lastset if t - s.lastset <= 500 * MS else 0)
    # ---- one request of the program
    def request(s, r):
        op, place, num, a, b, z = struct.unpack('<BBHIII', r); s.now += 1000; s.served += 1
        if num != s.next: s.bad('request number', num, 'and not', s.next)
        s.next = num + 1 & 0xFFFF
        if z: s.bad('the last field of a request is not 0')
        h = s.f.get('hang')
        if h and s.runs and op in (STALL, NOW) and s.io and s.now >= s.runs[-1][1] + h[0] * MS:
            d = h[1] * MS; s.f['hang'] = None; s.hung = (s.now, s.now + d); s.now += d; s.grace = s.now + 20 * MS
            for k in s.owed: s.owed[k] += d + 20 * MS
        if s.heap and s.heap[0][0] <= s.now: s.run()
        s.t = s.now
        if s.mic: s.mic_to(s.now)
        if s.io and s.lastset is not None and s.now - s.lastset > 200 * MS and s.now > s.grace and not s.gone: s.bad('the time is older than 200 ms while a device runs'); s.grace = s.now + 200 * MS
        ok, c, d = True, 0, 0
        if op == RD: ok, c = s.read(place, a)
        elif op == WR: ok = s.write(place, a, b)
        elif op == NOW: d = s.now
        elif op == STALL:
            s.now += a * 1000
            if a > 1000000: s.bad('a stall of', a, 'us')
        elif op == ALLOC: ok, c, d = s.allocate(place, a)
        elif op == FREE: ok = s.free(a)
        elif op == WHO: d = s.f.get('who', 4)
        elif op == SIGN:                                # the sign of the microphone: on before START_IO, off only after STOP_IO was answered
            if a not in (0, 1): s.bad('SIGN', a)
            if not a and s.micopen: s.bad('the sign of the microphone went off, but STOP_IO was not answered')
            s.sign = bool(a)
        elif op == MARK:                                # 0 reads
            if a: ok = s.marked(a) is not False
            d = s.mark
        elif op == HELLO:
            if s.log or a != 1: s.bad('HELLO', a, 'at the wrong moment')
            c, d = 1, s.size
        else: ok, c, d = s.extra(op, place, a, b)
        if not (place == SHARED or op in (NOW, STALL)): s.log.append((s.now, op, place, a, b, c))
        return struct.pack('<BBHIQ', op, not ok, num, c, d)
    def marked(s, a):
        if a > 7: s.bad('MARK', a)
        s.mark = a
    def extra(s, op, place, a, b): s.bad('unknown operation', op); return False, 0, 0
    # ---- memory
    fns = (1, 3); buses = {1: 0x80000000, 3: 0xC0000000}
    def allocate(s, fn, n):
        if s.looking: s.bad('memory asked for while looking')
        if fn not in s.fns or not n: s.bad('ALLOC of', n, 'bytes for function', fn); return False, 0, 0
        k = s.nalloc; s.nalloc += 1; off = s.top; bus = s.buses[fn] + off
        if 'alloc' in s.f:
            bus = s.f['alloc'](k, fn, bus)
            if bus is None: return False, 0, 0
        if off + n + 4096 > s.size: s.bad('more memory asked for than expected'); return False, 0, 0
        s.top = off + (n + 4095 & -4096) + 4096         # an untouched page between any two
        s.mem[off:off + n] = bytes(n); s.allocs[off] = (n, fn, bus); return True, off, bus
    def free(s, off):
        if off not in s.allocs: s.bad(f'FREE of {off:x}h, which is not allocated'); return False
        if off in s.given: s.bad('memory freed whose address the T2 was given')
        n = s.allocs.pop(off)[0]; s.freed[off] = n; s.mem[off:off + n] = b'\xA5' * n; return True
    def dma(s, what, addr, n, fn=1, page=True):         # the place in the file, or None
        if page and addr & 4095: s.bad(f'{what}: {addr:x}h is not page-aligned')
        for off, (size, f, bus) in s.allocs.items():
            if bus <= addr < bus + size:
                if f != fn: s.bad(f'{what}: {addr:x}h was allocated for function {f}'); return None
                if addr + n > bus + size: s.bad(f'{what}: {addr:x}h + {n} reaches past its allocation'); return None
                if addr + n > 1 << 32: s.bad(f'{what}: {addr:x}h is above 4 GiB'); return None
                s.given.add(off); return off + addr - bus
        s.bad(f'{what}: {addr:x}h + {n} is not allocated memory'); return None
    # ---- registers
    def decodes(s, place):
        fn = place >> 4
        if s.gone: return False
        if s.cmdreg[fn] & 2: return True
        s.bad(f'place {place:x}h used while function {fn} does not decode'); return False
    def config(s, fn, a):
        if a == 0: return s.ids[fn]
        if a == 4: return 0x00100000 | s.cmdreg[fn]
        if fn == 0: return ONES
        if a == 8: return 0x08800001
        if 0x10 <= a < 0x28: v = s.base[fn][(a - 0x10) // 8]; return (v | s.bartype if v else 0) if a & 4 == 0 else 0
        if a == 0x54 and s.caps.get(0x34) == 0x50: return 0x100 | s.power[fn]
        return s.caps.get(a, 0)
    def read(s, place, a):
        r = s.rnd.getrandbits
        if a & 3: s.bad(f'read of {place:x}h:{a:x}h is not aligned'); return False, ONES
        if place in (C0, F1, F3):
            if s.ids[place >> 4] is None: return False, ONES
            if a > 0xFC or place == C0 and a not in (0, 4): s.bad(f'forbidden read of configuration, place {place:x}h, {a:x}h'); return False, ONES
            return True, ONES if s.gone else s.config(place >> 4, a)
        if place == BOX:
            late = s.stopped or not s.began
            if a == 0x108:
                return True, (r(20) | len(s.inbox) << 20 | r(8) << 24) if s.decodes(place) else ONES
            if a in (0xC000, 0xC008):
                if not s.decodes(place): return True, ONES
                v = s.clock
                if 'moves' in s.f and s.now >= T0 + s.f['moves']: v = v + (s.now - T0) // 1000 & (1 << 64) - 1
                return True, v >> 32 if a == 0xC000 else v & ONES
            if a in (0x810, 0x814, 0x818, 0x81C):
                if s.gone and not late: return True, ONES
                if s.looking or late: s.bad(f'{a:x}h read while looking or outside a session: it takes a reply from its owner'); return True, ONES
                if not s.decodes(place): return True, ONES
                if not s.inbox: s.bad(f'{a:x}h read, but no reply waits'); return True, r(32)
                k = (a - 0x810) // 4
                if k != s.pop: s.bad(f'reply read out of order: {a:x}h')
                s.pop = (k + 1) % 4; v = s.inbox[0]
                if k == 3: s.inbox.pop(0); s.open = bool(s.inbox) or s.open == 2
                return True, (v & ONES, v >> 32, r(32), r(32))[k]
        elif place == WORDS and a in (0xC000, 0xC004, 0xC008) and not s.looking and not s.stopped:
            if not s.decodes(place): return True, ONES
            s.words_read.add(a); return True, s.words[(a - 0xC000) // 4]
        elif place == SHARED and not s.looking and not s.stopped and TABLE <= a < TABLE + TSIZE:
            if not s.decodes(place): return True, ONES
            if len(s.words_read) < 3: s.bad('the table is read before the three words were checked')
            return True, struct.unpack_from('<I', s.bar0, a)[0]
        s.bad(f'forbidden read: place {place:x}h, {a:x}h' + (' while looking' if s.looking else ' after the stop value' if s.stopped else '')); return False, ONES
    def write(s, place, a, v):
        s.writes += 1
        if s.looking: s.bad(f'WRITE WHILE LOOKING: place {place:x}h, {a:x}h = {v:x}h'); return False
        if a & 3: s.bad(f'write of {place:x}h:{a:x}h is not aligned'); return False
        if s.stopped and place not in (F1, F3): s.bad(f'write after the stop value: place {place:x}h, {a:x}h = {v:x}h'); return True
        if place in (F1, F3) and a == 4:
            fn = place >> 4; v &= 0xFFFF; old = s.cmdreg[fn]
            if s.gone: return True
            gone = old & ~v; ours = 6 & ~s.found[fn] | (4 if fn == 3 else 0)
            if v & ~6 != old & ~6 or gone and (s.began and not s.stopped or gone & ~ours): s.bad(f'command register of function {fn}: {old:x}h -> {v:x}h; bits 1 and 2 may be set, and at the end cleared again'); return True
            if s.mic: s.mic_to(s.now)
            if fn == 3: s.fn3 = True
            s.cmdreg[fn] = v; return True
        if s.low is not None and (place, a) != (BOX, 0xC000): s.bad('something written between the two halves of the time'); s.low = None
        if place == BOX:
            if a in (0xC000, 0xC008): s.settime(a, v); return True
            if a in (0x820, 0x824, 0x828, 0x82C): s.mailbox((a - 0x820) // 4, v); return True
        if place == DOOR and 0x44000 <= a <= 0x44010: s.doorbell((a - 0x44000) // 4, v); return True
        if place == SHARED: return s.shared(a, v)
        s.bad(f'forbidden write: place {place:x}h, {a:x}h = {v:x}h'); return False
    def settime(s, a, v):
        s.gone or s.decodes(BOX)
        if a == 0xC008:
            s.low = v; return
        if s.low is None: s.bad('high half of the time written first'); return
        t = v << 32 | s.low; s.low = None
        if t == START:
            if s.began: s.bad('a second start value')
            if not s.gone and not s.cmdreg[1] & 4: s.bad('start value before function 1 is a bus master')
            s.began = True; s.lastset = s.now
            if s.mark != 1: s.bad('a session is begun without a mark for later copies of fumeos')
        elif not s.began: s.bad('time or stop value before the start value')
        elif t == STOP:
            s.play_to(s.now); s.halted = dict(s.io); s.stopped = True; s.io.clear(); s.owed.clear()       # nobody knows whether the microphone ends with it: here it goes on, as long as function 3 is a bus master
            if s.mark not in (1, 5): s.bad('a session ends, but no mark says that it was begun')
        else:
            if s.offset is None: s.offset = t - s.now
            elif abs(t - s.now - s.offset) > MS: s.bad(f'the time jumps by {t - s.now - s.offset} ns')
            if s.clock not in (START,) and t < s.clock and s.clock >> 32 != ONES: s.bad('the time goes back')
            if s.now > s.grace: s.maxgap = max(s.maxgap, s.now - s.lastset)
            s.lastset = s.now
        s.clock = t
    # ---- mailbox
    def mailbox(s, k, v):
        if not s.began: s.bad('mailbox written before the start value')
        if k != len(s.push): s.bad('mailbox words out of order'); s.push = []; return
        if k == 0 and (s.open or s.inbox) and not s.gone: s.bad('mailbox message while one is open')
        s.push.append(v)
        if k < 3: return
        lo, hi, x, y = s.push; s.push = []
        if x or y: s.bad('mailbox words 3 and 4 are not 0')
        s.open = 2; s.at(s.now + 2 * MS, s.mailed, hi >> 26, (hi & 0x3FFFFFF) << 32 | lo)
    def mailed(s, kind, v):
        good = None
        if kind == 0xC:
            if v != 0x20001: s.bad(f'version {v:x}h sent')
            s.version = True; good = 0xC << 58 | s.version_t2
        elif kind in (7, 8):
            n = 0 if kind == 8 else 1; size = 24 if kind == 8 else 64
            if not s.version or n and 0 not in s.q: s.bad('mailbox: queue', n, 'registered in the wrong order')
            elif n in s.q: s.bad('queue', n, 'registered twice')
            else:
                o = s.dma('configuration block', v, 24)
                if o is not None:
                    num, count, cq, z, ring, length = struct.unpack_from('<HHHHQQ', s.mem, o)
                    if (num, count, cq, z, length) != (n, 32, 0, 0, 32 * size): s.bad('configuration block of queue', n, 'is wrong:', num, count, cq, z, length)
                    elif s.queue(n, count, size, ring, 0): good = 0xB << 58 | s.rnd.getrandbits(58)
        else: s.bad(f'mailbox message of type {kind:x}h')
        k = s.nmbox; s.nmbox += 1
        if good is None: return
        r = s.f['mbox'](k, good) if 'mbox' in s.f else None
        for d, w in [(0, good)] if r is None else r: s.at(s.t + d, s.reply, w)
    def reply(s, w): s.inbox.append(w); s.open = True
    # ---- queues
    def queue(s, n, count, size, ring, cq):
        o = s.dma(f'ring of queue {n}', ring, count * size)
        if o is None: return False
        if any(s.mem[o:o + count * size]): s.bad('ring of queue', n, 'is not zeroed') if n in (0, 2) or n > 2 else None
        for m in s.q.values():
            if m.at < o + count * size and o < m.at + m.count * m.size: s.bad(f'rings of queues {n} and {m.n} overlap')
        q = s.q[n] = Queue(); q.n, q.count, q.size, q.at, q.cq = n, count, size, o, cq; q.tail = q.w = q.r = 0; q.busy = collections.deque(); q.isc = n in (0, 2); s.registered.append(n); return True
    def doorbell(s, n, v):
        if s.gone or not s.decodes(DOOR): return
        q = s.q.get(n)
        if not q: s.bad('doorbell for unknown queue', n); return
        if v >= q.count: s.bad('doorbell of queue', n, 'out of range:', v); return
        if q.isc:
            while q.r != v:
                if q.r == q.w: s.bad('doorbell of CQ', n, 'goes past what was written'); break
                if s.mem[q.at + q.r * 24 + 22:q.at + q.r * 24 + 24] != b'\0\0': s.bad('doorbell of CQ', n, 'while the flags of element', q.r, 'are still set')
                q.r = (q.r + 1) % q.count
            return
        while q.tail != v:
            i = q.tail; q.tail = (i + 1) % q.count
            if len(q.busy) >= q.count - 1: s.bad('queue', n, 'is overfull'); return
            e = bytes(s.mem[q.at + i * q.size:q.at + (i + 1) * q.size])
            if n == 1: q.busy.append((i, 0, 0)); s.at(s.now + MS, s.order_, i, e); continue
            length, addr, x, y = struct.unpack('<QQQQ', e)
            if x or y: s.bad('queue', n, 'element', i, 'has segment fields')
            if n in s.flushed: s.bad('element offered in queue', n, 'after its flush')
            if length > 4096 or not length or n == 4 and length != 4096: s.bad('queue', n, 'element', i, 'has length', length); length = min(length, 4096)
            o = s.dma(f'buffer of queue {n}', addr, length)
            if o is None: q.busy.append((i, 0, 0)); continue
            for m in s.q.values():
                if any(b and b < o + 4096 and o < b + 4096 for _, b, _ in m.busy): s.bad('a buffer is offered in queue', n, 'which the T2 still has')
                if m.at < o + length and o < m.at + m.count * m.size: s.bad('a buffer lies over the ring of queue', m.n)
            q.busy.append((i, o, length))
            if n == 3: m = bytes(s.mem[o:o + length]); act = s.heard(m); s.at(s.now + MS, s.taken, i, o, m, act)
        if n == 4: s.at(s.now, s.deliver)
    def complete(s, n, i, count, status=0):
        fields = [s.rnd.getrandbits(64), count, n, i, status, 0x8000 | s.rnd.getrandbits(15)]; k = s.ncomp[n]; s.ncomp[n] += 1
        r = s.f['complete'](n, k, list(fields)) if 'complete' in s.f else None; cq = s.q[n].cq
        for d, f in [(0, fields)] if r is None else r: s.put(cq, f) if not d else s.at(s.t + d, s.put, cq, f)
    def put(s, cq, f):
        q = s.q.get(cq)
        if not q: return
        o = q.at + q.w * 24
        if (q.w + 1) % q.count == q.r or s.mem[o + 23] & 0x80: s.bad('CQ', cq, 'is full: the host does not keep up'); return
        s.mem[o:o + 24] = struct.pack('<QQHHHH', *f); q.w = (q.w + 1) % q.count
    def order_(s, i, e):                                # a command in SQ 1
        q = s.q[1]; q.busy.popleft(); what, = struct.unpack_from('<H', e); status = 1
        if what == 0x20:
            flags, n, z, count, cq, z2, nl, name, ring, length = struct.unpack_from('<HHHHHHH32sQQ', e, 2)
            want = {2: (0, 128, 0, 0, bytes(32), 24), 3: (3, 21, 2, 32, NAMES[3], 32), 4: (2, 21, 2, 32, NAMES[4], 32)}.get(n)
            if not want or (flags, count, cq, nl, name) != want[:5] or z or z2 or length != count * want[5]: s.bad('registration of queue', n, 'is wrong:', flags, count, cq, nl, name, length, z, z2)
            elif n in s.q or n != len(s.q): s.bad('queue', n, 'registered twice or out of order')
            elif s.queue(n, count, want[5], ring, cq): status = 0
        elif what in (0x30, 0x40):
            z, n = struct.unpack_from('<HH', e, 2); m = s.q.get(n)
            if z or any(e[6:]): s.bad(f'command {what:x}h: fields that must be 0 are not')
            if n < 2 or not m: s.bad(f'command {what:x}h for queue {n}')
            elif what == 0x40:
                if m.isc: s.bad('flush of a CQ')
                else:
                    status = 0; s.flushed.add(n)
                    while m.busy: j, _, _ = m.busy.popleft(); s.complete(n, j, 0, 2)
            else:
                if m.isc and any(k.cq == n and not k.isc for k in s.q.values()): s.bad('CQ', n, 'unregistered before its SQs')
                if m.busy or not m.isc and n not in s.flushed: s.bad('queue', n, 'unregistered without a flush, or with elements outstanding')
                del s.q[n]; status = 0
        else: s.bad(f'unknown queue command {what:x}h')
        if s.mem[q.at + i * 64:q.at + (i + 1) * 64] != e: s.bad('a command was changed before it was completed')
        s.complete(1, i, 0, status)
    # ---- messages
    def taken(s, i, o, m, act):
        q = s.q.get(3)
        if not q or not q.busy or q.busy[0][0] != i: return      # flushed meanwhile
        q.busy.popleft()
        if s.mem[o:o + len(m)] != m: s.bad('a message was changed before it was completed')
        s.complete(3, i, len(m))
        if act: act()
    def heard(s, m):                                    # checks at the doorbell; returns what to do 1 ms later
        if len(m) < 21: s.bad('message of', len(m), 'bytes'); return
        tag, kind, dev, num, status = struct.unpack_from('<4sBQII', m); s.seen[num] += 1
        if status: s.bad('message', num, 'has status', status)
        if kind == 2:
            if num != 34 or len(m) != 21 or dev: s.bad('response', num, 'of', len(m), 'bytes for device', dev); return
            if tag in s.owed:
                if s.now > s.owed.pop(tag) and 'lazy' not in s.f: s.bad('message 4 answered after more than 50 ms')
            elif tag in s.maybe: s.maybe.discard(tag)
            else: s.bad('message 34 with a tag nobody waits for:', tag)
            return
        if tag[:1] != b'S' or not tag[1:].isdigit(): s.bad('tag', tag, 'is not S and three digits')
        if tag in s.tags: s.bad('tag', tag, 'was used a moment ago')         # which one is free: they only pair answers with commands
        s.tags.append(tag)
        if kind == 3:
            if num != 100 or m[21:] != struct.pack('<II', 1, 3) or dev: s.bad('notification', num, m[21:].hex()); return
            s.boots = max(0, s.boots - 1); return s.alive_
        if kind != 1 or num not in KNOWN: s.bad('message', num, 'of kind', kind, 'is never sent'); return
        if len(m) != KNOWN[num]: s.bad('message', num, 'has', len(m), 'bytes'); return
        if not s.alive: s.bad('message', num, 'before ALIVE')
        ending = s.command and s.command[2] in (0, 2, 32) and (num == 2 or num == 32 and not any(m[21:]))      # when all goes wrong a device is stopped without waiting
        if s.command and s.now - s.command[1] < 500 * MS and not ending: s.bad('message', num, 'sent while', s.command[2], 'is unanswered')
        s.command = (tag, s.now, num)
        if num == 0 and dev == s.microphone.id:
            s.micopen = True
            if not s.sign: s.bad('START_IO of the microphone while the sign is off')
        if num in (32, 101) and dev: s.bad('message', num, 'has device', dev)
        return lambda: s.asked(tag, dev, num, m[21:])
    def alive_(s):
        s.alive += 1
        if s.f.get('noalive'): return
        if s.alive == 1: s.say(message(s.anytag(), 3, 0, 104, s.junk(8))); s.say(message(s.anytag(), 3, 0, 100, struct.pack('<II', 1, 3)))
        elif s.alive == 2: s.say(message(s.anytag(), 3, 0, 100, struct.pack('<II', 1, 3)))
    def junk(s, n): return bytes(s.rnd.getrandbits(8) for _ in range(n))
    def anytag(s): return s.junk(4)
    def say(s, m, raw=False):
        num = struct.unpack_from('<I', m, 13)[0] if len(m) >= 17 else -1; k = s.nsend[num]; r = None
        if not raw: s.nsend[num] += 1; r = s.f['send'](num, k, m) if 'send' in s.f else None
        for d, b in [(0, m)] if r is None else r: s.at(s.t + d + s.rnd.randrange(200, 900) * 1000 * (not raw), s.queued, b)
    def queued(s, m): s.out.append(m); s.deliver()
    def deliver(s):
        q = s.q.get(4)
        while q and s.out and q.busy and 4 not in s.flushed:
            m = s.out.popleft(); i, o, size = q.busy.popleft(); n = min(len(m), 4096); s.mem[o:o + n] = m[:n]; 
            if n < 4096 and s.rnd.random() < .2: s.mem[o + n:o + 4096] = (s.junk(64) * 64)[n:]      # rubbish after the message
            s.complete(4, i, len(m))
            if len(m) < 21: continue
            tag, kind, dev, num, _ = struct.unpack_from('<4sBQII', m)
            if kind == 1 and num == 4:
                if len(m) >= 29: s.owed[tag] = (s.hung[1] + 20 * MS if s.hung and s.t <= s.hung[1] else s.t) + 50 * MS
                else: s.maybe.add(tag)
            elif kind == 1: s.maybe.add(tag)
            elif kind == 3 and num == 104 and len(m) >= 29: s.boots += 1
            elif kind == 2 and s.command and s.command[0] == tag:
                if s.command[2] == 2 and dev == s.microphone.id and n >= 21 and not _: s.micopen = False
                s.command = None
    def asked(s, tag, dev, num, p):
        d = next((x for x in s.devs if x.id == dev), None); q = struct.pack; body = b''; status = 0
        if num == 101: ids = [x.id for x in s.devs]; body = q('<Q', len(ids)) + b''.join(q('<Q', i) for i in ids)
        elif num == 32:
            v, = struct.unpack('<Q', p)
            if v not in (0, 2): s.bad('SET_REMOTE_ACCESS', v)
            if s.io and (v or not s.deafto): s.bad('SET_REMOTE_ACCESS while a device runs')
            if v: s.foreign()
            k = s.naccess; s.naccess += 1
            if 'denies' in s.f and s.f['denies'](k, v): status = 5
            elif 'lies' in s.f and s.f['lies'](k, v): status = 6; s.access = v
            elif 'needsbm' in s.f and v and not s.cmdreg[3] & 4: status = 6
            else: s.access = v
            if v and status: s.denied = True
        elif not d: s.bad('message', num, 'for unknown device', dev); status = 5
        elif num in (24, 26): ids = [x.id for x in (d.ins if num == 24 else d.outs)]; body = q('<Q', len(ids)) + b''.join(q('<Q', i) for i in ids)
        elif num == 7:
            obj, el, scope, sel, n = struct.unpack('<QIIIQ', p); st = next((x for x in d.ins + d.outs if x.id == obj), None); r = None
            if el or n: s.bad('GET_PROPERTY: element', el, 'qualifier', n)
            if obj == dev: r = {(GLOB, UID): d.name, (INPT, LTNC): q('<I', d.lat[0]), (OUTP, LTNC): q('<I', d.lat[1]), (INPT, SAFT): q('<I', d.saft[0]), (OUTP, SAFT): q('<I', d.saft[1]), (OUTP, JACK): q('<I', 0)}.get((scope, sel))
            elif st: r = {(GLOB, PFT): st.fmt, (GLOB, LTNC): q('<I', st.latency)}.get((scope, sel))
            if r is None: s.bad(f'GET_PROPERTY of device {dev:x}h, object {obj:x}h, scope {scope:x}h, selector {sel:x}h: no such thing'); r = b''; status = code('who?')
            body = p[:20] + q('<Q', len(r)) + r
        elif num == 11: body = p
        elif num == 18: s.ranges(d)
        elif num == 0:
            if d not in (s.speaker, s.microphone): s.bad('START_IO of', d.name)
            if s.io: s.bad('START_IO while a device runs')
            if s.access != 2 and 'denies' in s.f: status = 6; s.refuse(d.id)    # it said so before
            elif s.access != 2: s.bad('START_IO without remote access')
            if status: pass
            elif d is s.microphone and not s.micring: s.bad('START_IO of the microphone without a ring')
            else: s.start(d)
        elif num == 2:
            if d.id not in s.io and d.id not in s.refused: s.bad('STOP_IO of a device that does not run')
            s.play_to(s.t); s.mic_to(s.t)
            if s.f.get('deaf'): s.deafto = True; return
            s.io.pop(d.id, None); s.mic = None
        m = message(tag, 2, dev, num + 1, body, status); s.say(m)
    def foreign(s):                                     # input streams in the table that are not ours
        for i in range(s.bar0[TABLE + 12] if s.bar0[TABLE + 12] <= 20 else 0):
            e = TABLE + 16 + i * DEV; n, addr, size = struct.unpack_from('<IQQ', s.bar0, e + 132)
            if (s.bar0[e + 128] or addr) and (i != s.mineat or not s.micring): s.bad('remote access is turned on while entry', i, f'of the table has the input address {addr:x}h of an earlier owner')
    runs0 = 0; state = 0                                # runs before this session; what the program said last
    denied = False                                      # it refused access: then the host may try as a bus master (20)
    deafto = fn3 = False; micring = None; halted = {}; served = 0; sign = micopen = False
    # ---- a device runs
    def refuse(s, dev): s.refused.add(dev); s.io.pop(dev, None); s.mic = None       # for a START_IO answered with a status
    def start(s, d):
        begin = s.t + 5 * MS; s.runs.append((d.name, s.t, begin, len(s.capture) // 24)); s.io[d.id] = begin; run = len(s.runs)
        if d is s.speaker: s.done = 0; s.R_ = s.R
        else: s.mic = begin; s.micdone = 0
        s.at(begin + 30 * MS, s.stamp, d, run, 0, 0)
    def stamp(s, d, run, k, host):
        if len(s.runs) != run or d.id not in s.io and not s.f.get('ghost'): return
        frames = s.R if d is s.speaker else s.micring[1] // s.micframe
        if not k: host = s.t2time(s.t) - 2 * MS
        sample = float(k * frames); r = s.f['stamp'](k, host, int(k == 0), sample) if 'stamp' in s.f else None
        for delay, h, again, x, *o in [(0, host, int(k == 0), sample)] if r is None else r:
            s.at(s.t + delay, s.queued, message(s.anytag(), 1, o[0] if o else d.id, 4, struct.pack('<QQd', h & (1 << 64) - 1, again, x)))
        step = frames * 1000000000 // 48000; s.at(s.t + step, s.stamp, d, run, k + 1, host + step)
    def where(s, t): b = s.io.get(s.speaker.id); return None if b is None else max(0, (t - b) * 48000 // 1000000000)
    def play_to(s, t):
        p = s.where(t)
        if p is None or s.gone: return
        while s.done < p:
            i = s.done % s.R; n = min(p - s.done, s.R - i); s.capture += s.bar0[s.ring + i * 24:s.ring + (i + n) * 24]; s.done += n
    def shared(s, a, v):
        if not s.decodes(SHARED): return True
        if s.ring is not None and s.ring <= a < s.ring + s.ringsize:
            if v:
                if s.speaker.id not in s.io: s.bad('a sample written while the speaker does not run')
                else:
                    f, c = divmod((a - s.ring) // 4, FCH); p = s.where(s.now)
                    if (f - p) % s.R < 480: s.bad('a sample written', (f - p) % s.R, 'frames ahead of the device')
                    if c in (2, 5): s.bad('channel', c, 'is not 0')
                if abs(v - (v >> 31 << 32)) > CAP: s.bad(f'a sample over the cap: {v:x}h')
            if s.io: s.play_to(s.now)
            struct.pack_into('<I', s.bar0, a, v); return True
        o = a - s.mine; b = s.bar0; e = s.mine
        if a == TABLE + 12:
            old, = struct.unpack_from('<I', b, a)
            if v not in (old, old & ~255 | s.entries, old & ~255 | s.mineat + 1): s.bad(f'number of devices: {old:x}h -> {v:x}h')
            if v & 255 > s.entries and s.mineat == s.entries and (b[e:e + 128] != s.microphone.name.ljust(128, b'\0') or b[e + 128] or b[e + 129]): s.bad('the number of devices was raised before the entry was ready')
        elif len(s.runs) == s.runs0 and (v == 0 if 132 <= (a - TABLE - 16) % DEV < 152 else (a - TABLE - 16) % DEV == 128 and v == struct.unpack_from('<I', b, a)[0] & ~255) and TABLE + 16 <= a < TABLE + 16 + s.entries * DEV: pass   # an earlier owner's input stream is taken out
        elif 0 <= o < 132 + 20 and s.mineat < 20:
            if o == 128 and v & 255:
                n, x, y = struct.unpack_from('<IQQ', b, e + 132)
                if v & 255 != 1 or v >> 8 & 255 or n & 255 != 1 or not x or not y or b[TABLE + 12] <= s.mineat: s.bad('input stream announced before its buffer was ready')
        else: s.bad(f'forbidden write into the shared memory: {a:x}h = {v:x}h'); return False
        if s.access: s.bad('the table was changed while remote access is on')
        struct.pack_into('<I', b, a, v); return True
    def ranges(s, d):
        if d is not s.microphone: s.bad('message 18 for', d.name)
        if s.access: s.bad('message 18 while remote access is on')
        e = s.mine; s.micring = None
        if s.bar0[TABLE + 12] <= s.mineat or not s.bar0[e + 128]: 
            if any(s.bar0[e + 132:e + 152]): s.bad('the microphone was withdrawn, but its address is still there')
            return
        n, addr, size = struct.unpack_from('<IQQ', s.bar0, e + 132); o = s.dma('ring of the microphone', addr, size, 3)
        if size % s.micframe or size < 4800 * s.micframe: s.bad('ring of the microphone has', size, 'bytes')
        elif o is not None: s.micring = (o, size); s.micused = True
    micused = False
    def mic_make(s, n):                                 # the first n frames of the signal: raw bytes, and channels 0 and 1 as heard
        while len(s.micval) < n:
            k = len(s.micval); r = s.micrnd; row = []
            for c in range(s.micch):
                x = max(-1, min(.9999, s.dc + s.level * (math.sin(k * (.0577 + .031 * c)) + .3 * r.uniform(-1, 1)) if c < 2 else r.uniform(-.9, .9)))
                if s.micfmt == 'f32': b = struct.pack('<f', x); x, = struct.unpack('<f', b)
                elif s.micfmt == 's16': i = round(x * 32767); b = struct.pack('<h', i); x = i / 32768
                elif s.micfmt == 's32': i = round(x * 2147483000); b = struct.pack('<i', i); x = i / 2147483648
                else:
                    i = round(x * 8388607); b = struct.pack('<i', i)[:3]; x = i / 8388608; j = bytes([r.getrandbits(8)])
                    b = {'s24p': b, 's24l': b + j, 's24h': j + b}[s.micfmt]
                s.micraw += b; row.append(x)
            s.micval.append(row[:2])
    def mic_to(s, t):
        if not s.mic or not s.micring or s.gone or not s.cmdreg[3] & 4: return      # no bus master: it cannot write
        p = max(0, (t - s.mic) * 48000 // 1000000000)
        if p <= s.micdone: return
        s.mic_make(p); o, size = s.micring; f = s.micframe; R = size // f
        if 'spill' in s.f: s.mem[o + size] = 1              # it goes on behind the ring
        while s.micdone < p: i = s.micdone % R; n = min(p - s.micdone, R - i); s.mem[o + i * f:o + (i + n) * f] = s.micraw[s.micdone * f:(s.micdone + n) * f]; s.micdone += n
    # ---- after a command of the test, and at the end
    def settle(s):
        if s.low is not None: s.bad('only half of the time was written')
        if s.push: s.bad('only part of a mailbox message was written')
        if s.gone or s.state == 2: return                # 2: a program's stream goes on
        if s.ring is not None and s.ring + s.ringsize <= len(s.bar0) and any(s.bar0[s.ring:s.ring + s.ringsize]) and s.touched(): s.bad('the ring of the speaker is not all zeros at the end')
        if s.io: s.bad('a device still runs')
        if s.halted: s.halted = {}
        if not s.stopped:
            for tag, t in s.owed.items():
                if t < s.now: s.bad('message 4 was never answered')
            s.owed = {k: t for k, t in s.owed.items() if t >= s.now}
            if s.micused and s.micring: s.bad('the T2 still has the ring of the microphone')
        if (s.stopped or not s.began) and not s.looking:
            for fn in (1, 3):
                want = s.found[fn] & (~4 if fn == 3 and s.stopped and s.fn3 else ~0)
                if s.cmdreg[fn] != want: s.bad(f'command register of function {fn} is {s.cmdreg[fn]:x}h at the end and not {want:x}h')
        if s.stopped and s.mark not in (2, 3, 7, 1): s.bad('after the end the mark is', s.mark)
        for off, (n, fn, _) in s.allocs.items():
            if fn == 3 and any(s.mem[off:off + n]): s.bad('microphone data left in the memory')
    def touched(s): return s.runs or s.access is not None
    def finish(s):
        s.settle(); used = sorted([(o, n) for o, (n, _, _) in s.allocs.items()] + list(s.freed.items())); at = 0
        for o, n in used + [(s.size, 0)]:
            if any(s.mem[at:o]): s.bad(f'the program wrote outside its memory, between {at:x}h and {o:x}h')
            at = o + n
        for o, n in s.freed.items():
            if s.mem[o:o + n] != b'\xA5' * n: s.bad('freed memory was written')
        return s.wrong
    def close(s): s.mem.close(); s.file.close()

def frames(capture): v = struct.unpack(f'<{len(capture) // 4}i', capture); return [v[i::6] for i in range(6)]
def judge(capture, clicks=True):
    """What is wrong with a sound as such: over the cap, tweeters, DC, clicks at the start or the end."""
    out = []; ch = frames(capture); n = len(ch[0])
    if any(ch[2]) or any(ch[5]): out.append('the tweeters are not silent')
    if ch[0] != ch[1] or ch[3] != ch[4]: out.append('the two woofers of a side differ')
    for c in (0, 3):
        x = ch[c]
        if x and max(map(abs, x)) > CAP: out.append(f'channel {c} is over the cap')
        for i in range(0, n, 2400):
            w = x[i:i + 4800]; peak = max(map(abs, w))
            if len(w) == 4800 and abs(sum(w)) / 4800 > 20 + peak * .02: out.append(f'channel {c} has DC near frame {i}: {sum(w) / 4800:.0f}, peak {peak}'); break
        if clicks:                                      # from or to 1 ms of zeros the first step must be a small one
            quiet = 48; last = 0
            for i, v in enumerate(x):
                if v:
                    if quiet >= 48 and abs(v) > 3600: out.append(f'channel {c} clicks at frame {i}: 0 -> {v}')
                    quiet = 0; last = v
                else:
                    quiet += 1
                    if quiet == 48 and i >= 48 and abs(last) > 3600: out.append(f'channel {c} clicks at frame {i - 47}: {last} -> 0')
    return out

class Result: pass
class Crash(Exception): pass
class Program:
    """The test program in its own process, as section 12.2 and 12.3 have it."""
    def __init__(s, argv, sim, patience=120):
        s.sim, s.patience = sim, patience; hi = lambda fd: fcntl.fcntl(fd, fcntl.F_DUPFD_CLOEXEC, 20)
        pipes = [os.pipe() for _ in range(4)]; (ri, wi), (ro, wo), (rq, wq), (ra, wa) = [(hi(a), hi(b)) for a, b in pipes]
        for a, b in pipes: os.close(a); os.close(b)
        f = hi(sim.file.fileno()); D = os.POSIX_SPAWN_DUP2
        s.pid = os.posix_spawnp(argv[0], argv, os.environ, file_actions=[(D, ri, 0), (D, wo, 1), (D, wq, 3), (D, ra, 4), (D, f, 5)])
        for x in (ri, wo, wq, ra, f): os.close(x)
        s.i, s.o, s.q, s.a = wi, ro, rq, wa; os.set_blocking(wi, False); s.dead = None
    def fail(s, why):
        if s.dead is None: s.dead = s.end(True)
        raise Crash(f'{why} (exit {s.dead})')
    def end(s, kill=False):
        for x in ('i', 'a', 'q', 'o'):
            if getattr(s, x) is not None: os.close(getattr(s, x)); setattr(s, x, None)
        for _ in range(100):
            p, st = os.waitpid(s.pid, os.WNOHANG)
            if p: return os.waitstatus_to_exitcode(st)
            time.sleep(.01)
        os.kill(s.pid, signal.SIGKILL); os.waitpid(s.pid, 0); return 'killed'
    def pump(s, send, want):                            # serve requests until `want` bytes of output are there
        out = b''; left = memoryview(send); last = time.time(); begin = s.sim.now
        while len(out) < want or left:
            r, w, _ = select.select([s.q, s.o], [s.i] if left else [], [], 5)
            if s.q in r:
                m = os.read(s.q, 16)
                while m and len(m) < 16:
                    x = os.read(s.q, 16 - len(m))
                    if not x: break
                    m += x
                if len(m) < 16: s.fail('the program ended')
                last = time.time(); a = s.sim.request(m)
                try: os.write(s.a, a)
                except BrokenPipeError: s.fail('the program ended')
                if s.sim.now - begin > 300000 * MS: s.fail('one command took more than 300 simulated seconds')
                continue
            if w:
                try: left = left[os.write(s.i, left):]; last = time.time()
                except BlockingIOError: pass
                except BrokenPipeError: s.fail('the program ended')
            if s.o in r:
                x = os.read(s.o, want - len(out)) if want > len(out) else b''
                if not x: s.fail('the program ended')
                out += x; last = time.time()
            if time.time() - last > s.patience: s.fail(f'nothing happened for {s.patience} s')
        return out
    def cmd(s, op, a=0, c=0, data=b''):
        s.sim.looking = op == 1; h = s.pump(struct.pack('<IIII', op, a, len(data), c) + data, 32); r = Result()
        r.cf, r.rax, r.err, r.st, t, d, r.lost, z = struct.unpack('<8I', h); r.op = op
        r.text = s.pump(b'', t).decode('latin-1'); r.data = s.pump(b'', d); s.sim.looking = False; s.sim.state = r.st; s.sim.settle(); return r

# ---- a small driver, written from the document, so that the simulator and test/sound.py can be tried without the real one
class End(Exception): pass          # the session is over
class Soft(Exception): pass         # only this call failed
def bfilter(x, sections):
    for b0, b1, a1, a2 in sections:
        x1 = x2 = y1 = y2 = 0.0; out = []
        for v in x: y = b0 * v + b1 * x1 + b0 * x2 - a1 * y1 - a2 * y2; x2, x1, y2, y1 = x1, v, y1, y; out.append(y)
        x = out
    return x
HP300 = ((0.964626231869, -1.929252463739, -1.928508485083, 0.929996442395), (0.984818524786, -1.969637049571, -1.968877497386, 0.970396601757))
HP80 = ((0.992622542756, -1.985245085512, -1.985190657896, 0.985299513128),)
def fade(i, n, k=0, m=0): return min(1.0, (i + k) / 960, (n - 1 - i + m) / 960)
def sound(data, n=None, k=0, m=0):                           # what the speaker should get: left and right
    v = struct.unpack(f'<{len(data) // 2}h', data); n = len(data) // 4 if n is None else n
    return [[max(-CAP, min(CAP, round(y * 6554 / 256 * fade(i, n, k, m)))) for i, y in enumerate(bfilter(v[c::2][:n], HP300))] for c in (0, 1)]

class Model:
    def __init__(s, sim, mistake=''):
        s.sim, s.oops, s.n = sim, mistake, 0; s.st = 0; s.err = 0; s.text = ''; s.box = b''; s.began = False; s.dirty = False; s.last = 0; s.micseg = None; s.keep = b''; s.io = None
        s.mem = sim.mem; s.rq(HELLO, 0, 1)
    def rq(s, op, place=0, a=0, b=0):
        r = s.sim.request(struct.pack('<BBHIII', op, place, s.n, a, b, 0)); o, bad, n, c, d = struct.unpack('<BBHIQ', r); assert (o, n) == (op, s.n); s.n = s.n + 1 & 0xFFFF; return bad, c, d
    def rd(s, p, a): return s.rq(RD, p, a)[1]
    def wr(s, p, a, v): s.rq(WR, p, a, v & ONES)
    def now(s): return s.rq(NOW)[2]
    def stall(s, us): s.rq(STALL, 0, us)
    def settime(s, v): s.wr(BOX, 0xC008, v & ONES); s.wr(BOX, 0xC000, v >> 32)
    def cmd(s, op, a=0, c=0, data=b''):
        s.sim.looking = op == 1; r = Result(); s.text = ''; r.cf = r.rax = r.lost = 0; r.data = b''
        if op in (1, 2, 3, 4): s.err = 0
        try:
            if op == 1 and s.st: raise Soft(5)
            if op == 1: r.rax = s.look()
            elif op == 2: s.up()
            elif op == 3: r.rax = s.play(data, a)
            elif op == 4: r.rax, r.data = s.rec(a, c)
            elif op == 5:
                for _ in range(a): s.stall(c); s.poll()
                r.rax = s.st
            elif op == 6: s.off()
            elif op == 7: r.data = s.keep
            elif op in (8, 9): s.err = 21; r.cf = 1; raise End(21) if s.st in (1, 2, 3) else Soft(21)
        except Soft as e: r.cf = 1; s.err = s.err or e.args[0]
        except End as e:
            r.cf = 1; s.err = s.err or e.args[0]
            if s.dirty: s.clear()
            if s.micseg: o, n, _ = s.micseg; 
            if (s.io or s.halting) and s.err not in (7, 10) and s.oops != 'nostop':
                dev, s.io = s.io, None
                for a in ((dev, 2), (0, 32, bytes(8)))[not dev:]:
                    try: s.ask(*a)
                    except (Soft, End): continue
                    if a[1] == 2 and '<mic on>' in s.text and '<mic off>' not in s.text: s.sign(0)
            if s.began: s.finish()
            s.rq(MARK, 0, 7 if '<mic on>' in s.text and '<mic off>' not in s.text else 3)
            if s.micseg: s.mem[o:o + n] = bytes(n)
            s.st = 5
        r.err, r.st, r.text, r.op = s.err, s.st, s.text, op; s.sim.looking = False; s.sim.settle(); return r
    def finish(s):
        s.settime(STOP); s.began = False
        for f, c in ((F1, s.c1), (F3, s.c3 and s.c3 & ~4 if s.c3 is not None else None)):
            if c is None or s.oops == 'master': continue
            v = s.rd(f, 4) & 0xFFFF
            if v not in (0xFFFF, v & (c | ~6)): s.wr(f, 4, v & (c | ~6))
    # look
    def look(s):
        def verdict(v, why): s.text += why; s.err = (0, 3, 4, 2)[v]; return v
        i = [s.rd(p, 0) for p in (C0, F1, F3)]
        if i != [0x2005106B, 0x1801106B, 0x1803106B] or any(s.rd(p, a) & ~15 == 0 for p in (F1, F3) for a in (0x10, 0x18, 0x20)): return verdict(3, 'none')
        who = s.rq(WHO)[2]; cmd = s.rd(F1, 4); p = s.rd(F1, 0x34) & 0xFC; d0 = False
        for _ in range(48):
            if p < 0x40: break
            v = s.rd(F1, p)
            if v & 255 == 1: d0 = s.rd(F1, p + 4) & 3 == 0
            p = v >> 8 & 0xFC
        if who & 19: return verdict(1, 'busy')
        times = []
        if cmd & 2 and d0:
            if s.rd(BOX, 0x108) >> 20 & 15: return verdict(1, 'a reply waits')
            if s.oops == 'pops': s.rd(BOX, 0x810)
            if s.oops == 'writes': s.wr(BOX, 0xC008, 0)
            for k in range(4):
                if k: s.stall(300000)
                times.append((s.rd(BOX, 0xC000), s.rd(BOX, 0xC008)))
            if len(set(times)) > 1 or times[0] in ((ONES, ONES - 3), (ONES, ONES - 2)): return verdict(1, 'time in use')
        if s.rq(MARK)[2] & 1 or not d0 or not s.rd(C0, 4) & 4 or who & 8 or not who & 4: return verdict(2, 'unknown')
        if times and times[0] not in ((0, 0), (ONES, ONES - 1)): return verdict(2, 'odd time')
        return verdict(0, 'free')
    # transport
    def tick(s):
        t = s.now()
        if s.began and t - s.last >= 100 * MS and s.oops != 'notime': s.rd(BOX, 0xC008); s.settime(t); s.last = t
        return t
    def mail(s, kind, v):
        w = kind << 58 | v; order = (0, 1, 2, 3) if s.oops != 'words' else (1, 0, 2, 3)
        for k in order: s.wr(BOX, 0x820 + 4 * k, (w & ONES, w >> 32, 0, 0)[k])
        t = s.now()
        while True:
            n = s.rd(BOX, 0x108) >> 20 & 15
            if n: break
            if s.tick() - t > 1000 * MS: raise End(7)
            s.stall(100)
        for _ in range(n): r = [s.rd(BOX, 0x810 + 4 * k) for k in range(4)]
        return r[1] >> 26, (r[1] & 0x3FFFFFF) << 32 | r[0]
    def reap(s, n):
        cq = s.cq[n]; done = 0
        while True:
            o = cq[1] + cq[2] * 24; _, count, sq, i, status, flags = struct.unpack_from('<QQHHHH', s.mem, o)
            if not flags & 0x8000: break
            if s.oops != 'flags': s.mem[o + 22:o + 24] = b'\0\0'
            else: s.mem[o + 23] = 1
            cq[2] = (cq[2] + 1) % cq[0]; done = 1; q = s.sq.get(sq)
            if not q or q[2] == q[3] or i != q[2] or (sq == 1) != (n == 0): raise End(10)
            q[2] = (i + 1) % q[0]
            if sq == 1: s.answer = status
            elif status == 2 and s.st == 9: pass
            elif status: raise End(9)
            elif sq == 4:
                if count > 4096: raise End(14)
                s.inq.append((bytes(s.mem[s.bufin(i):s.bufin(i) + count])))
                s.offer(1)
        if done: s.wr(DOOR, 0x44000 + 4 * n, cq[2] if s.oops != 'range' else 1000)
    def bufin(s, i): return s.o + (26 + i % 20) * 4096
    def offer(s, n):
        q = s.sq[4]
        for _ in range(n):
            i = q[3]; j = s.nextin; s.nextin = (j + 1) % 20; s.where = getattr(s, 'where', {}); s.where[i] = j
            struct.pack_into('<QQQQ', s.mem, q[1] + i * 32, 4096, s.b + (26 + j) * 4096, 0, 0); q[3] = (i + 1) % q[0]
        s.wr(DOOR, 0x44010, q[3])
    def bufin(s, i): return s.o + (26 + s.where[i]) * 4096
    def command(s, b):
        q = s.sq[1]; o = q[1] + q[3] * 64; s.mem[o:o + 64] = b.ljust(64, b'\0'); q[3] = (q[3] + 1) % q[0]; s.answer = None; s.wr(DOOR, 0x44004, q[3]); t = s.now()
        while s.answer is None:
            s.stall(200); s.reap(0)
            if s.tick() - t > 5000 * MS or s.now() > s.limit: raise End(9)
        if s.answer: raise End(9)
    def post(s, m):
        q = s.sq[3]; t = s.now()
        while (q[3] + 1) % q[0] == q[2]:
            s.stall(200); s.reap(2)
            if s.tick() - t > 500 * MS: raise End(12)
        j = s.nextout; s.nextout = (j + 1) % 20; o = s.o + (6 + j) * 4096; s.mem[o:o + len(m)] = m
        bus = s.b + (6 + j) * 4096
        if s.oops == 'dma': bus += 1 << 20
        struct.pack_into('<QQQQ', s.mem, q[1] + q[3] * 32, len(m) if s.oops != 'length' else 5000, bus, 0, 0); q[3] = (q[3] + 1) % q[0]; s.wr(DOOR, 0x4400C, q[3])
    def newtag(s): t = b'S%03d' % s.tag; s.tag = (s.tag + 1) % 1000; return t
    def poll(s):
        if s.st not in (1, 2, 3, 9): return
        s.tick(); s.reap(2); got = []
        while s.inq:
            m = s.inq.pop(0)
            if len(m) < 21:
                if s.st == 9: continue
                raise End(14)
            tag, kind, dev, num, status = struct.unpack_from('<4sBQII', m)
            if kind == 1 and num == 4:
                if s.oops != 'noanswer': s.post(message(tag if s.oops != 'tag' else b'S000', 2, 0, 34))
                if len(m) >= 45: s.stamped(dev, *struct.unpack_from('<QQd', m, 21))
            elif kind == 3 and num == 104 and len(m) >= 29: s.post(message(s.newtag(), 3, 0, 100, struct.pack('<II', 1, 3)))
            elif kind == 3 and num == 100: s.alive = True
            elif kind == 3 and num == 13 and len(m) >= 41 and dev == s.using and m[37:41] == struct.pack('<I', PFT): s.changed = True
            elif kind == 2: got.append(m)
        for m in got:
            if m[:4] == s.want: s.got = m
    def ask(s, dev, num, p=b'', ok=False):
        s.want = s.newtag(); s.got = None; s.post(message(s.want, 1, dev, num, p)); t = s.now()
        while s.got is None:
            s.stall(500); s.poll()
            if s.now() - t > 500 * MS: s.want = None; raise End(12)
        s.want = None; _, _, _, n, status = struct.unpack_from('<4sBQII', s.got)
        if n != num + 1: raise End(14)
        if status:
            if ok: return None
            if ok is None: return s.got[21:]
            raise Soft(13)
        return s.got[21:]
    def prop(s, dev, obj, scope, sel):
        r = s.ask(dev, 7, struct.pack('<QIIIQ', obj, 0, scope, sel, 0), None)
        if r is None: return None
        if len(r) < 28: return None
        n, = struct.unpack_from('<Q', r, 20)
        if n > len(r) - 28: return None
        return r[28:28 + n]
    def number(s, *a): r = s.prop(*a); return struct.unpack('<I', r)[0] if r and len(r) == 4 else 0
    def ids(s, dev, num):
        r = s.ask(dev, num, b'', None)                  # a status is no reason to give up; a senseless list: None
        if len(r) < 8: return None
        n, = struct.unpack_from('<Q', r)
        if n > (len(r) - 8) // 8: return None
        return list(struct.unpack_from(f'<{n}Q', r, 8))
    # up
    def up(s):
        if s.st: raise Soft(5)
        if s.look(): raise Soft(s.err)
        bad, s.o, s.b = s.rq(ALLOC, 1, 46 * 4096)
        if bad: raise Soft(6)
        if s.b + 46 * 4096 > 1 << 32: s.rq(FREE, 0, s.o); raise Soft(6)
        c = s.c1 = s.rd(F1, 4) & 0xFFFF; s.c3 = None; s.wr(F1, 4, c | 6)
        if not c & 2 and s.look(): s.wr(F1, 4, c); s.rq(FREE, 0, s.o); raise Soft(s.err)
        s.st = 1; s.tag = 1; s.rq(MARK, 0, 1); s.inq = []; s.alive = False; s.want = None; s.nextin = s.nextout = 0; s.stamped = lambda *a: None
        s.cq = {0: [32, s.o + 4096, 0], 2: [128, s.o + 3 * 4096, 0]}; s.sq = {1: [32, s.o + 2 * 4096, 0, 0]}
        s.rd(BOX, 0xC000); s.began = True
        if s.oops != 'nostart': s.settime(START)
        s.last = 0; s.tick(); k, v = s.mail(0xC, 0x20001)
        if k != 0xC: raise End(7)
        if v != 0x20001: raise End(8)
        for kind, n, size in ((8, 0, 24), (7, 1, 64)) if s.oops != 'order' else ((7, 1, 64), (8, 0, 24)):
            struct.pack_into('<HHHHQQ', s.mem, s.o, n, 32, 0, 0, s.b + (1 + n) * 4096, 32 * size)
            if s.mail(kind, s.b)[0] != 0xB: raise End(7)
        reg = lambda n, count, flags, name, page, size: s.command(struct.pack('<HHHHHHHH32sQQ', 0x20, flags, n, 0, count, 2 if n > 2 else 0, 0, len(name), name, s.b + page * 4096, count * size))
        reg(2, 128, 0, b'', 3, 24)
        for n in (3, 4): s.sq[n] = [21, s.o + (1 + n) * 4096, 0, 0]; reg(n, 21, 3 if n == 3 else 2, NAMES[n], 1 + n, 32)
        s.offer(20); s.c3 = s.rd(F3, 4) & 0xFFFF; s.wr(F3, 4, s.c3 | 6 if s.oops != 'command' else 0x146)
        s.post(message(s.newtag(), 3, 0, 100, struct.pack('<II', 1, 3))); t = s.now()
        while not s.alive:
            s.stall(500); s.poll()
            if s.now() - t > 500 * MS: raise End(11)
        s.devs = {}
        try:
            ds = s.ids(0, 101)
            if ds is None: raise End(14)
            for d in ds[:20]:
                name = s.prop(d, d, GLOB, UID)
                if not name or len(name) > 128: continue
                name = name.split(b'\0')[0]
                if not name: continue
                lat = [s.number(d, d, x, LTNC) for x in (INPT, OUTP)]; [s.number(d, d, x, SAFT) for x in (INPT, OUTP)]
                st = [None if l is None else [(i, s.prop(d, i, GLOB, PFT), s.number(d, i, GLOB, LTNC)) for i in l] for l in (s.ids(d, 24), s.ids(d, 26))]
                if None in st: continue
                s.devs.setdefault(name, (d, lat, st)); s.text += name.decode('latin-1') + '\n'
            v = [s.rd(WORDS, 0xC000 + 4 * k) for k in range(3)]
            if v[0] < 3 or v[1] != 0x19870423 or v[2] & 3 or v[2] + TSIZE > 4 << 20: raise ValueError
            s.t = v[2]; w = lambda a: s.rd(SHARED, s.t + a); q = lambda a: w(a) | w(a + 4) << 32
            if w(4) != 0x19870423: raise ValueError
            s.count = w(12) & 255; s.tab = {}
            if s.count > 20: raise ValueError
            old = [e for e in range(16, 16 + s.count * DEV, DEV) if w(e + 128) & 255 or any(w(e + 132 + k) for k in range(0, 20, 4))]
            if old and s.oops != 'stale':
                s.access(0)
                for e in old:
                    s.wr(SHARED, s.t + e + 128, w(e + 128) & ~255)
                    for k in range(0, 20, 4): s.wr(SHARED, s.t + e + 132 + k, 0)
            for d in range(s.count):
                e = 16 + d * DEV; raw = struct.pack('<32I', *(w(e + 4 * i) for i in range(32)))
                for name in s.devs:
                    if name and raw.startswith(name) and (len(name) == 128 or not (raw[len(name)] == 32 or chr(raw[len(name)]).isascii() and chr(raw[len(name)]).isalnum())): s.tab[name] = (e, w(e + 128) >> 8 & 255, w(e + OUTS) & 255, q(e + OUTS + 4), q(e + OUTS + 12))
            s.speaker()
        except ValueError: s.fine = False; s.why = 14   # a senseless table: up, but without sound
        except Soft: raise End(13)
        try:
            if s.fine: s.R = s.size // 24; s.clear()
            if s.why != 14: s.ask(0, 32, struct.pack('<Q', 2))
        except Soft: raise End(13)
    def speaker(s):
        s.fine = False; s.why = 15; d, t = s.devs.get(b'Speaker'), s.tab.get(b'Speaker')
        if not d or not t: return
        s.why = 16
        if len(d[2][1]) != 1: return
        f = d[2][1][0][1]; e, streams, buffers, s.ring, s.size = t; s.dev, s.lat = d[0], d[1][1] + d[2][1][0][2]
        if s.oops == 'anyformat': s.fine = True; return
        if f is None or f[:36] not in (pcm(ch=6)[:36], pcm(ch=6, flags=68)[:36]) or streams != 1 or buffers != 1: return
        if s.size % 24 or not 14400 <= s.size // 24 <= 65536 or s.ring & 3 or s.ring + s.size > 4 << 20 or s.ring < s.t + TSIZE and s.ring + s.size > s.t: return
        s.fine = True
    def fresh(s, name, way):                            # the format again, just before use; and stop if it changes
        d, lat, st = s.devs[name]; i, _, l = st[way][0]; s.changed = False; s.using = d; st[way][0] = (i, s.prop(d, i, GLOB, PFT), l)
    why = 0; using = None; changed = False; limit = 1 << 63; halting = False
    def clear(s, a=0, b=None):
        for f in range(a, s.R if b is None else b):
            for c in range(6): s.wr(SHARED, s.ring + (f % s.R) * 24 + c * 4, 0)
        if b is None: s.dirty = False
    # a device runs
    def clock(s, dev, t0, R):
        s.P0 = None; s.fault = 0; s.lastsample = None; s.late = lambda p: False
        def stamped(d, host, again, x):
            t = s.now()
            if d != dev or x != x or x in (math.inf, -math.inf) or x < 0 or x != int(x) or x > 1 << 52: return
            if host < t0 and t - t0 < R * 21000: return
            if host > t or t - host > R * 1000000000 // 48000: host = t
            if s.P0 is None: s.base = int(x) // R * R; s.P0 = (host, x)
            else:
                old = s.P(t); s.P0 = (host, x)
                if s.late(old): s.fault = s.fault or 18
                elif again and s.lastsample or x < s.lastsample or abs(s.P(t) - old) > 1920: s.fault = s.fault or 19
            s.lastsample = x
        s.stamped = stamped
    def P(s, t): return int(s.P0[1]) + (t - s.P0[0]) * 48000 // 1000000000 - s.base
    def begin(s, dev, R):
        t0 = s.now(); s.clock(dev, t0, R); s.io = dev
        try: s.ask(dev, 0)
        except Soft: s.end(dev); raise                  # nobody knows whether it runs all the same
        t = s.now()
        while s.P0 is None:
            s.stall(1000); s.poll()
            if s.now() - t > 500 * MS: s.end(dev); raise Soft(17)
    def end(s, dev):
        s.io = None; s.halting = True
        try: s.ask(dev, 2)
        except Soft: raise End(13)
        s.halting = False
        s.stamped = lambda *a: None; s.st = 1; s.io = None
    def play(s, data, esc):
        n = len(data) // 4
        if s.st != 1: raise Soft(5)
        if not 1 <= n <= 480000: raise Soft(20)
        if not s.fine: raise Soft(s.why)
        s.fresh(b'Speaker', 1); s.speaker()
        if not s.fine: raise Soft(s.why)
        s.st = 2
        try: s.begin(s.dev, s.R)
        except Soft: s.st = 1; raise
        L, Rt = (bfilter(struct.unpack(f'<{2 * n}h', data)[c::2], HP300) for c in (0, 1)); W = Z = first = s.P(s.now()) + 2880 + 1440; polls = 0; why = 0; s.dirty = True
        if s.oops == 'early': W = Z = first = W - 3600
        s.late = lambda p: p + 2880 >= W and W - first < n and s.oops != 'early'
        while True:
            polls += 1; s.poll(); hi = s.P(s.now()) + 2880; lo = hi - 3360
            if esc and polls == esc: n = min(n, W - first + 960) if n - (W - first) > 960 else n
            if s.changed: why = 16; break
            if s.fault: why = s.fault; break
            if hi >= W and W - first < n and s.oops != 'early': why = 18; break
            while W - first < n and W < hi + 4800 and W < lo + s.R - 2080:
                i = W - first; g = fade(i, n) if s.oops != 'nofade' else 1.0; v = [max(-CAP, min(CAP, round(x[i] * 6554 / 256 * g))) for x in (L, Rt)]
                if s.oops == 'cap': v[0] = CAP + 1
                if s.oops == 'dc': v = [x + 30000 for x in v]
                for c in range(6): s.wr(SHARED, s.ring + (W % s.R) * 24 + c * 4, v[c // 3] if c not in (2, 5) or s.oops == 'tweeter' else 0)
                W += 1
            z = min(W, lo)
            if z > Z and s.oops != 'nozero': s.clear(Z, z); Z = z
            if W - first >= n and lo > W + s.lat: break
            s.stall(2000)
        if why and s.oops != 'nozero': s.clear(Z, W); Z = W
        s.end(s.dev)
        if s.oops != 'nozero': s.clear(Z, W); s.dirty = False
        if why: raise Soft(why)
        return n
    def rec(s, n, esc):
        if s.st != 1: raise Soft(5)
        if not 1 <= n <= 240000: raise Soft(20)
        m = s.devs.get(b'Digital Mic')
        if s.why == 14: raise Soft(14)
        if not m: raise Soft(15)
        if not m[2][0]: raise Soft(16)
        s.fresh(b'Digital Mic', 0); m = s.devs[b'Digital Mic']
        dev, lat, st = m; rate, tag, flags, size, fpp, frame, ch, bits, _ = struct.unpack('<dIIIIIIII', st[0][0][1]); flags &= ~(64 | 8 if bits != 24 or frame == 4 * ch else 64)
        kind = {(4, 1, 32): 'f32', (2, 4, 16): 's16', (4, 4, 32): 's32', (3, 12, 24): 's24p', (4, 4, 24): 's24l', (4, 20, 24): 's24h'}.get((frame // max(1, ch), flags, bits))
        if rate != 48000 or tag != LPCM or fpp != 1 or size != frame or not 1 <= ch <= 8 or frame % ch or not kind: raise Soft(16)
        if s.micseg and s.micseg[1] != 16640 * frame: raise Soft(16)
        if s.count >= 20 or lat[0] + st[0][0][2] > 8000: raise Soft(14)
        s.access(0)
        if not s.micseg:
            bad, o, b = s.rq(ALLOC, 3, 16640 * frame)
            if bad: s.access(2); raise Soft(6)
            if b + 16640 * frame > 1 << 32: s.rq(FREE, 0, o); s.access(2); raise Soft(6)
            s.micseg = (o, 16640 * frame, b)
        o, total, bus = s.micseg; R = 16640; e = 16 + s.count * DEV if b'Digital Mic' not in s.tab else s.tab[b'Digital Mic'][0]; s.tab[b'Digital Mic'] = (e,); T = s.t; w = lambda a, v: s.wr(SHARED, T + e + a, v)
        if s.oops == 'afterfree': s.rq(FREE, 0, o)
        name = struct.unpack('<32I', b'Digital Mic'.ljust(128, b'\0'))
        for i, v in enumerate(name): w(4 * i, v)
        w(128, 0); s.wr(SHARED, T + 12, s.rd(SHARED, T + 12) & ~255 | max(s.count, (e - 16) // DEV + 1))
        for a, v in ((136, bus), (140, 0), (144, total), (148, 0), (132, 1), (128, 1)): w(a, v)
        s.rd(SHARED, T + e + 128); s.st = 3; out = []; why = 0; polls = 0; got = 0; at = 0; back = lat[0] + st[0][0][2]
        try:
            s.ask(dev, 18); s.access(2); s.sign(1)
            s.begin(dev, R); s.late = lambda p: p - at > R - 3360
            while got < n:
                s.poll(); polls += 1; lo = s.P(s.now()) - 480 - back
                if esc and polls >= esc: break
                if s.changed: why = 16; break
                if s.fault: why = s.fault; break
                if s.late(s.P(s.now())): why = 18; break
                while at < lo and got < n:
                    p = o + at % R * frame; b = s.mem[p:p + frame]; s.mem[p:p + frame] = bytes(frame); at += 1; got += 1; x = []
                    for c in range(min(2, ch)):
                        q = b[c * frame // ch:(c + 1) * frame // ch]; x.append(struct.unpack('<f', q)[0] if kind == 'f32' else int.from_bytes(q[:3] if kind == 's24l' else q[1:] if kind == 's24h' else q, 'little', signed=True) / {'s16': 32768, 's32': 1 << 31}.get(kind, 1 << 23))
                    out.append(sum(x) / len(x))
                s.stall(2000)
            s.end(dev); s.sign(0)
        except Soft as x:
            why = why or x.args[0]
            if '<mic on>' in s.text: s.sign(0)
        s.st = 1; s.access(0)
        for a in (128, 132, 136, 140, 144, 148): w(a, 0)
        s.ask(dev, 18); s.access(2)
        if s.oops != 'nowipe': s.mem[o:o + total] = bytes(total)
        if why: raise Soft(why)
        y = bfilter(out, HP80); pk = max([abs(v) for v in y] or [0]); rms = math.sqrt(sum(v * v for v in y) / max(1, len(y)))
        z = [max(-32768, min(32767, round(v * 32 * 32768))) for v in y]
        return got, b''.join(struct.pack('<hh', v, v) for v in z) + struct.pack('<II', round(pk * (1 << 23)), round(rms * (1 << 23)))
    def sign(s, on): s.oops == 'nosign' or s.rq(SIGN, 0, on); s.text += '<mic on>' if on else '<mic off>'
    def access(s, v): s.ask(0, 32, struct.pack('<Q', v))
    def off(s):
        if s.st != 1: s.st = 4 if s.st == 0 else s.st; return
        s.limit = s.now() + 3000 * MS; s.access(0); s.st = 9
        for n in (3, 4):
            offer = s.offer; s.offer = lambda k: None; s.command(struct.pack('<HHH', 0x40, 0, n)); t = s.now()
            while s.sq[n][2] != s.sq[n][3]:
                s.stall(500); s.poll()
                if s.now() - t > 5000 * MS or s.now() > s.limit: raise End(9)
        for n in (3, 4, 2) if s.oops != 'cqfirst' else (2, 3, 4): s.command(struct.pack('<HHH', 0x30, 0, n))
        s.finish(); s.rq(MARK, 0, 2); s.st = 4

def tone(n, level=3277, hz=2000): return b''.join(struct.pack('<hh', round(level * math.sin(2 * math.pi * hz * i / 48000)), 0) for i in range(n))

RELAY = '''
import mmap, os, struct, sys
m = None; n = 0
def rq(op, place=0, a=0, b=0):
    global n; os.write(3, struct.pack('<BBHIII', op, place, n, a, b, 0)); r = b''
    while len(r) < 16:
        x = os.read(4, 16 - len(r))
        if not x: os._exit(3)
        r += x
    o, bad, k, c, d = struct.unpack('<BBHIQ', r)
    if (o, k) != (op, n): os._exit(4)
    n = n + 1 & 0xFFFF; return bad, c, d
m = mmap.mmap(5, rq(1, 0, 1)[2])
while True:
    h = sys.stdin.buffer.read(16)
    if len(h) < 16: sys.exit(0)
    op, a, b, c = struct.unpack('<IIII', h); d = sys.stdin.buffer.read(b)
    if op == 9: os._exit(7)
    v = rq(2, 0x10, 0)[1]; _, o, bus = rq(4, 1, 5000); m[o:o + 4] = b'mine'; rq(5, 0, o); t = rq(7)[2]; rq(6, 0, 1000); t = rq(7)[2] - t; text = b'hello'
    sys.stdout.buffer.write(struct.pack('<8I', 1, v, len(d), t, len(text), len(d), 0, 0) + text + d); sys.stdout.buffer.flush()
'''
def selftest():
    bad = 0
    def check(what, ok, more=''):
        nonlocal bad
        if not ok: bad += 1; print('FAIL', what, more)
    def session(mistake='', play=True, rec=False, off=True, **f):
        sim = Sim(**f); m = Model(sim, mistake); r = [m.cmd(1)]; r.append(m.cmd(2)); data = tone(6000)
        if play: r.append(m.cmd(3, data=data))
        if rec: r.append(m.cmd(4, 6000))
        if off: r.append(m.cmd(6))
        return sim, r, data
    sim, r, data = session(rec=True); check('a good driver', not sim.finish() and not any(x.cf for x in r), (sim.wrong, [(x.op, x.err) for x in r]))
    ch = frames(sim.capture); i = next((k for k, v in enumerate(ch[0]) if v), 0); want = sound(data)[0]; j = next(k for k, v in enumerate(want) if v)
    check('what the speaker played', list(ch[0][i:i + 5000]) == want[j:j + 5000] and not any(ch[3]) and not judge(sim.capture), judge(sim.capture)); check('stopped', sim.stopped and sorted(sim.q) == [0, 1], sorted(sim.q)); sim.close()
    for mistake, words in {'pops': 'takes a reply', 'writes': 'WRITE WHILE LOOKING', 'nostart': 'before the start value', 'words': 'out of order', 'order': 'wrong order', 'range': 'out of range', 'flags': 'still set', 'dma': 'not allocated',
                           'length': 'has length 5000', 'command': 'command register', 'noanswer': 'never answered|not answered|after more than', 'tag': 'nobody waits', 'early': 'ahead of the device', 'cap': 'over the cap', 'tweeter': 'is not 0', 'notime': 'older than 200',
                           'nozero': 'not all zeros', 'cqfirst': 'before its SQs', 'afterfree': 'not allocated', 'nowipe': 'microphone data', 'nosign': 'while the sign is off', 'master': 'at the end and not', 'stale': 'of an earlier owner'}.items():
        old = dict(after=lambda s: struct.pack_into('<IIQQ', s.bar0, TABLE + 144, 1, 1, 0x7ABCD000, 4096)) if mistake == 'stale' else {}
        try: sim, r, _ = session(mistake, rec=mistake in ('afterfree', 'nowipe', 'nosign'), **old)
        except (struct.error, TypeError, KeyError, IndexError) as e: check('mistake ' + mistake, False, repr(e)); continue
        sim.finish(); check('mistake ' + mistake, any(w in x for w in words.split('|') for x in sim.wrong), sim.wrong[:4]); sim.close()
    for mistake, words in (('nofade', 'clicks'), ('dc', 'DC')):
        sim = Sim(); m = Model(sim, mistake); m.cmd(2); m.cmd(3, data=b''.join(struct.pack('<hh', *[round(3277 * math.cos(i / 4))] * 2) for i in range(12000))); j = judge(sim.capture); check('judge: ' + mistake, any(words in x for x in j), j); sim.close()
    # direct requests, no driver
    def direct(*rq):
        s = Sim(); n = 0
        for op, place, a, b in rq: s.request(struct.pack('<BBHIII', op, place, n, a, b, 0)); n += 1
        w = s.wrong; s.close(); return ' '.join(w)
    for words, *rq in (('forbidden read of configuration', (RD, C0, 8, 0)), ('forbidden write', (WR, C0, 4, 6)), ('forbidden read', (RD, 0x20, 0, 0)), ('forbidden write', (WR, 0x22, 0, 0)), ('forbidden read', (RD, WORDS, 0xC010, 0)), ('not aligned', (RD, BOX, 0x109, 0)),
                       ('high half', (WR, BOX, 0xC000, 0)), ('between the two halves', (WR, BOX, 0xC008, 0), (WR, BOX, 0x820, 0)), ('unknown queue', (WR, DOOR, 0x44000, 0)), ('forbidden write', (WR, DOOR, 0x44014, 0)), ('does not decode', (RD, WORDS, 0xC000, 0)),
                       ('not allocated', (FREE, 0, 4096, 0)), ('for function 2', (ALLOC, 2, 4096, 0)), ('unknown operation', (99, 0, 0, 0)), ('second start', *[(WR, BOX, a, v) for a, v in ((0xC008, ONES - 3), (0xC000, ONES))] * 2),
                       ('after the stop value', *[(WR, BOX, a, v) for a, v in ((0xC008, ONES - 3), (0xC000, ONES), (0xC008, ONES - 1), (0xC000, ONES), (0x820, 0))])): check('request: ' + words, words in direct(*rq), direct(*rq))
    # the pipes, with another process
    sim = Sim(); p = Program([sys.executable, '-I', '-c', RELAY], sim); big = os.urandom(1920004)
    for d in (b'', b'x', big): r = p.cmd(3, 0, 0, d); check('pipes', (r.cf, r.rax, r.err, r.st, r.text, r.data) == (1, 0x1801106B, len(d), 1002000, 'hello', d), vars(r) if len(d) < 9 else len(r.data))
    check('memory of the program', 'freed' not in ' '.join(sim.finish()), sim.wrong)
    try: p.cmd(9); check('a crash is noticed', False)
    except Crash as e: check('exit code', 'exit 7' in str(e), e)
    sim.close(); print('FAILED' if bad else 'ok   t2sim'); return bad
if __name__ == '__main__': sys.exit(selftest() > 0)
