"""Check the driver for sound through the T2 (docs/t2-audio.md) against the simulated T2 of test/t2sim.py; the shared way with test/t2chan.py.
usage: test/sound.py [model] [quick] [jobs=N] [WORD...]      in the test container, from the top folder
WORD: only the cases with this in their name. model: not our driver but the small Python one in t2sim.py, to try the tests
themselves. quick: without the slow ones. Expected results are from the document; where it leaves room, several are allowed."""
import math, multiprocessing, os, random, re, struct, subprocess, sys, tempfile, time, traceback
sys.path.insert(0, 'test')
import t2sim as T, t2chan as C
from t2sim import MS, ONES, pcm, message, Stream, Device
args = sys.argv[1:]; MODEL = 'model' in args; QUICK = 'quick' in args; JOBS = 2
for x in [x for x in args if x.startswith('jobs=')]: JOBS = int(x[5:]); args.remove(x)
WORDS = [x for x in args if x not in ('model', 'quick')]; EXE = None
DEADLY = {7, 8, 9, 10, 11, 12, 14, 21}; pack = struct.pack
LOOK, UP, PLAY, REC, POLL, OFF, VARS, SRD, SWR = range(1, 10)
def music(n, seed=5):                                   # tones, a low one, DC and a little noise; left and right differ
    r = random.Random(seed); a = math.sin; w = 2 * math.pi / 48000
    return b''.join(pack('<hh', round(1500 + 2500 * a(w * 1777 * i) + 2000 * a(w * 60 * i) + r.uniform(-300, 300)), round(-900 + 3000 * a(w * 2900 * i) + r.uniform(-500, 500))) for i in range(n))
