"""The shared way (docs/t2-audio.md, section 17), for test/sound.py: the firmware's driver of the T2's channel, simulated with the
faults 17.1 says it has; the T2 behind it, which is the one of t2sim.py; and a keyboard that uses the same driver from a timer.
What the real driver would do with freed memory or out of its bounds is a breach here, and so is everything that could harm the keyboard."""
import collections, struct
import t2sim as T
from t2sim import MS, ONES, BOX, DOOR, SHARED, WORDS, F1, F3
CHAN, TPL = 11, 12; NOTIFY = 16; ERR = 1 << 63
STATUS = {0: 0, 1: ERR | 7, 2: ERR | 0x15, 3: ERR | 5}      # of a completion, as poll gives it; all others are an error
OURS = {b'com.apple.BridgeAudio.IntelToARM': (3, 2), b'com.apple.BridgeAudio.ARMToIntel': (4, 1)}      # our number for it, direction

class Fq:                                               # a queue of the firmware's driver: two rings of n + 1
    def __init__(s, n, name): s.n, s.name, s.size = n, name, n + 1; s.head = s.tail = s.read = s.given = 0; s.tok = [0] * (n + 1); s.come = collections.deque(); s.out = collections.deque(); s.freed = False; s.t2 = collections.deque()
    def full(s): return (s.tail - s.head) % s.size == s.n