def square(n): return b''.join(pack('<hh', *((32767, -32768) if i // 48 & 1 else (-32768, 32767))) for i in range(n))

class Case:
    def __init__(s, **f):
        s.sim = T.Sim(**f); s.fails = []
        s.p = T.Model(s.sim) if MODEL else T.Program(['qemu-x86_64', EXE], s.sim)
    def eq(s, what, got, want):
        if got != want: s.fails.append(f'{what}: got {got}, expected {want}')
    def among(s, what, got, want):
        if got not in want: s.fails.append(f'{what}: got {got}, expected one of {sorted(want)}')
    said = ''
    def cmd(s, op, a=0, c=0, data=b''):
        r = s.p.cmd(op, a, c, data); s.said += r.text; s.eq(f'operation {op}: registers and stack lost', r.lost, 0); s.st = r.st; return r
    def result(s, what, r, errs, state=None):           # errs: allowed values of snderr, 0 = success; returns True on success
        errs = {errs} if isinstance(errs, int) else set(errs); s.among(what + ': snderr', r.err if r.cf else 0, errs)
        if r.cf and not r.err: s.fails.append(what + ': failed without a reason')
        if state is not None: s.among(what + ': state', r.st, {state} if isinstance(state, int) else state)
        elif not r.cf: s.eq(what + ': state', r.st, 1)
        elif r.err in DEADLY - {14}: s.eq(what + ': state', r.st, 5)
        if r.st == 5 and s.sim.began and not s.sim.stopped: s.fails.append(what + ': dead, but no stop value was written')
        return not r.cf
    def up(s, errs=0, state=None):
        r = s.cmd(UP); ok = s.result('up', r, errs, state)
        if r.cf and r.err in (2, 3, 4, 6): s.eq('up refused: state', r.st, 0); s.eq('up refused: the session has not begun', s.sim.began, False)
        return ok
    def play(s, errs=0, data=None, esc=0, exact=True, state=None, clicks=True):
        data = music(4800) if data is None else data; n0 = len(s.sim.capture); k = len(s.sim.runs); r = s.cmd(PLAY, esc, 0, data); ok = s.result('play', r, errs, state); cap = s.sim.capture[n0:]
        ch = T.frames(cap); torn = not ok and sum(ch[0][i] != ch[1][i] or ch[3][i] != ch[4][i] for i in range(len(ch[0]))) <= 1      # zeroed just when the device read it
        s.fails += [f'play: {x}' for x in T.judge(cap, clicks and ok) if not (torn and 'woofers' in x)]
        if ok:
            n = len(data) // 4
            if esc: s.among('play: frames after Esc', r.rax, range(1, n))
            else: s.eq('play: frames', r.rax, n)
            if exact: s.same(cap, data, r.rax)
        elif not s.sim.gone and s.sim.hung is None and any(cap): s.prefix(cap, data)
        if not ok and k == len(s.sim.runs): s.eq('play: something was heard without START_IO', any(cap), False)
        return r
    def same(s, cap, data, n):
        ch = T.frames(cap); best = None
        for k in (0,):                                  # both fades reach 0: min(i, n - 1 - i) / 960
            for m in (0,):
                want = T.sound(data, n, k, m); e0 = next((i for i in range(n) if abs(want[0][i]) > 50 or abs(want[1][i]) > 50), None)
                if e0 is None: s.eq('play: silence', any(cap), False) if not any(map(any, want)) else None; return
                g0 = next((i for i in range(len(ch[0])) if abs(ch[0][i]) > 50 or abs(ch[3][i]) > 50), None)
                if g0 is None: s.fails.append('play: nothing was heard'); return
                for shift in range(g0 - e0 - 4, g0 - e0 + 5):
                    bad = 0; first = None
                    if shift < 0 or shift + n > len(ch[0]): continue
                    for w, g in ((want[0], ch[0]), (want[1], ch[3])):
                        for i in range(n):
                            if abs(w[i] - g[shift + i]) > 2:
                                bad += 1; first = first if first else (i, w[i], g[shift + i])
                                if best and bad >= best[0]: break
                        if any(g[:shift]) or any(g[shift + n:]): bad += 1; first = first or 'sound before the start or after the end'
                    if best is None or bad < best[0]: best = (bad, first)
                    if not bad: return
        s.fails.append(f'play: not the expected sound; at best {best and best[0]} samples differ, the first (frame, expected, heard): {best and best[1]}')
    def prefix(s, cap, data):                           # a sound that was cut off: nothing but its beginning, once
        ch = T.frames(cap); n = len(data) // 4; out = []
        for k in (0,):
            want = T.sound(data, n, k, 0); e0 = next((i for i in range(n) if abs(want[0][i]) > 50), None); g0 = next((i for i, v in enumerate(ch[0]) if abs(v) > 50), None)
            if e0 is None or g0 is None: return
            for shift in range(g0 - e0 - 4, g0 - e0 + 5): out.append(sum(1 for i, v in enumerate(ch[0]) if v and not (0 <= i - shift < n and abs(want[0][i - shift] - v) <= 2)))
        if min(out): s.fails.append(f'play: cut off, but {min(out)} samples heard are not from its beginning')
    def rec(s, errs=0, n=4800, esc=0, state=None, exact=True):
        k = len(s.sim.runs); r = s.cmd(REC, n, esc); ok = s.result('rec', r, errs, state); on, off = r.text.count('<mic on>'), r.text.count('<mic off>')
        s.eq('rec: device started without the sign', len(s.sim.runs) > k and not on and r.err not in (5, 20), False)
        if r.st != 5: s.eq('rec: sign on and off', on, off)
        if not ok: s.eq('rec: the room is wiped after a failure', any(r.data[:-8]), False); return r
        s.eq('rec: length of the data', len(r.data), r.rax * 4 + 8)
        if len(r.data) != r.rax * 4 + 8: return r
        if esc: s.among('rec: frames after Esc', r.rax, range(0, n))
        else: s.eq('rec: frames', r.rax, n)
        v = struct.unpack(f'<{2 * r.rax}h', r.data[:4 * r.rax]); s.eq('rec: both sides alike', v[::2] == v[1::2], True); v = v[::2]
        if exact and len(v) > 300: s.voice(v, *struct.unpack('<II', r.data[-8:]))
        return r
    def voice(s, v, peak, rms):
        raw = [sum(x) / len(x) for x in s.sim.micval]; want = None; clip = lambda y: max(-32768, min(32767, round(y * 1048576)))
        for k in range(0, max(1, len(raw) - len(v) + 1)):
            w = T.bfilter(raw[k:k + 40], T.HP80)
            if all(abs(clip(a) - b) <= 2 for a, b in zip(w, v)): want = T.bfilter(raw[k:k + len(v)], T.HP80); break
        if want is None: s.fails.append(f'rec: not the signal of the microphone: {v[:6]}, expected for example {[clip(a) for a in T.bfilter(raw[:6], T.HP80)]}'); return
        s.eq('rec: starts at the first frame', k, 0); d = [i for i in range(len(v)) if abs(clip(want[i]) - v[i]) > 2]
        if d: s.fails.append(f'rec: {len(d)} samples differ, the first at {d[0]}: {v[d[0]]}, expected {clip(want[d[0]])}')
        f = 1 << 23; rm = lambda x: math.sqrt(sum(a * a for a in x) / len(x)) * f; pk = lambda x: max(map(abs, x)) * f
        for what, got, a in (('peak', peak, pk(want)), ('mean', rms, rm(want))):        # after the filter, before amplification
            if abs(got - a) > 2 + a / 1000: s.fails.append(f'rec: {what} {got}, expected {a:.0f}')
    def end(s):
        if s.st in (0, 1, 5):
            before = s.st; dead = s.sim.writes; r = s.cmd(POLL, 5, 10000); s.eq('poll: state', r.st, before)
            if before == 5:
                r = s.cmd(PLAY, 0, 0, music(100)); s.result('play when dead', r, 5, 5); s.cmd(OFF); s.eq('dead: nothing more is written', s.sim.writes, dead)
            else:
                r = s.cmd(OFF); s.among('off: state', r.st, {4, 5})
                if before == 1 and not s.sim.gone: s.eq('off: stop value', s.sim.stopped, True)
                if r.st == 4 and before == 1 and not r.cf: s.eq('off: queues left', sorted(s.sim.q), [0, 1]); s.eq('off: remote access', s.sim.access, 0)
        return s
    def done(s):
        if not MODEL and s.p.dead is None: s.eq('exit code', s.p.end(), 0)
        s.fails += ['SIMULATOR: ' + w for w in s.sim.finish()[:8]]; s.sim.close(); return s.fails

CASES = {}; FLOWS = []
def add(name, f, slow=False):
    assert name not in CASES, name
    if not (slow and QUICK): CASES[name] = f
def smaller(s): s.table[1][2] = 14400                    # the smallest ring allowed: every word of it is a request, and those take the time
def flow(name, up=0, play=None, rec=None, slow=False, playkw={}, reckw={}, upstate=None, more=None, **fault):
    """up, then play and rec if a result is expected for them, then poll and off, and all the checks"""
    fault.setdefault('setup', smaller); FLOWS.append((name, dict(fault, up=up, play=play, rec=rec, slow=slow, playkw=playkw, reckw=reckw, upstate=upstate, more=more)))
    def f():
        c = Case(**fault)
        if c.up(up, upstate):
            if play is not None: c.play(play, **playkw)
            if rec is not None and c.st == 1: c.rec(rec, **reckw)
        if more: more(c)
        return c.end().done()
    add(name, f, slow)

# ---- normal use
def normal():
    c = Case(); r = c.cmd(LOOK); c.eq('look', (r.cf, r.rax, r.st), (0, 0, 0)); c.eq('look: a report', len(r.text) > 40 or MODEL, True)
    for a in (0xC000, 0xC008):
        t = [x[0] for x in c.sim.log if x[1:4] == (T.RD, T.BOX, a)]; c.eq(f'look: reads of {a:x}h', len(t), 4); c.eq('look: over 900 ms', t[-1] - t[0] >= 899 * MS, True)
    c.eq('look: reads of 108h', sum(x[1:4] == (T.RD, T.BOX, 0x108) for x in c.sim.log), 1)
    r = c.cmd(UP); c.result('up', r, 0)
    for d in c.sim.devs: c.eq('up: prints ' + d.name.decode(), d.name.decode() in r.text, True)
    c.play(); c.rec(); c.play(data=square(4000)); c.cmd(POLL, 40, 10000); c.rec(); r = c.cmd(OFF); c.eq('off', (r.cf, r.st), (0, 4)); c.eq('off: queues left', sorted(c.sim.q), [0, 1]); c.eq('access', c.sim.access, 0)
    d = c.cmd(VARS).data; raw = c.sim.micraw; n = c.sim.micframe
    c.eq('variables: recording left', any(raw[i * n:i * n + 12] in d for i in range(0, len(raw) // n - 2) if any(raw[i * n:i * n + 12])), False)
    w = c.sim.writes; r = c.cmd(UP); c.eq('up after off', (r.cf, r.err, r.st), (1, 5, 4)); c.cmd(POLL, 3, 1000); c.cmd(OFF); c.eq('after off: nothing is written', c.sim.writes, w)
    r = c.cmd(LOOK); c.eq('look after off: CF, snderr', (r.cf, r.err), (1, 5)); return c.done()       # it would only find our own stop value
add('normal', normal)
def states():
    c = Case()
    for op, a, d in ((PLAY, 0, music(100)), (REC, 100, b'')): r = c.cmd(op, a, 0, d); c.eq(f'operation {op} before up', (r.cf, r.err, r.st), (1, 5, 0))
    c.cmd(POLL, 3, 1000); c.eq('nothing is written', c.sim.writes, 0); c.up(); r = c.cmd(UP); c.eq('up twice', (r.cf, r.err, r.st), (1, 5, 1))
    for d in (b'', bytes(4 * 480001)): c.play(20, d, state=1)
    for n in (0, 240001): c.rec(20, n, state=1)
    c.play(data=music(2000)); return c.end().done()
add('wrong states and lengths', states)
def off_first():
    c = Case(); c.cmd(OFF); c.eq('state', c.st, 4); c.eq('nothing is written', c.sim.writes, 0); return c.done()
add('off before up', off_first)
for name, data, exact in (('music', music(24000), 1), ('loud square', square(9600), 1), ('DC', pack('<hh', 32767, -32768) * 9600, 1), ('silence', bytes(4 * 5000), 1), ('one frame', pack('<hh', 32767, 32767), 0), ('two fades that meet', music(1500), 0), ('1920 frames', music(1920), 1)):
    flow('play: ' + name, play=0, playkw=dict(data=data, exact=exact))
flow('play: 10 seconds', play=0, playkw=dict(data=music(480000), exact=False), slow=True)
for e in (1, 3, 10, 40): flow(f'play: Esc at poll {e}', play=0, playkw=dict(data=music(48000), esc=e, exact=e > 1))
for e in (1, 20): flow(f'rec: Esc at poll {e}', rec=0, reckw=dict(n=48000, esc=e))
for kind in T.MIC:
    for ch in (1, 2, 3, 8) if kind in ('f32', 's24p') else (3,): flow(f'rec: {kind}, {ch} channels', rec=0, mic=kind, mic_ch=ch, mic_dc=0.003)
flow('rec: longer than its ring', rec=0, reckw=dict(n=40000)); flow('rec: too loud', rec=0, mic_level=0.6)
flow('rec: 5 seconds', rec=0, reckw=dict(n=240000), slow=True)
def fmt(dev, f): return lambda s: setattr((s.speaker.outs if dev else s.microphone.ins)[0], 'fmt', f)
flow('rec: packed float', rec=0, setup=fmt(0, pcm(ch=3, flags=9, bits=32))); flow('rec: not mixable', rec=0, setup=fmt(0, pcm(ch=3, flags=65, bits=32)))
for name, f in dict(rate=pcm(44100., 3, flags=1, bits=32), codec=pcm(ch=3, flags=1, bits=32, tag=1), big=pcm(ch=3, flags=3, bits=32), planar=pcm(ch=3, flags=33, bits=32), channels9=pcm(ch=9, flags=1, bits=32), channels0=pcm(ch=0, flags=1, bits=32),
                    packet=pcm(ch=3, flags=1, bits=32, packet=24), frame=pcm(ch=3, flags=1, bits=32, frame=11), frames=pcm(ch=3, flags=1, bits=32, frames=2), unsigned=pcm(ch=3, flags=0, bits=32), bits=pcm(ch=3, flags=4, bits=20), double=pcm(ch=3, size=8, flags=1, bits=64)).items():
    flow('rec: refused format: ' + name, rec=16, reckw=dict(state=1), setup=fmt(0, f))
flow('rec: no microphone', rec=15, setup=lambda s: s.devs.pop(0)); flow('rec: no input stream', rec=16, setup=lambda s: s.microphone.ins.clear())

# ---- the look
def look(name, verdict, writes=0, up=None, **fault):
    def f():
        c = Case(**fault); r = c.cmd(LOOK); err = (0, 3, 4, 2)[verdict]
        c.eq('look: CF, verdict', (r.cf, r.rax), (0, verdict))
        c.eq('look: state', r.st, 0); c.up(err if up is None else up); c.eq('writes', c.sim.writes, writes); return c.end().done()
    add('look: ' + name, f)
def setup(**kw):
    def f(s):
        for k, v in kw.items(): getattr(s, k).update(v) if isinstance(v, dict) else setattr(s, k, v)
    return f
for fn in (0, 1, 3): look(f'function {fn} is missing', 3, setup=setup(ids={fn: None})); look(f'function {fn} is another device', 3, setup=setup(ids={fn: 0x12345678}))
for fn, i in ((1, 1), (1, 2), (3, 0), (3, 2)): look(f'function {fn}, window {i} has no address', 3, setup=lambda s, fn=fn, i=i: s.base.update({fn: tuple(0 if j == i else v for j, v in enumerate(s.base[fn]))}))
look('all ones', 3, setup=setup(gone=True))
for w, v in ((1, 1), (2, 1), (5, 1), (6, 1), (13, 1), (0, 2), (12, 2), (8, 2)): look(f'firmware says {w:04b}b', v, who=w)
for n in (1, 15): look(f'{n} replies wait', 1, waiting=n)
for t in (0, 100 * MS, 700 * MS): look(f'the time changes after {t // MS} ms', 1, moves=t)
look('another change of the time', 1, moves=0, time=(ONES, ONES - 1)); look('a session was started', 1, time=(ONES, ONES - 3)); look('a session was started, FFFFFFFDh', 1, time=(ONES, ONES - 2))
for t in ((0, 5), (5, 0), (ONES, ONES), (ONES, 0), (0x17, 0x12345678)): look('odd time {:x}h {:x}h'.format(*t), 2, time=t)
look('function 0 is no bus master', 2, setup=setup(cmdreg={0: 2})); look('function 1 sleeps', 2, setup=setup(power={1: 3}))
look('no power state', 2, setup=setup(caps={0x34: 0})); look('capability list in a circle', 2, setup=setup(caps={0x34: 0x60, 0x60: 0x6005})); look('busy goes before unknown', 1, who=8, waiting=1); look('a driver holds function 3', 1, who=20)
for m in (1, 3, 5, 7): look(f'an earlier fumeos left the mark {m}', 2, mark=m, time=(ONES, ONES - 1))
flow('look: an earlier fumeos ended in good order', play=0, mark=2, time=(ONES, ONES - 1), playkw=dict(data=music(2000)))
for r in ({1: 2}, {1: 4}, {1: 0}, {3: 2}, {3: 6}, {1: 2, 3: 4}): flow(f'command registers {r} are put back', 0, 0, 0, setup=setup(cmdreg=r), playkw=dict(data=music(2000)))
flow('look: stopped before', play=0, time=(ONES, ONES - 1), playkw=dict(data=music(2000)))
flow('look: function 1 decodes nothing yet', play=0, setup=setup(cmdreg={1: 0}), playkw=dict(data=music(2000)))
for name, e, kw in (('a reply waits', 3, dict(waiting=1)), ('the time runs', 3, dict(moves=0)), ('odd time', 4, dict(time=(1, 1)))):
    look('decodes nothing, then ' + name, 0, 2, e, setup=setup(cmdreg={1: 4}), **kw)

# ---- the access list
for name, op, place, off, v in (('unknown queue', SWR, 0x12, 0x44014, 1), ('doorbell not aligned', SWR, 0x12, 0x44002, 1), ('configuration of function 0', SWR, 0, 4, 6), ('configuration 10h', SWR, 0x10, 0x10, 0), ('interrupts off', SWR, 0x10, 4, 0x406), ('Secure Enclave', SWR, 0x20, 4, 6), ('sleep mark', SWR, 0x34, 0xC010, 1),
                                ('the table of another device', SWR, 0x32, T.TABLE + 16, 0), ('below the table', SWR, 0x32, 0, 0), ('past the window', SWR, 0x32, 4 << 20, 0), ('other word of the mailbox', SWR, 0x14, 0x830, 0), ('read reply as write', SWR, 0x14, 0x810, 0),
                                ('read function 0', SRD, 0, 8, 0), ('read Secure Enclave', SRD, 0x20, 0, 0), ('read function 2 window', SRD, 0x22, 0, 0), ('read function 1 window 0', SRD, 0x11, 0, 0), ('read past configuration', SRD, 0x10, 0x100, 0), ('read a doorbell', SRD, 0x12, 0x44000, 0), ('read not aligned', SRD, 0x14, 0xC001, 0), ('read sleep mark', SRD, 0x34, 0xC010, 0)):
    def f(op=op, place=place, off=off, v=v):
        c = Case(); r = c.cmd(op, place, off, pack('<I', v) if op == SWR else b''); c.eq('before up: CF', r.cf, 1); c.eq('before up: writes', c.sim.writes, 0)
        if c.st == 0: c.up(); r = c.cmd(op, place, off, pack('<I', v) if op == SWR else b''); c.eq('CF, snderr, state', (r.cf, r.err, r.st), (1, 21, 5)); c.eq('stop value', c.sim.stopped, True)
        return c.end().done()
    add('access: ' + name, f)
def sample():                                           # a sample while nothing plays: refused or written as zero, never heard
    c = Case(); c.up(); c.cmd(SWR, 0x32, c.sim.ring, pack('<I', 1000)); return c.end().done()
add('access: a sample while nothing plays', sample)

# ---- mailbox, commands, completions
def nth(n, f): return lambda k, *a: f(*a) if k == n else None
for n, what in enumerate(('version', 'CQ 0', 'SQ 1')):
    m = 'mailbox: ' + what + ': '
    flow(m + 'no reply', 7, mbox=nth(n, lambda w: [])); flow(m + 'late reply', 7, mbox=nth(n, lambda w: [(1100 * MS, w)])); flow(m + 'another type', 7, mbox=nth(n, lambda w: [(0, w ^ 1 << 61)]))
    flow(m + 'after 900 ms', 0, mbox=nth(n, lambda w: [(900 * MS, w)])); flow(m + '15 replies, the last is right', 0, mbox=nth(n, lambda w: [(0, 0)] * 14 + [(0, w)])); flow(m + 'two replies, the last is wrong', 7, mbox=nth(n, lambda w: [(0, w), (0, 0)]))
    flow(m + 'all ones', 7, mbox=nth(n, lambda w: [(0, (1 << 64) - 1)]))
for v in (0x20000, 0x20002, 0, 0x120001): flow(f'version {v:x}h', 8, setup=setup(version_t2=v))
def comp(sq, n, f): return lambda q, k, x: f(x) if q == sq and k == n else None
def alter(**kw):
    def f(x):
        for i, v in kw.items(): x[int(i[1:])] = v
        return [(0, x)]
    return f
for n in range(3):
    m = f'command {n}: '
    for st in (1, 2, 75): flow(m + f'status {st}', 9, complete=comp(1, n, alter(_4=st)))
    flow(m + 'no completion', 9, complete=comp(1, n, lambda x: [])); flow(m + 'late completion', 9, complete=comp(1, n, lambda x: [(5200 * MS, x)])); flow(m + 'after 4 s', 0, complete=comp(1, n, lambda x: [(4000 * MS, x)]))
    flow(m + 'wrong index', 10, complete=comp(1, n, alter(_3=n + 1))); flow(m + 'index out of range', 10, complete=comp(1, n, alter(_3=0xFFFF))); flow(m + 'unknown queue', 10, complete=comp(1, n, alter(_2=77)))
    if n < 2: flow(m + 'completed twice', 10, complete=comp(1, n, lambda x: [(0, x), (0, x)]))
flow('completion out: wrong index', 10, complete=comp(3, 1, alter(_3=9))); flow('completion out: twice', 10, complete=comp(3, 1, lambda x: [(0, x), (0, x)])); flow('completion for queue 5', 10, complete=comp(3, 1, alter(_2=5)))
flow('completion for queue 65535', 10, complete=comp(3, 1, alter(_2=65535))); 
for st in (1, 2, 3, 4, 75): flow(f'completion out: status {st}', 9, complete=comp(3, 1, alter(_4=st)))
flow('completion out: count too large', 0, complete=comp(3, 1, alter(_1=1 << 63)))
flow('completion out: never', 12, complete=lambda q, k, x: [] if q == 3 else None)
for v in (4097, 5000, ONES, 1 << 32, 1 << 63, (1 << 64) - 1, (1 << 32) + 29): flow(f'completion in: {v} bytes', 14, complete=comp(4, 3, alter(_1=v)))
flow('completion in: wrong index', 10, complete=comp(4, 3, alter(_3=15))); flow('completion in: twice', 10, complete=comp(4, 3, lambda x: [(0, x), (0, x)]))
for st in (1, 2, 3, 4, 75): flow(f'completion in: status {st}', 9, complete=comp(4, 3, alter(_4=st)))
flow('no memory', 6, alloc=lambda k, f, b: None); flow('memory above 4 GiB', 6, alloc=lambda k, f, b: b + (1 << 32)); flow('memory across 4 GiB', 6, alloc=lambda k, f, b: (1 << 32) - 45 * 4096)

# ---- messages
def on(num, n, f): return lambda q, k, m: f(m) if q == num and (n is None or k == n) else None
def patch(at, b): return lambda m: [(0, m[:at] + b + m[at + len(b):])]
def before(*x): return lambda m: [(0, y) for y in x] + [(100000, m)]
NOTE = message(b'P\0\xff1', 3, 0x39, 13, pack('<QIII', 0x39, 0, T.OUTP, T.JACK)); BOOT = message(b'B001', 3, 0, 104, bytes(8)); LIVE = message(b'A001', 3, 0, 100, pack('<II', 1, 3)); ODD = message(b'O001', 3, 7, 77, bytes(40)); ODDC = message(b'O002', 1, 7, 99, bytes(40))
FOUR = message(b'\xfe\0T1', 1, 0x25, 4, pack('<QQd', 1, 1, 0.0)); LOST = message(b'S000', 2, 0, 102, pack('<Q', 1 << 61)); NOISE = (NOTE, BOOT, LIVE, ODD, ODDC, FOUR, LOST)
flow('no ALIVE', 11, noalive=True)
def times(n, *x):
    def f(num, k, m): return before(*x)(m) if num == n else None
    return f
flow('noise before every property', 0, 0, send=times(8, NOTE, ODD, ODDC, LOST), playkw=dict(data=music(2000)))
for num, what in ((102, 'device list'), (33, 'access'), (1, 'START_IO'), (3, 'STOP_IO')): flow(f'noise before the response to {what}', 0, 0, 0, send=on(num, None, before(*NOISE)), playkw=dict(data=music(4000)))
flow('BOOT while playing', 0, 0, stamp=lambda k, h, r, x: None, send=on(4, 1, before(BOOT, NOTE, BOOT)), playkw=dict(data=music(20000)))
flow('noise before ALIVE', 0, send=on(100, 0, before(NOTE, ODD, ODDC, FOUR, LOST)))
flow('device list: no response', 12, send=on(102, 0, lambda m: [])); flow('device list: late', 12, send=on(102, 0, lambda m: [(700 * MS, m)])); flow('device list: tag of nobody', 12, send=on(102, 0, patch(0, b'S777'))); flow('device list: after 450 ms', 0, send=on(102, 0, lambda m: [(450 * MS, m)]))
for v in (6, 100, 1 << 31, 1 << 32, 1 << 61, (1 << 61) + 5, (1 << 64) - 1): flow(f'device list: count {v}', 14, send=on(102, 0, patch(21, pack('<Q', v))))
flow('device list: cut off', 14, send=on(102, 0, lambda m: [(0, m[:40])])); flow('device list: no payload', 14, send=on(102, 0, lambda m: [(0, m[:21])]))
flow('device list: status', 0, 0, upstate=1, send=on(102, 0, patch(17, pack('<I', 5))))
for n in (0, 1, 12, 20): flow(f'a message of {n} bytes', 14, send=on(102, 0, before(bytes(range(65, 65 + n)))))
flow('a message of 4096 bytes', 0, send=on(102, 0, before(message(b'long', 3, 0, 13, bytes(4075)))))
for n in (21, 28, 29, 44): flow(f'message 4 of {n} bytes', 0, 0, send=on(102, 0, before(FOUR[:n])), playkw=dict(data=music(2000)))
flow('no devices', 0, 15, setup=lambda s: s.devs.clear())
def many(n):
    def f(s): s.devs = [Device(0x100 + i, f'Extra {i}') for i in range(n - 1)] + [s.speaker]
    return f
flow('20 devices', 0, 0, setup=many(20), playkw=dict(data=music(2000))); flow('21 devices', 0, 15, setup=many(21))
for n in (0, 128): flow(f'a name of {n} bytes', 0, 0, setup=lambda s, n=n: setattr(s.devs[1], 'name', b'x' * n), playkw=dict(data=music(2000)))
flow('a name of 129 bytes', 0, 0, setup=lambda s: setattr(s.devs[1], 'name', b'x' * 129), playkw=dict(data=music(2000)))
flow('the speaker has no name', 0, 15, setup=lambda s: setattr(s.speaker, 'name', b''))
for v in (1000, 1 << 32, 1 << 63, (1 << 64) - 1, (1 << 64) - 49): flow(f'property: length {v}', 0, send=on(8, None, patch(41, pack('<Q', v))))
flow('property: status', 0, 0, send=on(8, None, patch(17, pack('<I', 5)))); flow('property: no latency', 12, None, send=lambda q, k, m: [] if q == 8 and m[37:41] == pack('<I', T.LTNC) and m[5] == 0x25 else None, playkw=dict(data=music(2000)))
flow('property: a format of 20 bytes', 0, 16, send=lambda q, k, m: [(0, m[:41] + pack('<Q', 20) + m[49:69])] if q == 8 and m[37:41] == pack('<I', T.PFT) else None)
for v in (6, 1 << 61, (1 << 64) - 1): flow(f'stream list: count {v}', 0, 15, send=on(27, None, patch(21, pack('<Q', v))))
on2 = lambda k, v: v == 2                               # the T2 refuses access (20): once, always but it plays, always and it means it; then the end of it fails
soft = dict(data=music(2000)); told = lambda *w: lambda c: [c.eq('up says: ' + x, x in c.said, True) for x in w]
flow('access: status once', 0, 0, 0, playkw=soft, lies=lambda k, v: v == 2 and k == 0, more=told('this time the T2 agreed', 'status 00000006', '20 00 00 00 00 00 00 00 02 00 00 00 00 00 00 00'))
flow('access: status always, and it plays', 0, 0, 0, playkw=soft, lies=on2, more=lambda c: (told('refused again')(c), c.eq('runs', [x[0] for x in c.sim.runs], [b'Speaker'] * 2 + [b'Digital Mic']), c.play(**soft), c.eq('runs, no second try', len(c.sim.runs), 4), c.rec()))
flow('access: status always, and it means it', 0, 13, 13, playkw=dict(soft, state=1), reckw=dict(state=1), denies=on2, more=lambda c: c.eq('runs', len(c.sim.runs), 0))
flow('access: status, and off: status', 13, upstate=5, denies=lambda k, v: True)
flow('access: status, and off: no response', 12, upstate=5, lies=on2, send=on(33, 1, lambda m: []))
flow('access: status, and the second: no response', 12, lies=on2, send=on(33, 2, lambda m: []))
flow('access: status always, no message 4', 0, 0, 13, playkw=dict(soft, state=1), reckw=dict(state=1), lies=on2, stamp=lambda *a: [], more=lambda c: (told('playing without knowing the time', 'about time: 0')(c), c.eq('runs', len(c.sim.runs), 2), c.play(**soft), c.eq('runs, no second try', len(c.sim.runs), 3)))
flow('access: status always, message 4 never says restarted', 0, 0, playkw=dict(soft, state=1), lies=on2, stamp=lambda k, h, r, x: [(0, h, 7, x)], more=told('the last:'))
flow('access: status always, message 4 without time or restarted', 0, 0, None, playkw=soft, lies=on2, stamp=lambda k, h, r, x: [(0, 0, 0, x)], more=told('message about time after'))
flow('access: status always, the microphone before the speaker', 0, None, 13, reckw=dict(state=1), lies=on2, more=lambda c: c.eq('runs', len(c.sim.runs), 0))
flow('access: status only while the table has no input', 0, 0, 0, playkw=soft, lies=lambda k, v: v == 2 and k != 3, more=lambda c: c.eq('runs', len(c.sim.runs), 3))
def other(q, k, m, new=[]):                             # another status for the first access after the first message 18
    if q == 19 and k == 0: new[:] = [1]
    if q == 33 and new: new.clear(); return [(0, m[:17] + pack('<I', 9) + m[21:])]
flow('access: another status for the microphone', 0, 0, 13, playkw=soft, reckw=dict(state=1), lies=on2, send=other, more=lambda c: c.eq('runs', len(c.sim.runs), 2))
flow('access: status until function 3 masters the bus', 0, 0, 0, playkw=soft, needsbm=True, more=lambda c: c.eq('runs', len(c.sim.runs), 2))
flow('access: status always, no message 4, the second START_IO: status', 0, 13, playkw=dict(soft, state=1), lies=on2, stamp=lambda *a: [], send=on(1, 1, patch(17, pack('<I', 5))))
flow('access: status always, STOP_IO: status', 0, 13, playkw=soft, lies=on2, send=on(3, 0, patch(17, pack('<I', 5))))
flow('access: no response', 12, send=on(33, 0, lambda m: []))

# ---- the table, and what the speaker must be
for name, i, v in (('version 2', 0, 2), ('mark', 1, 0x19870424), ('offset not aligned', 2, T.TABLE + 2), ('offset near the end', 2, (4 << 20) - T.TSIZE + 4), ('offset outside', 2, 4 << 20), ('offset all ones', 2, ONES - 3)):
    flow('table: ' + name, 0, 14, 14, upstate=1, after=lambda s, i=i, v=v: s.words.__setitem__(i, v))
flow('table: its own mark', 0, 14, 14, upstate=1, after=lambda s: s.bar0.__setitem__(T.TABLE + 4, 0))
for v in (21, 255): flow(f'table: {v} devices', 0, 14, 14, upstate=1, setup=setup(count_raw=v))
flow('table: empty', 0, 15, 0, setup=setup(count_raw=0))
for name, f in dict(rate=pcm(44100., 6), rate2=pcm(48000.5, 6), rate3=pcm(math.nan, 6), codec=pcm(ch=6, tag=T.LPCM + 1), float=pcm(ch=6, flags=1), big=pcm(ch=6, flags=6), packed=pcm(ch=6, flags=12), high=pcm(ch=6, flags=20), planar=pcm(ch=6, flags=36), unsigned=pcm(ch=6, flags=0), flag128=pcm(ch=6, flags=132),
                    bits23=pcm(ch=6, bits=23), bits25=pcm(ch=6, bits=25), bits32=pcm(ch=6, bits=32), channels5=pcm(ch=5), channels7=pcm(ch=7), channels5b=pcm(ch=5, packet=24, frame=24), packet=pcm(ch=6, packet=25), frame=pcm(ch=6, frame=23), frames=pcm(ch=6, frames=2), short=pcm(ch=6, size=2, bits=16)).items():
    flow('speaker refused: ' + name, 0, 16, setup=fmt(1, f), playkw=dict(state=1))
row = lambda i, v: lambda s: s.table[1].__setitem__(i, v)
def raw(at, f, v): return lambda s: struct.pack_into(f, s.bar0, T.TABLE + 16 + T.DEV + T.OUTS + at, v(s) if callable(v) else v)
for name, kw in {'14399 frames': dict(setup=row(2, 14399)), '65537 frames': dict(setup=row(2, 65537)), 'no buffer': dict(setup=row(5, 0)), 'two buffers': dict(setup=row(5, 2)), 'no stream in the table': dict(setup=row(4, 0)), 'two streams in the table': dict(setup=row(4, 2)), 'size + 1': dict(after=raw(12, '<Q', 14400 * 24 + 1)), 'size + 4': dict(after=raw(12, '<Q', 14400 * 24 + 4)),
                 'size + 2^32': dict(after=raw(12, '<Q', 14400 * 24 + (1 << 32))), 'address + 2': dict(after=raw(4, '<Q', lambda s: s.ring + 2)), 'address + 2^32': dict(after=raw(4, '<Q', lambda s: s.ring + (1 << 32))), 'ring over the table': dict(after=raw(4, '<Q', T.TABLE + 0x80000)), 'ring over the end of the table': dict(after=raw(4, '<Q', T.TABLE + T.TSIZE - 24)), 'ring starts below the table': dict(after=raw(4, '<Q', 0)),
                 'ring past the window': dict(after=raw(4, '<Q', (4 << 20) - 14400 * 24 + 4)), 'ring at the top of the address space': dict(after=raw(4, '<Q', (1 << 64) - 4096)), 'two streams': dict(setup=lambda s: s.speaker.outs.append(Stream(0x99, pcm(ch=6)))), 'no stream': dict(setup=lambda s: s.speaker.outs.clear()),
                 'not in the table': dict(setup=lambda s: s.table.pop(1)), 'not in the list': dict(setup=lambda s: s.devs.pop(2)), 'other letters': dict(setup=lambda s: setattr(s.speaker, 'name', b'speaker'))}.items(): flow('speaker refused: ' + name, 0, 15 if name in ('not in the table', 'not in the list', 'other letters') else 16, playkw=dict(state=1), **kw)
flow('speaker: not mixable', 0, 0, setup=fmt(1, pcm(ch=6, flags=68))); flow('speaker: 14400 frames', 0, 0, setup=row(2, 14400), playkw=dict(data=music(20000))); flow('speaker: 65536 frames', 0, 0, setup=row(2, 65536), slow=True)
def alike(s): s.table[:0] = [[b'Speaker 2', 24, 16640, None, 1, 1], [b'Speakers', 24, 16640, None, 1, 1], [b'Speak', 24, 16640, None, 1, 1]]; s.devs[:0] = [Device(0x71, 'Speaker 2', outs=[Stream(0x72, pcm(ch=6))]), Device(0x73, 'Speak', outs=[Stream(0x74, pcm(ch=6))])]
flow('names that begin alike', 0, 0, setup=alike)

for w in ('speaker', 'microphone'): flow(f'the name of the {w} comes with a zero', 0, 0, 0, setup=lambda s, w=w: setattr(getattr(s, w), 'name', getattr(s, w).name + b'\0'), playkw=dict(data=music(2000)))
flow('a name that is only zeros', 0, 0, setup=lambda s: setattr(s.devs[1], 'name', bytes(5)), playkw=dict(data=music(2000)))
# input streams of an earlier owner, whose memory is somebody else's now
def stale(*which):
    def after(s):
        for i in which: e = T.TABLE + 16 + i * T.DEV; s.bar0[e + 128] = 1; struct.pack_into('<IQQ', s.bar0, e + 132, 1, 0x7ABCD000 + i * 0x100000, 16640 * 12)
    return after
def cleared(c):
    for i in range(c.sim.bar0[T.TABLE + 12]): e = T.TABLE + 16 + i * T.DEV; c.eq(f'input stream of entry {i}', (c.sim.bar0[e + 128], any(c.sim.bar0[e + 132:e + 152])), (0, False))
def mic_there(s): s.table.append([b'Digital Mic', 12, 1, None, 0, 0])
flow('table: input streams of an earlier owner', 0, 0, 0, after=stale(0, 2), playkw=dict(data=music(2000)), more=cleared)
flow('table: the microphone of an earlier owner', 0, 0, 0, setup=mic_there, after=stale(3), playkw=dict(data=music(2000)), more=cleared)
def senseless(s): stale(0, 1)(s); s.bar0[T.TABLE + 4] = 0
flow('table: makes no sense, and has input streams of an earlier owner', 0, 14, 14, upstate=1, after=senseless, more=lambda c: c.eq('access was turned on', c.sim.access, None))
flow('table: the microphone is there, without a stream', 0, None, 0, setup=mic_there, more=cleared)
flow('table: input streams of an earlier owner, access: status', 13, upstate=5, after=stale(0), send=on(33, 0, patch(17, pack('<I', 5))))

# the format may change after up (5.3)
def fmt_changes(name, dev, new, want, when=None, back=False):
    def f():
        c = Case(setup=smaller); d = c.sim.speaker if dev else c.sim.microphone; st = (d.outs if dev else d.ins)[0]; old = st.fmt; go = (lambda e, st=1: c.play(e, data=music(12000), state=st, exact=not e)) if dev else (lambda e, st=1: c.rec(e, 12000, state=st))
        note = message(b'N\0\1\2', 3, d.id, 13, pack('<QIII', st.id, 0, T.GLOB, T.PFT))
        if not c.up(): return c.end().done()
        if when is None: go(0); st.fmt = new; c.sim.queued(note); c.cmd(POLL, 3, 10000); n = len(c.sim.runs); go(want); c.eq('started', len(c.sim.runs) - n, int(not want))
        else:
            o = c.sim.start
            def start(x): o(x); c.sim.at(c.sim.t + when * MS, lambda: (setattr(st, 'fmt', new), c.sim.queued(note)))
            c.sim.start = start; go(want); c.sim.start = o
        if back: st.fmt = old; go(0)
        return c.end().done()
    add('format: ' + name, f)
for n, p in dict(narrow=pcm(ch=12, size=2, bits=16), rate=pcm(96000., 6)).items():
    fmt_changes(f'the speaker, {n}, before it plays', 1, p, 16)
    for w in (20, 100): fmt_changes(f'the speaker, {n}, {w} ms after START_IO', 1, p, 16, w)
fmt_changes('the microphone, smaller, before it records', 0, pcm(ch=3, size=2, bits=16), 16, back=True); fmt_changes('the microphone, as large', 0, pcm(ch=3, flags=65, bits=32), 0); fmt_changes('the microphone, while it records', 0, pcm(ch=3, size=2, bits=16), 16, 100, True)
flow('format: another device changes while it plays', 0, 0, stamp=lambda k, h, r, x: None, send=on(4, 0, before(message(b'N\0\1\2', 3, 0x25, 13, pack('<QIII', 0x26, 0, T.GLOB, T.PFT)))), playkw=dict(data=music(6000)))

# ---- the clock
def first(f): return lambda k, h, r, x: f(h, r, x) if k == 0 else None
P = dict(playkw=dict(data=music(20000))); SOFT = dict(playkw=dict(data=music(20000), state=1)); D30 = 30 * MS
flow('message 4: none', 0, 17, stamp=lambda *a: [], **SOFT); flow('message 4: one only', 0, 0, 0, stamp=lambda k, h, r, x: [(0, h, r, x)] if k == 0 else [], reckw=dict(n=30000), **P)
flow('message 4: late', 0, 17, stamp=lambda k, h, r, x: [] if k else [(900 * MS, h, r, x)], **SOFT); flow('message 4: from the run before', 0, 0, stamp=first(lambda h, r, x: [(0, h - 300 * MS, 0, 28800.0), (MS, h, r, x)]), **P)
flow('message 4: host time in the future', 0, 0, stamp=first(lambda h, r, x: [(0, h + 500 * MS, r, x)]), **P)
for name, x in (('negative', -1.0), ('not whole', 0.5), ('no number', math.nan), ('infinite', math.inf), ('huge', 1e300)):
    flow(f'message 4: {name} first', 0, 0, stamp=first(lambda h, r, x, y=x: [(0, h, r, y), (MS, h, r, x)]), **P)
    flow(f'message 4: always {name}', 0, 17, stamp=lambda k, h, r, x, y=x: [(0, h, r, y)], **SOFT)
flow('message 4: starts at a later sample', 0, 0, stamp=lambda k, h, r, x: [(0, h, r, x + 14400 * 1000)], **P)
flow('message 4: jumps', 0, 19, stamp=lambda k, h, r, x: [(0, h, r, x + 5000 * (k > 0))], **SOFT); flow('message 4: jumps back', 0, 19, stamp=lambda k, h, r, x: [(0, h, r, x - 5000 * (k > 0))], **SOFT); flow('message 4: a small step', 0, 0, stamp=lambda k, h, r, x: [(0, h, r, x + 200 * (k > 0))], **P)
flow('message 4: restarted', 0, 19, stamp=lambda k, h, r, x: [(0, h, 1, x)] if k == 0 else [(0, h, 0, x), (20 * MS, h + 20 * MS, 1, 0.0)], **SOFT)
# the two limits of 7.2: the device 60 ms further than message 4 says, and exactly where it says (the simulated one is 28 ms further by itself)
flow('message 4: the device is 60 ms further', 0, 0, 0, stamp=lambda k, h, r, x: [(32 * MS, h + 32 * MS, r, x)], **P); flow('message 4: the device is no further', 0, 0, 0, stamp=lambda k, h, r, x: [(0, h, r, x + 1344)], **P)
flow('message 4: 64 at once', 0, 0, stamp=first(lambda h, r, x: [(0, h, r, x)] * 64), **P); flow('message 4: comes before the response', 0, 0, 0, send=on(1, None, lambda m: [(80 * MS, m)]), **P)
flow('message 4: of another device too', 0, 0, 0, stamp=lambda k, h, r, x: [(0, h, r, x + 99999, 0x25), (MS, h, r, x), (2 * MS, h, 1, 0.0, 0x3F)], **P); flow('message 4: of another device only', 0, 17, stamp=lambda k, h, r, x: [(0, h, r, x, 0x25)], **SOFT)

# ---- while it plays or records
flow('START_IO: no response', 0, 12, send=on(1, 0, lambda m: []), **P); flow('STOP_IO: no response', 0, 12, send=on(3, 0, lambda m: []), **P)
flow('STOP_IO: status', 0, 13, send=on(3, 0, patch(17, pack('<I', 5))), playkw=dict(state=5)); flow('STOP_IO: late', 0, 12, send=on(3, 0, lambda m: [(700 * MS, m)]), **P)
def status(name, dev, **kw):
    def make():
        box = {}
        c = Case(send=on(1, 0, lambda m: (box['sim'].refuse(dev), [(0, m[:17] + pack('<I', 5) + m[21:])])[1])); box['sim'] = c.sim
        if c.up(): (c.play if dev == 0x39 else c.rec)(13, state=1); c.play(data=music(2000))
        return c.end().done()
    add(name, make)
status('START_IO: status', 0x39); status('rec: START_IO: status', 0x21)
flow('playing: completion twice', 0, 10, complete=lambda q, k, x: [(0, x), (0, x)] if q == 4 and k > 20 and x[1] == 45 else None, **P); flow('playing: count too large', 0, 14, complete=lambda q, k, x: [(0, x[:1] + [ONES] + x[2:])] if q == 4 and x[1] == 45 and k > 20 else None, **P)
flow('rec: completion twice', 0, None, 10, complete=lambda q, k, x: [(0, x), (0, x)] if q == 4 and x[1] == 45 else None); flow('rec: START_IO: no response', 0, None, 12, send=on(1, 0, lambda m: []))
flow('rec: STOP_IO: no response', 0, None, 12, send=on(3, 0, lambda m: [])); flow('rec: no message 4', 0, None, 17, stamp=lambda *a: [], reckw=dict(state=1), more=lambda c: c.eq('access', c.sim.access, 2))
def again(c): c.eq('access', c.sim.access, 2); c.play(data=music(3000))
flow('rec: no memory', 0, None, 6, alloc=lambda k, f, b: b if f == 1 else None, reckw=dict(state=1), more=again); flow('rec: memory above 4 GiB', 0, None, 6, alloc=lambda k, f, b: b if f == 1 else b + (1 << 32), reckw=dict(state=1), more=again)
keeps = on(19, 1, patch(17, pack('<I', 1)))              # what this Mac's T2 says when the address is taken back (24)
flow('rec: message 18 at the end: status', 0, None, 0, send=keeps, more=lambda c: (c.rec(), c.play()))
flow('access: status always, message 18 at the end: status', 0, 0, 0, playkw=soft, lies=on2, send=keeps, more=lambda c: (c.rec(), c.play(**soft)))
flow('rec: message 18 at the end: no response', 0, None, 12, send=on(19, 1, lambda m: []))
flow('rec: message 18: no response', 0, None, 12, send=on(19, 0, lambda m: [])); flow('rec: message 18: status', 0, None, 13, send=on(19, 0, patch(17, pack('<I', 5))), reckw=dict(state=1), more=again)
flow('rec: table is full', 0, None, 14, reckw=dict(state=1), more=again, setup=lambda s: s.table.extend([b'Extra %d' % i, 8, 1, None, 1, 1] for i in range(17)))
def dies(name, dev, err, asked, **kw):                  # the session ends while a device runs: it is stopped all the same, and nothing can be written afterwards
    def f():
        c = Case(**kw); c.up(); o = c.sim.start; seen = dict(c.sim.seen)
        def start(d):
            o(d)
            if not kw: c.sim.at(c.sim.t + 200 * MS, c.sim.queued, b'x' * 12)
        c.sim.start = start; r = c.rec(err, 48000) if dev == 0x21 else c.play(err, data=music(30000))
        c.eq('state', c.st, 5); c.eq('STOP_IO', c.sim.seen[2] - seen.get(2, 0), asked); c.eq('access', c.sim.access, 0); c.eq('mark', c.sim.mark, 7 if dev == 0x21 and kw else 3)
        if dev == 0x21: c.eq('the sign', '<mic off>' in r.text, not kw)
        return c.end().done()
    add('dies: ' + name, f)
dies('while it records', 0x21, 14, 1); dies('while it plays', 0x39, 14, 1); dies('the microphone does not stop', 0x21, 12, 1, deaf=True); dies('the speaker does not stop', 0x39, 12, 1, deaf=True)
def hung(ms, errs):
    def f():
        c = Case(hang=(150, ms)); c.up(); c.play(errs, music(48000), state=1, exact=not errs); a, b = c.sim.hung or (0, 0); c.eq('the program was stopped', bool(a), True)
        cap = c.sim.capture; begin = c.sim.runs[0][2]; at = lambda t: (t - begin) * 48000 // 1000000000 * 24
        if errs: c.eq('silence 50 ms after it goes on', any(cap[at(b + 50 * MS):]), False); c.play(data=music(3000)) 
        if ms == 1000:                                  # what repeats is short, and most of the ring is silent
            w = [i for i, v in enumerate(T.frames(cap[at(a):at(b)])[0]) if v]; c.eq('how much of the ring repeats', sum(1 for i in w if i >= w[-1] - c.sim.R) <= 8200, True); c.eq('it did repeat', len(w) > 9000, True)
        if ms == 300: c.prefix(cap[:at(b)], music(48000))
        return c.end().done()
    add(f'the program hangs for {ms} ms while it plays', f)
hung(50, 0); hung(300, 18); hung(1000, 18)
flow('the program hangs for 50 ms while it records', 0, None, 0, hang=(150, 50), reckw=dict(n=30000)); flow('the program hangs for 1000 ms while it records', 0, None, 18, hang=(150, 1000), reckw=dict(n=48000, state=1), more=lambda c: c.play(data=music(2000)))
# a hang after which part of the ring is new again although the clock says it cannot be: the device is 60 ms further. Whole or refused
for ms in (200, 240): flow(f'the program hangs for {ms} ms while it records', 0, None, 0, hang=(150, ms), stamp=lambda k, h, r, x: [(32 * MS, h + 32 * MS, r, x)], reckw=dict(n=40000))
for ms in range(262, 300, 6): flow(f'the program hangs for {ms} ms while it records', 0, None, {0, 18}, hang=(150, ms), stamp=lambda k, h, r, x: [(32 * MS, h + 32 * MS, r, x)], reckw=dict(n=40000, state=1))
for v in (7970, 7971, 0xFFFFFFFF): flow(f'rec: input latency {v} + 30', 0, None, 0 if v == 7970 else 14, reckw={} if v == 7970 else dict(state=1), setup=lambda s, v=v: setattr(s.microphone, 'lat', (v, 0)))
def no_sign():
    c = Case(); c.up()
    if not MODEL: c.cmd(11, 1); c.rec(5, state=1); c.eq('nothing runs', c.sim.runs, []); c.eq('no ring', [x[1] for x in c.sim.allocs.values() if x[1] == 3 and x[0] in c.sim.given], []); c.cmd(11, 0); c.rec()
    return c.end().done()
add('rec: the sign cannot be shown', no_sign)

# ---- the chip vanishes: reads give all ones, writes go nowhere
def gone(name, up, play=None, rec=None, **hooks):
    def f():
        box = {}; c = Case(**{k: (lambda *a, g=g: (box['sim'].vanish(), [])[1] if g(*a) else None) for k, g in hooks.items()}); box['sim'] = c.sim
        if c.up(up):
            if play: c.play(play, data=music(20000), exact=False)
            if rec: c.rec(rec, n=30000)
        c.eq('state', c.st, 5); return c.end().done()
    add('vanishes: ' + name, f)
for n in range(3): gone(f'mailbox message {n}', 7, mbox=lambda k, w, n=n: k == n)
gone('command 1', 9, complete=lambda q, k, x: q == 1 and k == 1); gone('device list', DEADLY, send=lambda q, k, m: q == 102); gone('after the device list', DEADLY, send=lambda q, k, m: q == 8 and k == 20); gone('access', DEADLY, send=lambda q, k, m: q == 33)
gone('START_IO', 0, DEADLY, send=lambda q, k, m: q == 1); gone('while it plays', 0, DEADLY, stamp=lambda k, h, r, x: k == 1); gone('STOP_IO', 0, DEADLY, send=lambda q, k, m: q == 3); gone('while it records', 0, None, DEADLY, stamp=lambda k, h, r, x: k == 1)
def gone_off():
    c = Case(); c.up(); c.sim.vanish(); r = c.cmd(OFF); c.among('off: state', r.st, {4, 5}); c.eq('off: CF', r.cf, 1); return c.done()
add('vanishes: before off', gone_off)
for name, kw in {'flush of 3 never done': dict(complete=lambda q, k, x: [] if q == 1 and k == 3 else None), 'buffers never come back': dict(complete=lambda q, k, x: [] if q == 4 and x[4] == 2 else None), 'access: no response': dict(send=on(33, 1, lambda m: []))}.items():
    def f(kw=kw): c = Case(**kw); c.up(); t = c.sim.now; r = c.cmd(OFF); c.eq('CF', r.cf, 1); c.eq('off: 3.2 s at most', c.sim.now - t < 3200 * MS, True); c.eq('mark', c.sim.mark & 1, 1); c.among('state', r.st, {4, 5}); c.eq('stop value', c.sim.stopped, True); w = c.sim.writes; c.cmd(OFF); c.eq('nothing more', c.sim.writes, w); return c.done()
    add('off: ' + name, f)

# ---- at random: whatever comes, no rule may be broken and nothing may crash
def fuzz(seed):
    def f():
        r = random.Random(seed); rate = r.choice((.01, .03, .1))
        def send(q, k, m):
            if r.random() > rate: return None
            b = bytearray(m); how = r.randrange(6)
            if how == 0: return []
            if how == 1: return [(0, m), (r.randrange(3 * MS), m)] if q != 104 else None
            if how == 2: return [(r.randrange(600) * MS, m)]
            if how == 3: return [(0, m[:r.randrange(len(m))])]
            if how == 4: return [(0, bytes(b) + bytes(r.randrange(200)))]
            at = r.choice((r.randrange(len(b)), r.randrange(min(21, len(b)), len(b)) if len(b) > 21 else 0)); v = r.choice((b'\xff', b'\xff' * 8, b'\0', b'\x7f', bytes([r.randrange(256)]))); b[at:at + len(v)] = v; return [(0, bytes(b[:4096]))]
        def complete(q, k, x):
            if r.random() > rate / 10: return None
            i = r.randrange(1, 5); x[i] = r.choice((0, 1, x[i] + 1, 65535)); return [(0, x)]
        c = Case(seed=seed, setup=smaller, send=send, complete=complete); every = set(range(22))
        if c.up(every, {0, 1, 5}):
            for _ in range(2):
                if c.st == 1: c.play(every, state={1, 5}, exact=False, clicks=False, data=music(3000))
                if c.st == 1: c.rec(every, 2000, state={1, 5}, exact=False)
        return c.end().done()
    add(f'random {seed}', f, seed > 8)
for x in range(1, 41): fuzz(x)
fuzz(5088)                                              # BOOT comes just when a command has its tag: the later tag is sent first

# ---- the shared way (17): the firmware's driver of the channel, and a keyboard beside us (test/t2chan.py). Not for the Python model
HELLO, TURN, MEM, CLOCK, TRIED = 12, 13, 14, 15, 2 | 16                               # the mark after a good hello and no session counted
class Beside(Case):
    def __init__(s, mark=TRIED, **f): s.sim = C.Shared(mark=mark, **f); s.fails = []; s.p = T.Program(['qemu-x86_64', EXE], s.sim)
    def result(s, what, r, errs, state=None):           # 5 only if the T2 left something unanswered, or the queues are out of step
        errs = {errs} if isinstance(errs, int) else set(errs); s.among(what + ': snderr', r.err if r.cf else 0, errs)
        if r.cf and not r.err: s.fails.append(what + ': failed without a reason')
        if state is None: state = {1} if not r.cf else {5} if r.err == 10 else {0, 5} if r.err in (12, 13) else {0, 1} if r.err == 14 and what in ('play', 'rec') else {0} if r.err in DEADLY else {0, 1, 5}
        s.among(what + ': state', r.st, {state} if isinstance(state, int) else state); return not r.cf
    def up(s, errs=0, state=None): return s.result('up', s.cmd(UP), errs, state)
    def hello(s, errs=0, state=0):
        a = s.sim.f3; r = s.cmd(HELLO); s.result('hello', r, errs, state); s.eq('hello: function 3 is left alone', s.sim.f3, a); return r
    def off(s, state=0): r = s.cmd(OFF); s.eq('off: CF, state', (r.cf, r.st), (int(state == 5), state)); return r
    def dead(s):                                        # no call and no write any more
        n, w = len(s.sim.calls), s.sim.writes; s.cmd(POLL, 5, 30000); r = s.cmd(PLAY, 0, 0, music(100)); s.eq('play when dead', (r.cf, r.err, r.st), (1, 5, 5)); r = s.cmd(UP); s.eq('up when dead', (r.cf, r.err, r.st), (1, 5, 5))
        s.cmd(HELLO); s.cmd(OFF); s.eq('dead: calls, writes', (len(s.sim.calls), s.sim.writes), (n, w))
    def end(s):
        s.cmd(POLL, 5, 10000)
        if s.st == 1: s.off()
        if s.st == 0: n = len(s.sim.calls); s.cmd(POLL, 3, 30000); r = s.cmd(OFF); s.eq('at the end: state', (r.cf, r.st), (0, 4)); s.eq('at the end: calls', len(s.sim.calls), n)
        elif s.st == 5: s.dead()
        return s
def beside(name, f, slow=False): MODEL or add('shared: ' + name, f, slow)
def session(name, up=0, play=None, rec=None, slow=False, playkw={}, reckw={}, more=None, first=None, upstate=None, **fault):
    fault.setdefault('setup', smaller)
    def f():
        c = Beside(**fault)
        if first: first(c)
        if c.up(up, upstate):
            if play is not None: c.play(play, **playkw)
            if rec is not None and c.st == 1: c.rec(rec, **reckw)
        if more: more(c)
        return c.end().done()
    beside(name, f, slow)

def usual():
    c = Beside(mark=0); r = c.cmd(LOOK); c.eq('look', (r.cf, r.rax, r.st, r.err), (0, 4, 0, 0)); c.eq('look: calls, reads of the mailbox', (c.sim.calls, [x for x in c.sim.log if x[2] in (T.BOX, T.DOOR)]), ([], []))
    r = c.cmd(UP); c.eq('up before hello', (r.cf, r.err, r.st, c.sim.calls), (1, 5, 0, []))
    r = c.hello(); c.eq('mark', c.sim.mark, 0x11A)
    for d in c.sim.devs: c.eq('hello: prints ' + d.name.decode(), d.name.decode() in r.text, True)
    c.up(); c.play(); c.rec(); c.play(data=square(4000)); c.off(); c.eq('mark', c.sim.mark, 0x21A); c.up(); c.cmd(POLL, 100, 5000); c.play(); c.rec(n=2000); c.off(); c.hello(); c.eq('mark', c.sim.mark, 0x41A)
    d = c.cmd(VARS).data; raw = c.sim.micraw; n = c.sim.micframe; c.eq('variables: recording left', any(raw[i * n:i * n + 12] in d for i in range(0, len(raw) // n - 2) if any(raw[i * n:i * n + 12])), False)
    k = len(c.sim.calls); r = c.cmd(UP); c.eq('a fifth session', (r.cf, r.err, r.st, len(c.sim.calls)), (1, 23, 0, k)); r = c.cmd(HELLO); c.eq('a fifth hello', (r.cf, r.err, r.st, len(c.sim.calls)), (1, 23, 0, k)); c.eq('numbers', c.sim.numbers, 54); return c.end().done()
beside('hello, up, play, rec, off, again, four times at most', usual)
def counted():                                          # sessions of earlier copies of fumeos count
    c = Beside(mark=0x31A); c.hello(); r = c.cmd(UP); c.eq('up', (r.cf, r.err, r.st), (1, 23, 0)); return c.end().done()
beside('three sessions of an earlier copy', counted)
def idle():                                             # while nothing runs the firmware is asked every 20 ms, not more
    c = Beside(); c.up(); n = len(c.sim.calls); c.cmd(POLL, 200, 2000); c.eq('calls in 400 ms', 30 <= len(c.sim.calls) - n <= 60, True); return c.end().done()
beside('polls while idle', idle)

# opening
def opening(name, kind, k, answer, err, state, calls, **kw):
    def f():
        c = Beside(cmd=lambda q, n: answer if (q, n) == (kind, k) else None, **kw); c.hello(err, state)
        if calls is not None: c.eq('calls', c.sim.calls, calls)
        if state == 0 and err: c.eq('mark', c.sim.mark & 0xFF, 0x1A); c.hello()
        return c.end().done()
    beside('open: ' + name, f)
for q, n in (('out', 0), ('in', 1)):
    for kind, what in (('cq', 'completion queue'), ('sq', 'queue')):
        m = f'{what} {q}: '; back = [0x10] if q == 'out' else [0x10, 0x10, 0x28]; left = [0x10] * (n + 1)
        opening(m + 'refused', kind, n, [(MS, 1)], 22, 0, back); opening(m + 'refused after 300 ms', kind, n, [(300 * MS, 1)], 22, 0, back); opening(m + 'silence', kind, n, [], 22, 5, left)
        opening(m + 'after 450 ms', kind, n, [(450 * MS, 0)], 0, 0, None); opening(m + 'after 700 ms', kind, n, [(700 * MS, 0)], 22, 5, left, mixed=True)
opening('the queue out is refused, late', 'sq', 0, [(450 * MS, 1)], 22, 5, [0x10])
def stuck():
    c = Beside(cmd=lambda q, n: [(MS, 1)] if (q, n) == ('sq', 1) else [] if q == 'unsq' else None); c.hello(22, 5); c.eq('calls', c.sim.calls, [0x10, 0x10, 0x28]); return c.end().done()
beside('open: in refused, and out does not go away', stuck)
for n in (3, 4):
    def f(n=n): c = Beside(empty=n); c.hello(22, 5); return c.end().done()
    beside(f'open: queue {n}: yes, but there is none', f)
def nomem(): c = Beside(alloc=lambda k, f, b: None if k == 0 else b); c.hello(6); c.eq('calls, mark', (c.sim.calls, c.sim.mark), ([], TRIED)); c.hello(); return c.end().done()
beside('open: no memory', nomem)

# closing: after every number of completions, or the driver would leave its completion queue registered
def counts(a, b, n):
    for i in range(0, n, 4):
        def f(i=i):
            c = Beside()
            for j in range(i, min(i + 4, n)):
                c.up(); note = message(b'N\0\0\0', 3, 0x25, 13, pack('<QIII', 0x26, 0, T.OUTP, T.JACK)); boot = message(b'B\0\0\0', 3, 0, 104, bytes(8)); m = (note, boot)[b]
                for _ in range(j): c.sim.queued(m); c.cmd(POLL, 1, 21000)
                c.off()
            return c.end().done()
        beside(f'close: after {i} to {i + 3} more {a}', f)
counts('messages in', 0, 48); counts('messages in and out', 1, 48)
def closing(name, state=5, mute=None, **kw):
    def f():
        c = Beside(**kw); c.up(); t = c.sim.now; c.sim.mute = bool(mute); r = c.off(state); c.eq('off: 4.2 s at most', c.sim.now - t < 4200 * MS, True); return c.end().done()
    beside('close: ' + name, f)
closing('the T2 is silent', mute=True); closing('access: no response', send=on(33, 1, lambda m: [])); closing('access: status', send=on(33, 1, patch(17, pack('<I', 5))))
for n in (0, 1):
    for kind in ('flush', 'unsq', 'uncq'):
        closing(f'{kind} {n}: no answer', cmd=lambda q, k, n=n, kind=kind: [] if (q, k) == (kind, n) else None); closing(f'{kind} {n}: after 450 ms', cmd=lambda q, k, n=n, kind=kind: [(450 * MS, 0)] if (q, k) == (kind, n) else None)
        closing(f'{kind} {n}: after 200 ms', 0, cmd=lambda q, k, n=n, kind=kind: [(200 * MS, 0)] if (q, k) == (kind, n) else None); closing(f'{kind} {n}: after 700 ms', cmd=lambda q, k, n=n, kind=kind: [(700 * MS, 0)] if (q, k) == (kind, n) else None, mixed=True)
aborted = lambda f: lambda q, k, x: f(q, x) if x[4] == 2 else None
closing('nothing comes back', complete=aborted(lambda q, x: [])); closing('all but one come back', complete=aborted(lambda q, x: [] if x[3] == 7 else None)); closing('they come back late', 0, complete=aborted(lambda q, x: [(400 * MS, x)])); closing('they come back as good', 0, complete=aborted(lambda q, x: [(0, x[:4] + [0, 0])]))
closing('one comes back twice', complete=aborted(lambda q, x: [(0, x), (0, x)] if x[3] == 7 else None))
def full():                                             # twenty answers wait, and the T2 takes none
    box = {}; c = Beside(complete=lambda q, k, x: [] if q == 3 and box.get('on') else None); c.up(); box['on'] = 1
    for _ in range(30): c.sim.queued(message(b'B\0\0\0', 3, 0, 104, bytes(8))); c.cmd(POLL, 1, 21000)
    c.eq('out', len(c.sim.fw[3].out), 20); c.eq('off', c.cmd(OFF).st, 5); return c.end().done()
beside('close: the queue out is full and stuck', full)

# the T2 refuses to give up its access, and has it still
def denied(name, state, errs, how, mark=None, **kw):
    def f():
        box = dict(n=0)
        def no(k, v):
            if v or k < kw['k'] or box['n'] >= kw.get('times', 99): return False
            box['n'] += 1; return True
        c = Beside(denies=no, setup=smaller); c.up(); how(c, errs, state); c.eq('refused', box['n'] > 0, True); c.eq('state', c.st, state)
        c.eq('mark', c.sim.mark & 7, {0: 2, 1: 1, 5: 3}[state]); c.eq('access', c.sim.access, 0 if state == 0 else 2)
        if state == 0: c.up()
        if state != 5: c.rec(); c.play(data=music(2000))
        return c.end().done()
    beside('refuses: ' + name, f)
def noise(c, errs, state): c.sim.queued(b'x' * 12); r = c.cmd(POLL, 5, 10000); c.eq('snderr', r.err, errs)
def records(c, errs, state): c.rec(errs, state=state)
denied('before a recording', 5, 13, records, k=0); denied('before a recording, once', 1, 13, records, k=0, times=1); denied('after a recording', 5, 13, records, k=2); denied('after a recording, once', 0, 13, records, k=2, times=1)
denied('after an error', 5, 14, noise, k=0); denied('at /sound off', 5, 13, lambda c, e, st: c.eq('off', c.cmd(OFF).err, e), k=0)
def unanswered():                                       # the queues are well, and the end of access is not answered
    c = Beside(send=on(33, 1, lambda m: [])); c.up(); noise(c, 14, 5); c.eq('state, mark', (c.st, c.sim.mark & 7), (5, 3)); return c.end().done()
beside('close: after an error, access: no response', unanswered)
def nomark():
    c = Beside(nomark=1); c.hello(6); c.eq('calls, mark', (c.sim.calls, c.sim.mark), ([], TRIED)); c.hello(); c.eq('mark', c.sim.mark, 0x11A); return c.end().done()
beside('open: no memory for the mark', nomark)
# an error just while /sound off waits: one end, not two
for name, kw in {'a message of 12 bytes': {}, 'a status in': dict(q=4), 'a status out': dict(q=3)}.items():
    def f(kw=kw):
        box = {}
        def send(q, k, m):
            if not box.get('on') or q != 33: return None
            box['now'] = True; return [(0, m)] if kw else [(0, b'x' * 12), (0, m)]
        def poll(q, k, r):
            if kw and box.pop('now', False) if q == kw.get('q') == 4 else box.get('on') and q == kw.get('q') == 3: box['on'] = False; r[1] = 1 << 63 | 7
        c = Beside(send=send, poll=poll); c.up(); box['on'] = True; r = c.cmd(OFF); c.eq('off: CF, snderr, state', (r.cf, r.err, r.st), (1, 9 if kw else 14, 0)); c.eq('mark', c.sim.mark, 0x11A)
        c.eq('destroyed', c.sim.calls.count(0x28), 2); box.clear(); c.up(); c.play(data=music(2000)); return c.end().done()
    beside('off: ends by ' + name, f)
def off_says():
    box = {}; c = Beside(send=lambda q, k, m: [(0, b'x' * 12), (0, m)] if q == 33 and box.get('on') else None); c.up(); box['on'] = True; t = c.cmd(10, 0, ord('y'), b' off').text
    c.eq('says why', 'senseless' in t and 'not begun' in t and 'Restart the Mac' not in t and 'restart the Mac' not in t, True); return c.end().done()
beside('off: ends by an error, what it says', off_says)
# the time limits. What the firmware's own events take is not the command's time
def held(which, n):
    def f():
        c = Beside(events=lambda k, i: 450 * MS if (k, i) == (which, n) else 0); c.hello(); c.eq('mark', c.sim.mark, 0x11A); return c.end().done()
    beside(f'events take 450 ms after call {which:x}h number {n}', f)
for which in (0x10, 0x30, 0x28): held(which, 0); held(which, 1)
def held_no(): c = Beside(events=lambda k, i: 450 * MS if (k, i) == (0x10, 0) else 0, cmd=lambda q, n: [(MS, 1)] if (q, n) == ('cq', 0) else None); c.hello(22, 0); c.hello(); return c.end().done()
beside('events take 450 ms after a queue was refused', held_no)
def held_long():                                        # the second flush would begin after three seconds
    box = {}; c = Beside(events=lambda k, i: 3100 * MS if (k, i) == (0x30, 0) else 0); c.up(); n = len(c.sim.calls); c.off(5); c.eq('calls', [x for x in c.sim.calls[n:] if x not in (0x18, 0x20)], [0x30]); return c.end().done()
beside('close: events take three seconds', held_long)
def slowest():                                          # every step is only just fast enough: together they are not
    box = {}; late = lambda n: lambda m: [(485 * MS, m)]
    def cmd(kind, n): return {'flush': [(370 * MS, 0)], 'unsq': [(170 * MS, 0)], 'uncq': [(170 * MS, 0)]}.get(kind)
    c = Beside(setup=smaller, cmd=cmd, send=lambda q, k, m: [(485 * MS, m)] if box.get('on') and q in (3, 33) else None, complete=lambda q, k, x: [(485 * MS, x)] if q == 4 and x[4] == 2 else [(1350 * MS, x)] if q == 3 and box.get('on') else None)
    c.up(); o = c.sim.start
    def start(d): o(d); c.sim.at(c.sim.t + 200 * MS, ends)
    def ends(): box['on'] = c.sim.t; c.sim.queued(b'x' * 12)
    c.sim.start = start; c.play(14, data=music(30000), state=5); t = box['on']; late = [x for x, w in zip(c.sim.times, c.sim.calls) if w in (0x28, 0x30)]
    c.eq('mark', c.sim.mark & 7, 3); c.eq('calls', [w for w in c.sim.calls if w in (0x28, 0x30)], [0x30, 0x30, 0x28]); c.eq('none after 3 s', max(late) - t < 3010 * MS, True); c.eq('4.2 s at most', c.sim.now - t < 4200 * MS, True); return c.end().done()
beside('close: every step just fast enough', slowest)
# a program's time limit cuts off a call for good, or the end of a session around it
def cuts(name, what, n, first, silent=False):
    def f():
        box = {}
        def cut(w):
            if box.get('on') and w == what: box['on'] -= 1; return box['on'] == 0
        c = Beside(cut=cut, send=on(33, 1, lambda m: []) if silent else None or (lambda *a: None)); c.up(); c.sim.queued(b'x' * 12) if what != 0x18 else c.sim.queued(message(b'B\0\0\0', 3, 0, 104, bytes(8)))
        box['on'] = n; r = c.cmd(POLL, 1, 21000); c.eq('it was cut off', box['on'], 0); k = len(c.sim.calls)
        if first == 'typed': t = c.cmd(10, 0, ord('y'), b' off').text; c.eq('says restart', 'Restart the Mac' in t, True); c.st = 5
        else: r = c.cmd(first, 1, 21000)
        c.cmd(POLL, 1, 21000); c.eq('state', c.st, 5); c.eq('no call', len(c.sim.calls), k); c.eq('mark', c.sim.mark, 0x11B); return c.end().done()
    beside('cut off: ' + name, f)
for w, name in ((0x30, 'flush'), (0x28, 'destroy'), (0x20, 'poll'), (0x18, 'submit'), ('restore', 'the events after a call')): cuts(name, w, 1, POLL); cuts(name + ', then off', w, 1, OFF)
cuts('the second destroy', 0x28, 2, 'typed'); cuts('the end waits for the T2', 'stall', 5, POLL, True); cuts('the end waits for the T2, then off', 'stall', 5, OFF, True)
def turns():                                            # the clock interrupt's turn runs on a small stack: no call from there, whatever waits
    c = Beside(); c.up(); n = len(c.sim.calls); c.sim.queued(message(b'B\0\0\0', 3, 0, 104, bytes(8))); c.cmd(TURN, 30, 21000); c.eq('calls from the turn', len(c.sim.calls) - n, 0)
    a = c.sim.alive; c.cmd(POLL, 2, 21000); c.eq('answered afterwards', c.sim.alive - a, 1); c.play(data=music(2000)); return c.end().done()
beside('the turn from the clock interrupt', turns)
def turns_own(): c = Case(); c.up(); n = len(c.sim.log); c.cmd(TURN, 10, 100000); c.eq('the T2 is looked after', len(c.sim.log) - n >= 20, True); return c.end().done()
if not MODEL: add('the turn from the clock interrupt', turns_own)
# sound for programs (21): stm_put as the service calls it, the turns in between as the clock gives them
PUT, DONE = 16, 17
def stream(name, f, shared=True, slow=False, **fault):
    def g():
        c = Beside(**fault) if shared else Case(**fault); c.up(); f(c); return c.end().done()
    (beside if shared else add)('stream: ' + name, g, slow)
def heard(c, n0, data, gaps=0):                         # exactly what was given, once, filtered and limited, without fades
    cap = c.sim.capture[n0:]; ch = T.frames(cap); c.fails += [f'stream: {x}' for x in T.judge(cap, False)]; v = struct.unpack(f'<{len(data) // 2}h', data)
    want = [[max(-T.CAP, min(T.CAP, round(y * 6554 / 256))) for y in T.bfilter(v[i::2], T.HP300)] for i in (0, 1)]; n = len(want[0])
    e0 = next(i for i in range(n) if abs(want[0][i]) > 50); g0 = next((i for i in range(len(ch[0])) if abs(ch[0][i]) > 50), None)
    if g0 is None: c.fails.append('stream: nothing was heard'); return
    bad = [i for i in range(n) if g0 - e0 + i >= len(ch[0]) or abs(ch[0][g0 - e0 + i] - want[0][i]) > 2 or abs(ch[3][g0 - e0 + i] - want[1][i]) > 2]
    if gaps == 0: c.eq('stream: frames that differ', (len(bad), bad[:1]), (0, []))
    else: c.eq('stream: it was cut', len(bad) > 0, True)
def feed(c, data, turn=8000, turns=2):      # a game: a picture takes `turns` ticks, then it tops up to 9600 frames
    i = 0; f = data
    while i < len(f):
        r = c.cmd(PUT); c.eq('left: no error', r.rax != 0xFFFFFFFF, True)
        if r.rax == 0xFFFFFFFF: return
        k = max(0, 9600 - r.rax) * 4 if c.sim.runs and c.st == 2 else 9600 * 4
        if k: r = c.cmd(PUT, 0, 0, f[i:i + k]); c.eq('taken', r.rax, len(f[i:i + k]) // 4); i += r.rax * 4
        c.cmd(TURN, turns, turn)
    for _ in range(100):
        r = c.cmd(PUT)
        if r.rax == 0: break
        c.cmd(TURN, 2, turn)
    c.eq('it ends', r.rax, 0)
def game(c): n0 = len(c.sim.capture); d = music(40000); feed(c, d); c.cmd(DONE); c.eq('state', c.st, 1); heard(c, n0, d)
stream('a game', game); stream('a game, the own way', game, shared=False)
stream('a game, access refused', game, lies=lambda k, v: v == 2); stream('a game, no time and never restarted', game, lies=lambda k, v: v == 2, stamp=lambda k, h, r, x: [(0, 0, 0, x)])
def twice(c): game(c); c.play(data=music(3000)); game(c); c.eq('runs', len(c.sim.runs), 3)
stream('two programs, and /sound test between', twice)
def full(c):                                            # more than fits, and then only the clock
    n0 = len(c.sim.capture); d = music(60000); r = c.cmd(PUT, 0, 0, d[:32768 * 4]); c.eq('taken', r.rax, 32768); i = r.rax; r = c.cmd(PUT, 0, 0, d[:400]); c.eq('hardly room', r.rax < 100 + 1, True); extra = r.rax
    c.cmd(TURN, 200, 8000); c.eq('all is out', c.cmd(PUT).rax, 0); c.cmd(DONE); heard(c, n0, d[:32768 * 4] + d[:extra * 4])
stream('more than fits', full, lazy=1)
def alone(c):                                           # a program that computes for 15 s: no call from the turn, but one look a second
    c.cmd(PUT, 0, 0, music(5000)); n = len(c.sim.calls); c.cmd(TURN, 40, 8000); c.eq('no calls for half a second', len(c.sim.calls), n); c.cmd(TURN, 1500, 8000); k = sum(w == 0x18 for w in c.sim.calls[n:]); c.eq('looks', len(c.sim.calls) > n, True); r = c.cmd(PUT); c.eq('still good', r.rax, 0); c.cmd(DONE); c.eq('state', c.st, 1)
stream('a program that only computes', alone, lazy=1)
def lazy(c):                                            # nobody has a turn for 200 ms: silence, no sound twice, and on
    d = music(12000); n0 = len(c.sim.capture); c.cmd(PUT, 0, 0, d); c.cmd(TURN, 4, 8000); c.cmd(TURN, 1, 200000); c.cmd(TURN, 60, 8000); c.eq('left', c.cmd(PUT).rax, 0); c.cmd(DONE); heard(c, n0, d, 1)
    x = T.frames(c.sim.capture[n0:])[0]; c.eq('frames with sound', abs(sum(map(bool, x)) - 12000) < 2500, True)
stream('no turn for 200 ms', lazy, lazy=1)
def ask(c): r = c.cmd(PUT); c.eq('only a question', (r.rax, len(c.sim.runs), r.st), (0, 0, 1)); c.cmd(DONE)
stream('only a question', ask)
def mute(c):
    r = c.cmd(PUT, 0, 0, music(500)); c.eq('refused', r.rax, 0xFFFFFFFF); t = c.sim.now; r = c.cmd(PUT, 0, 0, music(500)); c.eq('refused again, at once', (r.rax, c.sim.now - t < 50 * MS, len(c.sim.runs)), (0xFFFFFFFF, True, 1)); c.cmd(DONE); c.eq('state', c.st, 1)
    c.sim.f.pop('stamp'); game(c)
stream('no message 4, and the next program', mute, stamp=lambda *a: [])
def jump(c):
    c.cmd(PUT, 0, 0, music(30000)); c.cmd(TURN, 100, 8000); c.cmd(POLL, 40, 6000); r = c.cmd(PUT, 0, 0, music(500)); c.eq('it ended', r.rax, 0xFFFFFFFF); c.cmd(DONE); c.eq('state', c.st, 1)
stream('message 4 jumps', jump, lazy=1, stamp=lambda k, h, r, x: [(0, h, r, x + 5000 * (k > 1))])
def killed(c): c.cmd(PUT, 0, 0, music(30000)); c.cmd(TURN, 10, 8000); c.cmd(DONE); c.eq('state', c.st, 1); n = len(c.sim.capture); c.cmd(POLL, 60, 10000); c.eq('silence', any(c.sim.capture[n:]), False)
stream('the program is stopped', killed)
def notup():
    c = Beside(); r = c.cmd(PUT, 0, 0, music(500)); c.eq('refused', (r.rax, r.st, len(c.sim.calls)), (0xFFFFFFFF, 0, 0)); c.cmd(DONE); c.eq('no calls', len(c.sim.calls), 0); return c.end().done()
beside('stream: sound is not up', notup)
def trial(how, good):                                   # tc_mem of fumeos: 1 no memory, 2 to 7 a mapping that is refused, elsewhere, short; 5 to 7 elsewhere for a small one
    def f():
        c = Beside(); r = c.cmd(MEM, how); v = [struct.unpack_from('<4Q', r.data, i) for i in range(0, len(r.data), 32)]; c.eq('CF', r.cf, int(not good)); c.eq('memory asked for', v[0], (1, 6, 46, (1 << 32) - 1))
        maps = [x[1:] for x in v if x[0] == 3]; c.eq('unmapped, at which level', [x[1:3] for x in v if x[0] == 4], [(0x4D41, 16)] * (len(maps) - (how == 2)))
        if good: c.eq('maps', maps, [(1, 0x6000, 81920), (0, 0x1A000, 81920), (1, 0x6000, 29), (0, 0x1A000, 29)])
        c.eq('given back', [x[1:3] for x in v if x[0] == 2], [(46, 0)] if not good and how != 1 else []); return c.done()
    beside(f'the trial mapping, {how}', f)
for how in range(8): trial(how, not how)

# silence at every stage, the memory is never freed; and an audio service that does not answer while the queues do
def quiet(): c = Beside(noalive=True); c.hello(11); c.sim.f['noalive'] = False; c.hello(); c.up(); c.play(data=music(2000)); return c.end().done()
beside('no ALIVE, and then a good session', quiet)
def silent(name, when, err, run=None, asked=None):
    def f():
        box = {}
        def send(q, k, m):
            if when(q, k, m): box['s'].mute = True; return []
        c = Beside(send=send); box['s'] = c.sim
        if run is None: c.hello(err, 5)
        else:
            c.up(); r = c.play(err, data=music(20000), state=5, exact=False) if run == 3 else c.rec(err, 30000, state=5)
            if run == 4: c.eq('the sign stays', '<mic off>' in r.text, False); c.eq('mark', c.sim.mark & 7, 7); c.eq('bus master', c.sim.cmdreg[3] & 4, 0)
        return c.end().done()
    beside('silence: ' + name, f)
silent('from the start', lambda q, k, m: q == 104, 11); silent('in the device list', lambda q, k, m: q == 102, 12); silent('in the properties', lambda q, k, m: q == 8 and k == 9, 12)
silent('while it plays', lambda q, k, m: q == 3, 12, 3); silent('while it records', lambda q, k, m: q == 3, 12, 4)

# what poll says
def says(name, f, err=10, state=5, **kw): session('poll: ' + name, err, upstate=state, poll=f, **kw)
def tok(q, n, f):
    def g(num, k, r):
        if (num, k) == (q, n): f(r)
    return g
for q in (3, 4):
    for name, f in {'token 0': lambda r: r.__setitem__(0, 0), 'the token before': lambda r: r.__setitem__(0, r[0] - 1), 'the one after': lambda r: r.__setitem__(0, r[0] + 1), 'of the other queue': lambda r: r.__setitem__(0, r[0] ^ 7 << 28), 'a foreign token': lambda r: r.__setitem__(0, 0x1234), 'half a token': lambda r: r.__setitem__(0, r[0] & ONES)}.items(): says(f'queue {q}: {name}', tok(q, 2, f))
    for st in (T.ONES, 1 << 63, 1 << 63 | 7, 1 << 63 | 0x15, 1 << 63 | 5, 1, 256): says(f'queue {q}: status {st:x}h', tok(q, 2, lambda r, st=st: r.__setitem__(1, st)), 9, 0)
    says(f'queue {q}: another result word', tok(q, 2, lambda r: r.__setitem__(3, (1 << 64) - 1)), 0, 1)
for n in (0, 12, 20, 4097, (1 << 32) + 29, (1 << 64) - 1): says(f'{n} bytes', tok(4, 2, lambda r, n=n: r.__setitem__(2, n)), 14, 0)
def again(c):                                           # after a clean end the next session begins from nothing
    if c.st == 0: c.sim.f.pop('poll'); c.up(); c.play(data=music(2000)); c.rec()
session('poll: a status, and then a good session', 9, poll=tok(4, 30, lambda r: r.__setitem__(1, 1 << 63 | 7)), more=again)
session('queue out: slow for a while', 0, 0, complete=lambda q, k, x: [(30 * MS, x)] if q == 3 else None, playkw=dict(data=music(6000)))

# time: nobody tells the T2 ours. That of receipt takes its place
for h in ('0', 'small', 'future', 'right'): session(f'message 4: host time {h}', 0, 0, 0, host=h, playkw=dict(data=music(16500)), reckw=dict(n=18000))
WAY = dict(playkw=dict(data=music(16500))); WAYS = dict(playkw=dict(data=music(16500), state=1))
session('message 4: none', 0, 17, stamp=lambda *a: [], **WAYS); session('message 4: one only', 0, 0, 0, stamp=lambda k, h, r, x: [(0, h, r, x)] if k == 0 else [], reckw=dict(n=30000), **WAY)
session('message 4: never restarted', 0, 0, stamp=lambda k, h, r, x: [(0, h, 0, x)], **WAY); session('message 4: no time and never restarted', 0, 0, stamp=lambda k, h, r, x: [(0, 0, 0, x)], **WAY)
session('message 4: never restarted, and the frames do not fit', 0, 17, stamp=lambda k, h, r, x: [(0, h, 0, x + 100 * k)], **WAYS); session('message 4: one of the run before, then the right one', 0, 0, stamp=first(lambda h, r, x: [(0, h, 0, 28800.0), (MS, h, r, x)]), **WAY)
session('message 4: on its way for 20 ms', 0, 0, 0, stamp=lambda k, h, r, x: [(20 * MS, h, r, x)], reckw=dict(n=20000), **WAY)
session('message 4: jumps', 0, 19, stamp=lambda k, h, r, x: [(0, h, r, x + 5000 * (k > 0))], **WAYS); session('message 4: jumps back', 0, 19, stamp=lambda k, h, r, x: [(0, h, r, x - 5000 * (k > 0))], **WAYS)
session('message 4: restarted', 0, 19, stamp=lambda k, h, r, x: [(0, h, 1, x)] if k == 0 else [(0, h, 0, x), (20 * MS, h, 1, 0.0)], **WAYS)
session('message 4: 64 at once', 0, 0, stamp=first(lambda h, r, x: [(0, h, r, x)] * 64), **WAY); session('message 4: comes before the response', 0, 0, 0, send=on(1, None, lambda m: [(80 * MS, m)]), **WAY)
for name, x in (('negative', -1.0), ('not whole', 0.5), ('no number', math.nan)): session(f'message 4: always {name}', 0, 17, stamp=lambda k, h, r, x, y=x: [(0, h, r, y)], **WAYS)
def lying(k0, errs):                                    # a message that lay there for 25 ms because the program stood still
    def f():
        c = Beside(setup=smaller); c.up(); o = c.sim.stamp; came = []
        def stamp(d, run, k, host):
            o(d, run, k, host); came.append(k)
            if k == k0: c.sim.pause = 25 * MS
        c.sim.stamp = stamp; r = c.play(errs, data=music(18000), state=1)       # over before number 2 comes
        if not errs:                                    # where fumeos has the device, and where it was: a late message must not move it
            t, f = struct.unpack('<QQ', c.cmd(CLOCK).data); c.eq('number 2 did not come', came, [0, 1])
            c.eq('the clock is right within 10 ms', abs((t - c.sim.runs[-1][2]) * 48000 // 10 ** 9 - f - 1440) <= 480, True)
        return c.end().done()
    beside(f'message 4: number {k0} lay there for 25 ms', f)
lying(0, 18); lying(1, 0)
for ms, e in ((50, 0), (300, 18), (1000, 18)): session(f'the program hangs for {ms} ms while it plays', 0, e, hang=(150, ms), playkw=dict(data=music(48000), exact=not e, state=1), more=lambda c: c.play(data=music(2000)))
for ms, e in ((50, 0), (300, 18), (1000, 18)): session(f'the program hangs for {ms} ms while it records', 0, None, e, hang=(150, ms), reckw=dict(n=30000 if not e else 48000, state=1))

# the end of a running device; function 3 as we found it; the gate
def stops(name, dev, err, state, **kw):
    def f():
        c = Beside(**kw); c.up(); o = c.sim.start; seen = c.sim.seen[2]
        def start(d):
            o(d)
            if not kw: c.sim.at(c.sim.t + 200 * MS, c.sim.queued, b'x' * 12)
        c.sim.start = start; r = c.rec(err, 48000, state=state) if dev == 0x21 else c.play(err, data=music(30000), state=state)
        c.eq('STOP_IO', c.sim.seen[2] - seen, 1); c.eq('bus master', c.sim.cmdreg[3] & 4, 0); c.eq('mark', c.sim.mark & 7, 2 if state == 0 else 7 if dev == 0x21 else 3)
        if dev == 0x21: c.eq('the sign goes', '<mic off>' in r.text, state == 0)
        if state == 0: c.sim.start = o; c.up(); c.rec(); c.play(data=music(2000))
        return c.end().done()
    beside('dies: ' + name, f)
stops('while it records', 0x21, 14, 0); stops('while it plays', 0x39, 14, 0); stops('the microphone does not stop', 0x21, 12, 5, deaf=True); stops('the speaker does not stop', 0x39, 12, 5, deaf=True)
for r in (2, 4, 6): session(f'function 3 has command {r}', 0, 0, 0, setup=setup(cmdreg={3: r}), playkw=dict(data=music(2000)))
for name, op, place, off, v in (('doorbell', SWR, 0x12, 0x4400C, 1), ('time', SWR, 0x14, 0xC008, 0), ('mailbox', SWR, 0x14, 0x820, 0), ('command of function 1', SWR, 0x10, 4, 6), ('bus master of function 3', SWR, 0x30, 4, 6), ('read the mailbox', SRD, 0x14, 0x108, 0), ('read the time', SRD, 0x14, 0xC000, 0)):
    def f(op=op, place=place, off=off, v=v): c = Beside(); c.cmd(LOOK); c.up(); r = c.cmd(op, place, off, pack('<I', v) if op == SWR else b''); c.eq('CF, snderr, state', (r.cf, r.err, r.st), (1, 21, 0)); return c.end().done()
    beside('access: ' + name, f)
def vanished(name, when):
    def f():
        box = {}; c = Beside(send=lambda q, k, m: (box['s'].vanish(), [])[1] if when(q, k) else None); box['s'] = c.sim; c.up({9, 10, 11, 12, 14, 21, 0}, {0, 1, 5})
        if c.st == 1: c.play(DEADLY, data=music(20000), exact=False, state=5)
        c.eq('state', c.st, 5); return c.end().done()
    beside('vanishes: ' + name, f)
vanished('device list', lambda q, k: q == 102); vanished('START_IO', lambda q, k: q == 1); vanished('STOP_IO', lambda q, k: q == 3)

# the look
def looks(name, verdict, **kw):
    def f():
        c = Beside(**kw); r = c.cmd(LOOK); c.eq('look: CF, verdict', (r.cf, r.rax), (0, verdict)); e = (0, 3, 4, 2, 0)[verdict]; c.eq('look: snderr', r.err, e); c.eq('look: reads', [x for x in c.sim.log if x[2] in (T.BOX, T.DOOR)], [])
        if e:
            for op in (UP, HELLO): r = c.cmd(op); c.eq(f'operation {op}', (r.cf, r.err, r.st), (1, e, 0))
            c.eq('calls, writes', (c.sim.calls, c.sim.writes), ([], 0))
        return c.end().done()
    beside('look: ' + name, f)
K = 1 | 2 | 32
looks('as expected', 4); looks('a keyboard elsewhere, a question open', 4, who=K | 4 | 8); looks('another version of the driver', 1, who=1 | 2 | 128); looks('a driver holds function 3', 1, who=K | 16); looks('nobody can say who holds function 3', 2, who=K | 64 | 8)
for n, kw in {'function 1 sleeps': dict(power={1: 3}), 'function 3 sleeps': dict(power={3: 3}), 'function 1 does not decode': dict(cmdreg={1: 4}), 'function 1 is no bus master': dict(cmdreg={1: 2}), 'function 0 is no bus master': dict(cmdreg={0: 2})}.items(): looks(n, 2, setup=setup(**kw))
looks('function 3 is missing', 3, setup=setup(ids={3: None}))
for m in (0x119, 0x11B, 0x11F): looks(f'mark {m:x}h', 2, mark=m)
def not_needed(): c = Case(); r = c.cmd(HELLO); c.eq('hello on a free T2', (r.cf, r.err, r.st, c.sim.writes), (1, 5, 0, 0)); return c.end().done()
if not MODEL: add('hello is not for a free T2', not_needed)
def typed():                                            # the commands, as somebody types them
    c = Beside(mark=0); say = lambda x, y='y', far=0: (s.append(c.cmd(10, far, ord(y), x.encode()).text), s[-1])[1]; s = []
    for x, y, far, want in ((' hello', 'y', 1, 'type this at the Mac'), (' hello', 'n', 0, 'no\n'), ('', 'n', 1, 'SHARED'), (' up', 'y', 0, '/sound hello has to end well'), (' hello', 'y', 0, 'Does it still work'), (' up', 'y', 0, 'sound is up'), (' test', 'y', 0, '[played]'), (' tune', 'n', 0, 'no\n'), (' tune', 'y', 0, '[played 8000 ms'), (' rec', 'y', 0, 'the recording is wiped'), (' off', 'y', 0, 'Does it still work')):
        n = len(c.sim.calls); say(x, y, far); c.eq(f'/sound{x} {y}: says {want}', want in s[-1], True); c.eq(f'/sound{x} {y}: calls', len(c.sim.calls) > n, x != '' and y == 'y' and not far and want[:1] != '/')
    up, fifth = s[3], None
    for x in (' hello', ' hello', ' hello'): fifth = say(x)
    for what, t in (('up before hello', up), ('the fifth', fifth)): c.eq(what + ': no times, no question', 'in ms' in t or 'Does it still' in t, False)
    c.eq('the fifth: refused', 'four times' in fifth, True); c.eq('levels', max(abs(v) for x in T.frames(c.sim.capture) for v in x) <= T.CAP, True); return c.end().done()
beside('typed', typed, True)
def typedrec(spill):                                    # /sound rec, typed, on a T2 that refuses access and does not forget
    c = Beside(mark=0, lies=on2, send=keeps, **(dict(spill=True) if spill else {})); s = []
    for x, want in ((' hello', 'Does it still work'), (' up', 'refused access'), (' rec', '/sound test first'), (' test', '[played]'), (' rec', '[recorded ')):
        s.append(c.cmd(10, 0, ord('y'), x.encode()).text); c.eq(f'/sound{x}: says {want}', want in s[-1], True)
    c.eq('the risk is said', 'THIS T2 REFUSED ACCESS' in s[-1], True); c.eq('wiped', 'is wiped' in s[-1], True); c.eq('wrote behind the ring', 'WROTE BEHIND' in s[-1], spill)
    return c.end().done()
for x in (False, True): beside('typed rec' + (', behind the ring' if x else ''), lambda x=x: typedrec(x), True)
for name, a in (('no memory', None), ('memory above 4 GiB', 1 << 32)): session('rec: ' + name, 0, None, 6, alloc=lambda k, f, b, a=a: b if not f else a and a + b, reckw=dict(state=1), more=lambda c: c.play(data=music(3000)))

# and what the own way is tried with, as far as mailbox, commands and the clock of the T2 are not concerned
AGAIN = re.compile(r'play: (loud|DC|one frame|Esc at poll 10)|rec: (Esc at poll 20|s16|s24l|longer|refused format: rate|no (microphone|input|message)|table is full|message 18|START|STOP|completion)|completion (in|out): (count|never|wrong|twice|status 1$|4097)|noise|BOOT|device list: |a message of|message 4 of|no devices|21 devices|property|stream list|access: |table: |'
                   r'speaker refused: (rate|no buffer|address|not in)|format: |START_IO|STOP_IO|playing|rec: input|random (\d|1\d)$')
for n, kw in FLOWS:
    if AGAIN.match(n) and not n.startswith('access: a sample'):
        if kw.get('upstate') == 5: kw = dict(kw, upstate=None)
        session(n, **kw)

def parts():                                            # routines the test build has no file for, or a double of
    def part(file, a, b):
        t = open('src/' + file).read(); i = t.index('\n' + a + ':') + 1; return t[i:t.index(b, i)]
    return part('protect.inc', 'os_tick', '\n; Exceptions') + part('bcm.inc', 'bcm_idle', '\nbcm_alive:') + part('t2chan.inc', 'tc_mem', '\ntc_known:').replace('tc_mem:', 'real_mem:', 1)
def work(name):
    t = time.time()
    if hasattr(os, 'sched_setaffinity') and not MODEL:   # both processes on one core: half the time for a request
        if not hasattr(work, 'cores'): work.cores = sorted(os.sched_getaffinity(0))
        os.sched_setaffinity(0, {random.choice(work.cores)})
    try:
        fails = CASES[name]()
        if fails is None: fails = ['the case gave no result']
    except T.Crash as e: fails = [f'THE PROGRAM DIED: {e}']
    except Exception: fails = [traceback.format_exc()]
    return name, fails, time.time() - t
def main():
    global EXE
    if not MODEL:
        if not os.path.exists('test/sound.asm'): print('FAILED: test/sound.asm is not there'); return 2
        EXE = tempfile.mkdtemp() + '/sound'
        with open(os.path.dirname(EXE) + '/parts.inc', 'w') as f: f.write(parts())
        subprocess.run(f'nasm -f bin -i src/ -i {os.path.dirname(EXE)}/ -o {EXE} test/sound.asm && chmod +x {EXE}', shell=True, check=True)
    begun = time.time(); names = [n for n in CASES if not WORDS or any(w in n for w in WORDS)]; bad = 0; slow = []
    with multiprocessing.get_context('fork').Pool(JOBS, maxtasksperchild=20) as pool:
        for name, fails, t in pool.imap(work, names):
            slow.append((t, name))
            if fails:
                bad += 1; print(f'FAIL {name}', flush=True)
                for x in list(dict.fromkeys(fails))[:6]: print('       ' + x, flush=True)
    if 'times' in os.environ.get('SOUND', ''): print(*sorted(slow)[-8:], sep='\n')
    print(f'FAILED: {bad} of {len(names)} cases' if bad else f'ok   sound: {len(names)} cases, {time.time() - begun:.0f} s' + (' (the Python model, not the driver)' if MODEL else '')); return bad > 0 or not names
if __name__ == '__main__': sys.exit(main())