class Shared(T.Sim):
    """More faults and options:
    cmd(kind, n)              our nth command of the kind (cq, sq, flush, unsq, uncq): a list of (delay in ns, status), or None
    poll(sq, n, r)            what poll says, r = [token, status, bytes, result], which it may change
    host                      message 4's host time: small (the T2's own clock), 0, future, right
    empty                     create says yes and stores no queue
    mixed                     an answer of ours may reach the keyboard: only where it cannot be prevented
    nomark                    so many times there is no memory for the mark
    events(which, n)          ns that the firmware's events take, held back while the nth call of the kind (10h to 30h) went on
    cut(what)                 true: this call never comes back, and the program's time limit ends it. what: 10h to 30h, 'stall', 'restore'
    mute, set at any time     the T2 answers nothing any more"""
    fns = (0, 3); buses = {0: 0, 3: 0xC0000000}; mute = False; pause = 0           # pause: the program stands still for so long after this request
    def __init__(s, **f):
        s.tpl = 4; s.numbers = 38; s.cq0 = collections.deque(); s.whose = {}; s.cid = 0; s.kinds = collections.Counter(); s.polls = collections.Counter(); s.calls = []; s.times = []; s.forbid = None; s.handles = {}; s.fw = {}
        s.sessions = 0; s.f3 = 0; s.mixing = []; s.snap = {}; s.late = False; s.busyk = False; s.ksent = 0; s.kgot = []; s.kwait = collections.deque(); s.kn = 0
        f.setdefault('who', 1 | 2 | 32); super().__init__(**f); s.count0 = s.mark >> 8 & 15
        s.k = Fq(32, b'keyboard'); s.k.t2.extend(range(32)); s.at(T.T0 + 3 * MS, s.neighbour); s.at(T.T0 + 7 * MS, s.key)
    # ---- the keyboard beside us
    def key(s): s.at(s.t + 20 * MS, s.key); s.kwait.append(s.ksent); s.ksent += 1; s.keys()
    def keys(s):
        while s.kwait and s.k.t2 and not s.mute: s.k.t2.popleft(); s.k.come.append(s.kwait.popleft())
    def neighbour(s):                                   # its timer, at TPL_NOTIFY: never while somebody else is there
        s.at(s.t + 3200000, s.neighbour)
        if s.tpl >= NOTIFY or s.busyk: s.late = True; return
        s.look_at_keys()
    def look_at_keys(s):
        s.late = False
        while s.k.come: s.kgot.append(s.k.come.popleft()); s.k.t2.append(0)
        s.keys(); s.kn += 1
        if s.kn % 40 == 0 and not s.mute: s.busyk = True; s.ask_t2('keyboard', 'keyboard', None); s.busyk = False
    # ---- one request
    def request(s, r):
        if s.tpl != 4 and r[0] not in (CHAN, TPL, T.NOW): s.bad('operation', r[0], 'of the seam at level', s.tpl)
        a = super().request(r); s.now += s.pause; s.pause = 0
        if r[0] == T.STALL and s.cutoff('stall'): a = a[:4] + struct.pack('<I', 2) + a[8:]
        return a
    def cutoff(s, what):                                # fumeos goes back to its own level; the T2's answer has nobody to read it
        if 'cut' not in s.f or not s.f['cut'](what): return False
        s.tpl = 4; s.forbid = 'one that was cut off'; return True
    def extra(s, op, place, a, b):
        if op == TPL:
            old = s.tpl
            if b and a != NOTIFY or not b and a != 4: s.bad('level', a, 'asked for')
            if b and old != 4: s.bad('level raised twice')
            if not b and s.calls and 'events' in s.f:
                k = s.calls[-1]; ns = s.f['events'](k, s.calls.count(k) - 1)
                if ns: s.now += ns; s.run()
            s.tpl = a
            if a < NOTIFY and s.late: s.look_at_keys()
            if not b and s.cutoff('restore'): return True, 2, old
            return True, 0, old
        if op == CHAN: c, d = s.channel(a); return True, c, d
        return super().extra(op, place, a, b)
    def marked(s, a):
        if s.f.get('nomark'): s.f['nomark'] -= 1; return False
        if a & ~0xF1F or not a & 8 or a & 7 not in (1, 2, 3, 7): s.bad(f'MARK {a:x}h')
        if a >> 8 < s.mark >> 8 or s.mark & 16 and not a & 16: s.bad(f'the mark forgets: {s.mark:x}h -> {a:x}h')
        s.mark = a
    def t2time(s, t): return {'small': t - T.T0 + 40 * MS, '0': 2 * MS, 'future': t + 10 ** 13, 'right': t}[s.f.get('host', 'small')]
    def read(s, place, a):
        if place in (BOX, DOOR): s.bad(f'place {place:x}h read: it is the firmware\'s'); return False, ONES
        if place in (SHARED, WORDS): s.f3 += 1
        return super().read(place, a)
    def write(s, place, a, v):
        if place in (BOX, DOOR, F1): s.bad(f'place {place:x}h, {a:x}h written: it is the firmware\'s'); return False
        if place in (SHARED, WORDS, F3): s.f3 += 1
        if place == F3 and v & 4 and not s.cmdreg[3] & 4 and not s.sign and not s.denied: s.bad('function 3 becomes a bus master while the sign is off')
        return super().write(place, a, v)
    def ranges(s, d):
        super().ranges(d)
        if s.micring and not s.cmdreg[3] & 4: s.bad('message 18 gives the T2 a ring, but function 3 is no bus master')
    def start(s, d):
        if d is s.microphone and not s.cmdreg[3] & 4: s.bad('START_IO of the microphone, but function 3 is no bus master')
        super().start(d)
    # ---- the firmware's driver
    def wait(s, ns):
        s.now += ns; s.run()
        if s.mic: s.mic_to(s.now)
    def ask_t2(s, kind, who, act):                     # -> status, None: no answer. Whatever answer comes is taken for ours
        s.cid += 1; id = s.cid; s.whose[id] = who; r = None
        if who == 'us':
            k = s.kinds[kind]; s.kinds[kind] += 1; r = s.f['cmd'](kind, k) if 'cmd' in s.f else None
        for d, st in [] if s.mute else [(MS, 0)] if r is None else r: s.at(s.now + d, s.answered, id, st, act)
        end = s.now + 500 * MS; step = MS
        while True:
            s.wait(step); step = 25 * MS
            if s.cq0:
                got, st = s.cq0.popleft()
                if got != id: s.mixing.append((kind, who, s.whose[got]))
                return st
            if s.now >= end: return None
    def answered(s, id, st, act):
        if s.mute: return
        if act and not st: act()
        s.cq0.append((id, st))
    def number(s):
        s.numbers += 1
        if s.numbers > 128: s.bad('no queue numbers left: the driver reads past its list')
    def channel(s, which):
        this, q, r8, r9, x, y, z = struct.unpack('<7Q', s.mem[:56]); name = s.mem[64:128]; s.mem[:160] = bytes(160); t = s.now
        if s.tpl != NOTIFY: s.bad(f'function {which:x}h called at level {s.tpl}')
        if s.looking: s.bad(f'function {which:x}h called while looking')
        if s.forbid: s.bad(f'function {which:x}h called after', s.forbid)
        s.calls.append(which); s.times.append(t)
        if s.cutoff(which): return 2, 0
        if which == 0x10: return s.create(name, r8 & 255, r9 & 0xFFFF, t)
        m = s.handles.get(q)
        if not m: s.bad(f'function {which:x}h: {q:x}h is no queue'); return 0, ERR | 7
        if m.freed: s.bad(f'function {which:x}h: the queue was destroyed'); return 0, ERR | 7
        if which == 0x18: s.submit(m, r8, r9 + x & (1 << 64) - 1, y); return 0, 0
        if which == 0x20: return s.poll(m)
        if which == 0x30:
            if m.full(): s.bad('flush of a full queue: the driver gives no command')
            else: s.ask_t2('flush', 'us', lambda: s.flush(m))
        elif which == 0x28: s.destroy(m)
        if s.now - t >= 400 * MS: s.forbid = 'a command that was not answered'
        return 0, 0
    def create(s, name, direction, n, t):
        name = name[:name.index(0)] if 0 in name[:33] else name; num, want = OURS.get(name, (0, 0))
        if not num: s.bad('name', name); return 0, ERR | 7
        if direction != want: s.bad('queue', name, 'made with direction', direction)
        if num == 3:                                    # a session begins
            s.sessions += 1; s.alive = s.boots = 0; s.command = None; s.runs0 = len(s.runs); s.out.clear(); s.owed.clear(); s.maybe.clear(); s.flushed.clear(); s.refused = set(); s.micopen = False
            s.micused = False                           # the T2 may remember our ring from a session that broke off: function 3 is no bus master, and the ring is never freed
            if s.count0 + s.sessions > 4: s.bad('a fifth session')
            if s.mark & 7 != 1 or s.mark >> 8 & 15 != s.count0 + s.sessions: s.bad(f'a session is begun, but the mark is {s.mark:x}h')
        s.number(); st = s.ask_t2('cq', 'us', None)
        if st == 0: s.number(); st = s.ask_t2('sq', 'us', None)
        if st != 0:
            if s.now - t >= 400 * MS: s.forbid = 'a create that was not answered'
            return 0, ERR | 7
        q = s.fw[num] = Fq(n, name); q.num = num; h = 0x7F0000000000 + len(s.handles) * 0x1230 + 0x18; s.handles[h] = q
        m = s.q[num] = T.Queue(); m.n = m.cq = num; m.busy = collections.deque(); m.at = m.count = m.size = 0; m.isc = False
        if s.f.get('empty') == num: s.forbid = 'a queue that is not there'; return 0, 0
        s.mem[128:136] = struct.pack('<Q', h); return 1, 0
    def submit(s, q, token, addr, n):                   # says nothing, whatever happens
        if q.full(): s.bad('submitted to a full queue: dropped in silence'); return
        if len(q.out) >= 21: s.bad('more than 21 out')
        i = q.tail; q.tail = (i + 1) % q.size; q.tok[i] = token; q.given += 1
        for k in s.fw.values():
            if not k.freed and any(b < addr + 4096 and addr < b + 4096 for _, b in k.out): s.bad(f'buffer {addr:x}h is submitted while it is out')
        if any(token == a for a, _ in q.out) or not token: s.bad(f'token {token:x}h')
        q.out.append((token, addr)); o = s.dma('buffer', addr, 4096, 0)
        if n > 4096 or not n or q.num == 4 and n != 4096: s.bad('buffer of', n, 'bytes for queue', q.num); n = min(n, 4096)
        if o is None: return
        s.q[q.num].busy.append((i, o, n)); s.snap[q.num, i] = bytes(s.mem[o:o + 4096])
        if q.num == 3: m = bytes(s.mem[o:o + n]); act = s.heard(m); s.at(s.now + MS, s.taken, i, o, m, act)
        else: s.at(s.now, s.deliver)
    def poll(s, q):
        if not q.come: return 0, 0x5A5A5A5A5A00
        res, n, i, st = q.come.popleft(); q.read = (q.read + 1) % q.size; r = [q.tok[i] if i < q.size else 0x1234567890, STATUS.get(st, ERR | 7), n, res]
        if i < q.size: q.tok[i] = 0
        q.head = (q.head + 1) % q.size; k = s.polls[q.num]; s.polls[q.num] += 1
        if 'poll' in s.f: s.f['poll'](q.num, k, r)
        if q.out and q.out[0][0] == r[0]: q.out.popleft()
        else: s.forbid = 'a token that was not the one due'
        s.mem[128:160] = struct.pack('<4Q', *r); return 1, 0x5A5A5A5A5A01
    def flush(s, q):
        s.flushed.add(q.num); m = s.q[q.num]
        while m.busy: s.complete(q.num, m.busy.popleft()[0], 0, 2)
    def destroy(s, q):
        if q.out: s.bad('queue', q.num, 'destroyed with', len(q.out), 'outstanding')
        if q.given and q.num not in s.flushed: s.bad('queue', q.num, 'destroyed without a flush')
        if q.full(): s.bad('destroy leaves out the submission queue')
        else: s.ask_t2('unsq', 'us', None)
        if q.read == 1: s.bad('destroy leaves out the completion queue of', q.num, 'after', q.given, 'completions: the T2 keeps it in freed memory')
        else: s.ask_t2('uncq', 'us', None)
        q.freed = True; s.q.pop(q.num, None)
    # ---- the T2, as in t2sim.py, but its completions go to the driver
    def put(s, cq, f):
        q = s.fw.get(cq)
        if not q or q.freed or s.mute: return
        if f[2] != cq: s.bad('this fault is for the own way')
        q.come.append((f[0], f[1], f[3], f[4]))
        if len(q.come) > q.n and not s.f.get('complete'): s.bad('completion queue', cq, 'is overfull')
    def taken(s, *a): s.mute or super().taken(*a)
    def deliver(s):
        q = s.q.get(4)
        if s.mute: return
        if q and s.out and q.busy and 4 not in s.flushed:
            for i, o, _ in list(q.busy)[:len(s.out)]:
                if s.mem[o:o + 4096] != s.snap[4, i]: s.bad('a buffer was changed while the T2 had it')
        super().deliver()
    # ---- after a command of the test, and at the end
    def settle(s):
        if s.tpl != 4: s.bad('the level is still', s.tpl)
        if s.gone or s.state == 2: return                # 2: a program's stream goes on
        if s.ring is not None and s.ring + s.ringsize <= len(s.bar0) and any(s.bar0[s.ring:s.ring + s.ringsize]) and s.touched(): s.bad('the ring of the speaker is not all zeros at the end')
        if s.io and not s.deafto and not s.mute and not s.forbid: s.bad('a device still runs')
        if s.state == 1:
            for tag, t in s.owed.items():
                if t < s.now: s.bad('message 4 was never answered')
            s.owed = {k: t for k, t in s.owed.items() if t >= s.now}
            if s.micused and s.micring: s.bad('the T2 still has the ring of the microphone')
        else: s.owed.clear()
        want = s.found[3] | (2 if s.state == 1 else 0)
        if s.state != 1 and s.fn3: want &= ~4
        if s.cmdreg[3] != want and not (s.state == 1 and 'needsbm' in s.f and s.access == 2 and s.cmdreg[3] == want | 4): s.bad(f'command register of function 3 is {s.cmdreg[3]:x}h and not {want:x}h in state', s.state)
        if s.sessions:
            if s.state in (0, 4):
                if s.mark & 7 != 2: s.bad(f'after a good end the mark is {s.mark:x}h')
                if 3 in s.q or 4 in s.q: s.bad('state 0, but a queue is still there')
                if s.access: s.bad('state 0, but the T2 has access still')
                if any(any(s.mem[o:o + n]) for o, (n, fn, _) in s.allocs.items()): s.bad('state 0, but the memory is not wiped')
                s.found[3] = s.cmdreg[3]
            elif s.state == 5 and s.mark & 7 not in (3, 7): s.bad(f'after an error the mark is {s.mark:x}h')
            elif s.state == 1 and s.mark & 7 != 1: s.bad(f'in a session the mark is {s.mark:x}h')
        for off, (n, fn, _) in s.allocs.items():
            if fn == 3 and any(s.mem[off:off + n]): s.bad('microphone data left in the memory')
    def finish(s):
        s.mem[:160] = bytes(160)
        if s.mixing and not s.f.get('mixed'): s.bad('answers of the command queue mixed up:', s.mixing[:3])
        if s.kgot != list(range(len(s.kgot))): s.bad('the keyboard lost an event, or got one twice')
        if not (s.gone or s.mute) and len(s.kgot) < s.ksent - 32: s.bad('the keyboard was not served:', len(s.kgot), 'of', s.ksent)
        return super().finish()
