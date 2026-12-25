"""Boots fumeos from a virtual USB stick and drives it over the serial console.
ARCH=arm runs the same suite on the ARM build, in a 64-bit ARM virtual machine."""
import os, re, shutil, struct, subprocess, sys, tempfile, threading, time
sys.path.insert(0, 'test'); sys.dont_write_bytecode = True
import mock
import builtins
T_START = time.time(); _last = [T_START]
def print(*a, **k):                         # each "ok" line says how long its part took
    if a and isinstance(a[0], str) and a[0].startswith(('ok ', 'FAIL')):
        now = time.time(); a = (f'{a[0]}  [{now - _last[0]:.0f}s, {now - T_START:.0f}s in all]',) + a[1:]; _last[0] = now
    builtins.print(*a, **k, flush=True)
T = '/tmp/t'; os.makedirs(T, exist_ok=True)
sh = lambda c: subprocess.run(c, shell=True, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

ARM = os.environ.get('ARCH') == 'arm'
R0, ME, NOP = ('x0', 'BOOTAA64.EFI', 'D503201F') if ARM else ('rax', 'BOOTX64.EFI', '90')

def build(name, flags=''):
    if 'WITHSPLASH' not in flags: flags += ' -DNOSPLASH'     # five seconds at every start; the part 'splash' has it
    sh(f'cd src && nasm -f bin {flags} -o {T}/{name}.x64 fumeos.asm')
    sh(f'cd src && python3 ../tools/arm.py fumeos.asm {T}/{name}.a64 {flags}')
    sh(f'rm -f {T}/{name}.img; python3 tools/mkusb.py {T}/{name}.x64 {T}/{name}.img {T}/{name}.a64')
    shutil.copy(f'{T}/{name}.{"a64" if ARM else "x64"}', f'{T}/{name}.efi')
    return f'{T}/{name}.img'

def position_independent():
    for o in (0, 0x100000):
        sh(f'cd src && python3 ../tools/arm.py fumeos.asm {T}/o{o}.bin --base {o}' if ARM else f'cd src && nasm -f bin -DORIGIN={o} -o {T}/o{o}.bin fumeos.asm')
    a, b = (re.sub(rb'20\d{12}', b'T' * 14, open(f'{T}/o{o}.bin', 'rb').read()[0x1000:]) for o in (0, 0x100000))   # the build time may tick between the two
    return [hex(i + 0x1000) for i in range(len(a)) if a[i] != b[i]]

def a64(src):                                       # GNU assembly -> the loader's 8-digit words
    open(f'{T}/a.s', 'w').write(src)
    sh(f'aarch64-linux-gnu-as -o {T}/a.o {T}/a.s && aarch64-linux-gnu-objcopy -O binary -j .text {T}/a.o {T}/a.bin')
    b = open(f'{T}/a.bin', 'rb').read(); b += bytes(-len(b) % 4)
    return ' '.join(f'{int.from_bytes(b[i:i+4], "little"):08X}' for i in range(0, len(b), 4))

class PC:
    def __init__(self, img, *extra):
        self.p = subprocess.Popen(['tools/boot.sh', img, *extra], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.tty = ''; self.buf, self.pos, self.t0 = '', 0, time.time()
        threading.Thread(target=self.pump, daemon=True).start()
    def pump(self):
        part = ''                                   # an escape sequence may be split between reads
        while (b := os.read(self.p.stdout.fileno(), 4096)):
            t = b.decode('utf-8', 'replace'); self.tty += t; t = part + t
            part = (re.search(r'\x1b(\[[0-9;?=]*)?$', t) or [''])[0]
            self.buf += re.sub(r'\x1b\[[0-9;?=]*[A-Za-z]', '', t[:len(t) - len(part)]).replace('\r', '')
    def expect(self, s, timeout=60):
        end = time.time() + timeout
        while time.time() < end:
            i = self.buf.find(s, self.pos)
            if i >= 0:
                out = self.buf[self.pos:i]; self.pos = i + len(s); return out
            time.sleep(.05)
        print(f'FAIL waiting for {s!r}; console since last match:\n{self.buf[self.pos:][-3000:]}'); self.p.kill(); sys.exit(1)
    def model(self, n=None, timeout=120):
        """At start: the model asked for (then n is chosen), or the one chosen last time."""
        end = time.time() + timeout
        while time.time() < end:
            a = self.buf.find('model number: ', self.pos); b = self.buf.find('(as last time;', self.pos)
            if a >= 0 and (b < 0 or a < b):
                self.pos = a + len('model number: ')
                if n is not None: self.send(n)
                return 'asked'
            if b >= 0:
                self.pos = b; return 'last'
            time.sleep(.05)
        print(f'FAIL waiting for the model; console since last match:\n{self.buf[self.pos:][-3000:]}'); self.p.kill(); sys.exit(1)
    def send(self, s):
        self.p.stdin.write(s.encode() + b'\r'); self.p.stdin.flush()
    def ask(self, s, want, timeout=60):
        self.send(s); out = self.expect(want, timeout); self.expect('\n> '); print(f'ok   {s[:40]}'); return out
    def off(self):
        self.p.kill(); self.p.wait()

def need(cond, what):
    if not cond: print('FAIL', what); sys.exit(1)

# run.py [PART...]: everything, or only those parts. Each part starts from its own stick, so they can run side by side
def part(name):
    chosen = sys.argv[1:] or [name]; assert 'live' not in chosen; return name in chosen

if sys.argv[1:] == ['live']:
    pc = PC(build('live'))
    pc.expect('API key: ', 120); print(f'ok   boot and DHCP in {time.time()-pc.t0:.0f}s')
    pc.send('sk-ant-bogus')
    print('ok   api.anthropic.com over verified TLS says:', pc.expect('Paste an', 90).strip()); pc.off(); sys.exit()

# A chain shaped like the real one: P-384 root (pinned) -> P-256 intermediate -> P-256 leaf.
sh(f"""cd {T} && gen() {{ openssl ecparam -genkey -name $2 -noout -out $1.key; openssl req -new -key $1.key -subj /CN=$1 -out $1.csr; }}
sign() {{ printf "$4" > ext; openssl x509 -req -in $1.csr -CA $2.pem -CAkey $2.key -CAcreateserial $3 -extfile ext -out $1.pem; }}
root() {{ openssl ecparam -genkey -name secp384r1 -noout -out $1.key; openssl req -x509 -new -key $1.key -sha384 -subj /CN=$1 -days 30 -out $1.pem; }}
set -e; root root; root other
openssl pkey -in root.key -pubout -outform DER | tail -c 96 > root.bin
gen inter prime256v1; sign inter root "-sha384 -days 30" "basicConstraints=critical,CA:TRUE"
gen good prime256v1; sign good inter "-sha256 -days 30" "subjectAltName=DNS:x.test,DNS:mock.test,DNS:*.wild.test"
gen wrong prime256v1; sign wrong inter "-sha256 -days 30" "subjectAltName=DNS:mock.tess,DNS:a.mock.test"
gen sub prime256v1; sign sub inter "-sha384 -days 30" "basicConstraints=critical,CA:TRUE,pathlen:0"
gen deep prime256v1; sign deep sub "-sha256 -days 30" "subjectAltName=DNS:*.wild.test"
gen evil prime256v1; sign evil good "-sha256 -days 30" "subjectAltName=DNS:*.wild.test"
gen tight prime256v1; sign tight root "-sha384 -days 30" "basicConstraints=critical,CA:TRUE,pathlen:0"
gen tsub prime256v1; sign tsub tight "-sha384 -days 30" "basicConstraints=critical,CA:TRUE"
gen long prime256v1; sign long tsub "-sha256 -days 30" "subjectAltName=DNS:*.wild.test"
gen old prime256v1; sign old inter "-sha256 -not_before 20250101000000Z -not_after 20250201000000Z" "subjectAltName=DNS:mock.test"
cp inter.key rogue.key; cp inter.csr rogue.csr; sign rogue other "-sha384 -days 30" "basicConstraints=critical,CA:TRUE"
cat good.pem inter.pem > good.crt; cat wrong.pem inter.pem > wrong.crt; cat old.pem inter.pem > old.crt; cat good.pem rogue.pem > rogue.crt
cat good.pem wrong.pem > nointer.crt; cat deep.pem sub.pem inter.pem > deep.crt; cat evil.pem good.pem inter.pem > evil.crt; cat long.pem tsub.pem tight.pem > long.crt""")
cert = lambda n: mock.ctx.load_cert_chain(f'{T}/{n}.crt', f"{T}/{'good' if n in ('rogue', 'nointer') else n}.key")
cert('good'); srv = mock.serve()
H = f"""-DHOST="'mock.test'" -DOHOST="'mock.test'" -DADDR=0x0202000A -DPORT=8443 -DTESTROOT='"{T}/root.bin"'""" + ' ' + os.environ.get('EXTRA', '')   # e.g. EXTRA=-DMARKS for the diagnostic build


R = mock.requests
res = lambda n=-1: R[-1]['messages'][-1]['content'][n]
def tool(name, *want, error):
    pc.ask(name, 'Done.')
    for w in want: need(w in res()['content'], f'{name}: {w!r} not in {res()["content"]!r}')
    need(res().get('is_error', False) == error, f'{name}: is_error')
def screen(s):                                      # replay backspaces: what is left to see
    rows = [[]]; c = 0
    for ch in s:
        if ch == '\n': rows.append([]); c = 0
        elif ch == '\b': c = max(0, c - 1)
        else: rows[-1][c:c+1] = [ch]; c += 1
    return '\n'.join(''.join(r).rstrip() for r in rows)
def results(): return [b for m in R[-1]['messages'] if m['role'] == 'user' for b in m['content'] if b['type'] == 'tool_result']
def raw(s): pc.p.stdin.write(s.encode()); pc.p.stdin.flush()
def get(p):
    sh(f'rm -f {T}/got'); r = subprocess.run(['mcopy', '-n', '-i', f'{img}@@1M', f'::{p}', f'{T}/got'], capture_output=True)
    return open(f'{T}/got', 'rb').read() if r.returncode == 0 else None
def put(p, data):
    open(f'{T}/put', 'wb').write(data); sh(f'mmd -i {img}@@1M ::/fumeos || true; mcopy -o -i {img}@@1M {T}/put ::{p}')
BOOT = '/EFI/BOOT/' + ME
NOSERVER = 'socket,id=n,listen=127.0.0.1:47999'    # a card with no network behind it: DHCP never answers
def used(flags=H):                                  # a stick that has been used: a key and a model on it
    global img; img = build('mock', flags); put('/fumeos.key', mock.KEY.encode()); put('/fumeos.mdl', b'model-two')

# The dev link's other end, from tools/devlink.py
import importlib.util, hashlib
os.environ['DEVLINK_DIR'] = f'{T}/dl'; sh(f'rm -rf {T}/dl')
spec = importlib.util.spec_from_file_location('devlink', 'tools/devlink.py'); dl = importlib.util.module_from_spec(spec); spec.loader.exec_module(dl)
dl.main(['', 'init', '10.0.2.2', '8765'])
def serve_dev():
    global dsrv; dsrv = dl.Server(('0.0.0.0', 8765), dl.Link); threading.Thread(target=dsrv.serve_forever, daemon=True).start()
def dev_stick():
    global v1; used(H + ' -DDEVPOLL=3 -DCHIMETEST'); v1 = get(BOOT); put('/fumeos/dev', open(dl.CONF, 'rb').read())
logf = f'{T}/dl/logs/fumeos.log'

if ARM:                                              # no rings on ARM yet: faults are caught, not prevented
    mock.NOTEPAD = a64(open('test/notepad-arm.s').read())
    mock.ASM.update(brk=a64('brk #0'), wild=a64('mov x16, #0xffff00000000\nbr x16'), null=a64('mov x0, #0\nldr x0, [x0]\nret'),
                    timer=a64('mov x0, #0x600d\nret'), pixels=a64(open('test/pixels-arm.s').read()), net=a64(open('test/net-arm.s').read()))
    RING = (('brk', '(brk)'), ('wild', 'instruction abort'), ('null', 'far=0x0 '), ('timer', 'x0=0x600d'), ('pixels', 'x0=0x600d'))
else:
    for name, code in re.findall(r'^;;; (\w+)\n(.*?)(?=^;;;|\Z)', open('test/ring3.asm').read(), re.M | re.S):
        mock.ASM[name] = 'asm\n' + code            # fumeos assembles it itself
    mock.NOTEPAD = 'asm\n' + open('test/notepad.asm').read()
    RING = (('overrun', 'wrote outside its own memory'), ('firmware', 'wrote outside'), ('null', 'cr2=0x0 '), ('secret', 'read memory'),
            ('wild', 'jumped'), ('badstack', 'FAULT'), ('deep', 'FAULT'), ('cli', 'vector=0xd'), ('int3', 'vector=0x3 '),
            ('heap', 'rax=0x600d'), ('pixels', 'rax=0x600d'), ('timer', 'rax=0x600d'), ('ports', 'rax=0x600d'), ('leave', 'rax=0x1 '), ('leftover', 'rax=0x600d'), ('afterkey', 'rax=0x600d'),
            # attacks: each tries a way to what programs must not reach, and says 0x600d when it was refused
            ('atkproto', 'rax=0x600d'), ('atkmem', 'rax=0x600d'), ('atkpath', 'rax=0x600d'), ('atkgop', 'rax=0x600d'), ('atkold', 'rax=0x600d'),
            ('atkevent', 'rax=0x600d'), ('atkcall', 'jumped'), ('atkret', 'FAULT'), ('atkread', 'read memory'), ('atkport', 'vector=0xd'),
            ('selfwrite', 'wrote to its own code'), ('rundata', 'not code'), ('atkcode', 'rax=0x600d'), ('atkstack', 'FAULT'))

if part('core'):
    d = position_independent(); need(not d, f'absolute references at {d}'); print('ok   position independent')
    img = build('mock', H)
    pc = PC(img, '-qmp', f'unix:{T}/qmp,server,nowait')
    pc.expect('FumeOS\n', 120); pc.expect('API key: ', 60); print(f'ok   booted from USB to key prompt in {time.time()-pc.t0:.0f}s')
    cert('wrong'); pc.send('sk-ant-wrong')
    for n, why in (('old', 'for another host'), ('rogue', 'has expired'), ('nointer', 'not signed by a trusted root'), ('good', 'not signed by a trusted root')):
        pc.expect(why); pc.expect('Enter to retry '); cert(n); pc.send(''); print('ok   refused certificate:', why)
    need(not mock.seen_keys, 'key sent to an unauthenticated server')
    pc.expect('invalid x-api-key'); pc.expect('API key: '); print('ok   bad key rejected')
    pc.send(mock.KEY); out = pc.expect('model number: ')
    need('*' * len(mock.KEY) in out and mock.KEY not in pc.buf, 'key masked'); need('1  model-one' in out and '2  model-two' in out, out)
    pc.send('7'); pc.expect('model number: '); pc.send('2'); pc.expect('using model-two'); pc.expect('\n> '); print('ok   key pasted, model chosen')

    pc.ask('say "hi" \\ there', 'echo: say "hi" \\ there')
    tool('screen', f'returned {R0}=', error=False); need('HELLO-FROM-MODEL-CODE' in pc.buf, 'screen output')
    tool('output', f'{R0}=0x2a', 'output:\nabc\\xyz', error=False)
    if ARM:
        tool('fault', 'undefined instruction', 'x0=0x12345678', '(base+0x8)', error=True)
        tool('pagefault', 'data abort', 'far=0xffff00000000', '(base+0x4)', error=True)
        tool('nofix', 'word@label', error=True)
        tool('unal', 'multiple of 4', error=True)
        pc.send('example'); pc.expect('Press a key'); pc.p.stdin.write(b'x'); pc.p.stdin.flush(); pc.expect('Done.'); pc.expect('\n> ')
        need('x0=0x78' in res()['content'], res()); print('ok   the example in the instructions runs')
    else:
        tool('fault', 'vector=0x0 ', 'ax=0x12345678', '(base+0x7)', 'code=48F7F1C3', error=True)   # div rcx; ret
        tool('pagefault', 'vector=0xd ', '(base+0xa)', error=True)
        pc.send('example'); pc.expect('Press a key'); raw('x'); pc.expect('Done.'); pc.expect('\n> ')
        need('rax=0x78 ' in res()['content'], res()); print('ok   the example in the instructions, in assembly, runs')
        tool('badasm', 'different sizes', 'near: ', error=True); tool('badlabel', 'undefined label', 'near: nowhere', error=True); tool('noasm', 'must be asm', error=True)
        tool('mpcount', f'{R0}=0x0 ', error=False); print('ok   the cores service offers no other cores')
        tool('nosound', f'{R0}=0x3 ', error=False); print('ok   the sound service says that there is no sound')
        tool('wt1', f'{R0}=0x1 ', error=False); tool('wt2', f'{R0}=0x2 ', error=False); tool('wt3', f'{R0}=0x4 ', error=False); tool('wt4', f'{R0}=0x3 ', error=False)
        print('ok   /test: its four programs run and return')
        tool('output', f'{R0}=0x2a', error=False)          # and the next program, in the same arena, still runs
        t = time.time(); tool('fwhang', 'TIMEOUT', error=True)
        need(time.time() - t < 30, f'a hung firmware call took {time.time() - t:.0f}s to stop'); print('ok   a hung firmware call is stopped too')
        t = time.time(); tool('stalls', 'TIMEOUT', error=True)
        need(time.time() - t < 4.5, f'{time.time() - t:.1f}s'); print('ok   out of time while calling firmware: stopped on the way back, not inside it')
    tool('loop', 'TIMEOUT', error=True)
    tool('badhex', 'expected two hex digits', 'near: zz ' + ('D65F03C0' if ARM else 'C3'), error=True)
    tool('nolabel', 'undefined label', error=True)
    pc.ask('both', 'Done.'); need(len(R[-1]['messages'][-1]['content']) == 2, 'two results'); need('abc' in res(0)['content'] and res(1)['is_error'], 'both')
    pc.send('/net'); out = pc.expect('\n> ', 90); need('card 0:' in out and 'has address' in out, out)
    pc.ask('after net', 'echo: after net'); print('ok   /net sets the network up again and the model is reachable')
    pc.send('/wifi'); out = pc.expect('\n> ', 30)
    need(re.search(r'simple network \(SNP\)  at [0-9A-F]{16}', out) and re.search(r' = image \d+\+[0-9A-F]{8}', out) and re.search(r'image \d+: [0-9A-F]{16} size [0-9A-F]{16} file ', out) and 'device path' in out and 'no Wi-Fi connect or WPA supplicant' in out and re.search(r'[0-9A-F]{8}-[0-9A-F]{4}-', out), out)
    print('ok   /wifi lists the network cards and their protocols, and finds no Wi-Fi service on a wired card')
    out = pc.ask('slow', 'worth the wait', 90)
    need('[waiting 2s' in out and '[waiting 3s' in out and 'h"m' in out and re.search(r'\[thinking [5-9]s', out) and 'c2ln' not in out, out)
    need('\x1b[36m' in pc.tty, 'thoughts in colour')
    need('[' not in screen(out), screen(out)); print('ok   thoughts shown, timer counts and cleans up after itself')
    out = pc.ask('calllimit', 'echo: [Automatic note'); need('[output limit reached]' in out, out)
    n = len(R[-1]['messages'])
    pc.ask('refuse', 'declined'); pc.ask('deny', 'mock says no')
    pc.ask('after', 'echo: after'); need(len(R[-1]['messages']) == n + 2, 'failed turns dropped')
    n = len(R); out = pc.ask('lookup', 'The GUID is')
    need(len(R) == n + 2 and '[searching the web: UEFI GOP "GUID"]' in out, out)
    pc.ask('next', 'echo: next'); m = R[-1]['messages']
    need(all(not (a['role'] == b['role'] == 'assistant') for a, b in zip(m, m[1:])), 'one assistant message per turn')
    web = [x for x in m if x['role'] == 'assistant' and any(b['type'] == 'server_tool_use' for b in x['content'])][0]
    need([b['type'] for b in web['content']] == ['thinking', 'text', 'server_tool_use', 'web_search_tool_result', 'thinking', 'text'], web)
    print('ok   web search; the paused turn was continued in one message')
    n = len(R); out = pc.ask('drop', 'echo: drop')
    need(len(R) == n + 2 and 'connection failed' not in out, out); print('ok   a dropped connection is retried quietly')
    big = 'x' * 3000
    for _ in range(8): pc.ask(big, 'echo: ', 120)
    pc.ask('size', 'echo: size'); need(R[-1]['messages'][-3]['content'][0]['text'] == big, 'long paste intact')
    if not ARM: pc.send('/sound look'); pc.expect('no such channel'); pc.expect('\n> ')
    n = len(R); pc.send('/help'); h = pc.expect('\n> '); need(all(c in h for c in ('/apps', '/run', '/drop', '/new', '/model', '/key', '/off', 'Esc', 'Ctrl+Q')) and max(map(len, h.split('\n'))) < 80 and h.count('\n') < 24 and len(R) == n, h); print('ok   /help')
    pc.send('/new'); pc.expect('\n> '); pc.ask('fresh', 'echo: fresh'); need(len(R[-1]['messages']) == 1, '/new')

    # A goal, not a program: steps, parts, launch, then keep it or not
    pc.send('/new'); pc.expect('\n> ')
    pc.send('/apps'); pc.expect('nothing kept yet'); pc.expect('\n> ')
    pc.send('write a letter'); pc.expect('[part ready: sum]'); pc.expect('[retrying]'); pc.expect('[output limit reached]')
    pc.expect('[part ready: pad]'); pc.expect('Ctrl+Q force-quits'); pc.expect('LETTER')
    raw('Dear Samm'); pc.expect('Dear Samm'); raw('\x7f,\rhello'); pc.expect('hello'); raw('\x13'); pc.expect('[saved]')
    raw('\x18'); pc.expect('Keep this app?'); pc.send('bad name!'); pc.expect('letters, digits'); pc.expect('discard it: ')
    pc.send('letter'); pc.expect('kept. Run it'); pc.expect('Goal done.'); pc.expect('\n> ')
    c = [(x['content'], x.get('is_error', False)) for x in results()]
    need(c[0][0].startswith('stored') and f'{R0}=0xc' in c[1][0] and c[2][1] and 'no part' in c[3][0] and c[3][1], c)
    need('kept it as letter' in c[5][0] and f'{R0}=0xf\n' in c[5][0] and not c[5][1], c[5]); print('ok   goal -> steps -> app -> kept')
    pc.send('reuse'); pc.expect('LETTER'); pc.expect('Dear Sam,\nhello'); raw('\x18'); pc.expect('Goal done.'); pc.expect('\n> ')
    c = [(x['content'], x.get('is_error', False)) for x in results()][6:]
    need(mock.NOTEPAD in c[0][0] and 'returned' in c[1][0] and 'invalid name' in c[2][0] and 'no kept app' in c[3][0], [x[0][:200] for x in c])
    goal = [m for m in R[-1]['messages'] if m['content'][-1].get('text') == 'reuse'][0]
    need('letter' in goal['content'][0]['text'], goal); print('ok   model reuses a kept app; the document survived')
    if not ARM:
        pc.send('assembly'); pc.expect('[part ready: tab]'); pc.expect('Goal done.'); pc.expect('\n> ')
        c = results()[-1]['content']; need('rax=0x40 ' in c and '<none' in c, c); print('ok   assembly: a part and the program around it, labels between them')
    for g, k in (('spin', 'Ctrl+Q'), ('stuck', 'Ctrl+Q')):
        pc.send(g); pc.expect('force-quits'); time.sleep(1); raw('\x11'); pc.expect('Goal done.'); pc.expect('\n> ')
        need('STOPPED' in results()[-1]['content'], results()[-1]); print(f'ok   Ctrl+Q leaves a {g} app')
    pc.send('progress'); pc.expect('41 lines written'); pc.expect('Goal done.'); pc.expect('\n> ')
    drawn = re.findall(r'\r *(\d+)  ' + NOP + r' ; line (\d+) says "hi" *(?=\r)', re.sub(r'\x1b\[[0-9;?=]*[A-Za-z]', '', pc.tty))
    need(len(drawn) > 30 and all(a == b for a, b in drawn), drawn)
    need([m['content'] for m in R[-1]['messages'] if m['role'] == 'assistant'][-1][-1]['input'] == {} and results()[-1]['is_error'], 'bad JSON'); print('ok   progress line; malformed tool input survived')
    pc.send('crashapp'); pc.expect('Goal done.'); pc.expect('\n> '); need(('undefined instruction' if ARM else 'vector=0x6') in results()[-1]['content'], results()[-1]); print('ok   app crash goes back to the model')
    pc.send('/keep bad'); pc.expect('/run bad'); pc.expect('\n> '); pc.send('/run bad'); pc.expect('[the app crashed]')
    if not ARM: pc.expect('[fault 6, error 0000000000000000'); pc.expect('(base+0000000000000000), code 0F 0B'); pc.expect('[rax rcx')
    pc.expect('\n> '); pc.send('/drop bad'); pc.expect('deleted'); pc.expect('\n> '); print('ok   /run says where an app crashed')
    mock.REFUSE_WEB = True; n = len(R); out = pc.ask('noweb', 'echo: noweb')
    need('carrying on without it' in out and len(R) == n + 2 and [t['name'] for t in R[-1]['tools']] == ['exec', 'part', 'app', 'kept'], out)
    mock.REFUSE_WEB = False; print('ok   a key without web tools carries on without them')
    pc.send('docs')
    if not ARM: pc.expect('names of all your documents'); pc.expect('n: no  '); time.sleep(1); raw('y')
    pc.expect('Goal done.'); pc.expect('\n> '); need(f'{R0}=0x1 ' in results()[-1]['content'] and 'letter.txt ' in results()[-1]['content'], results()[-1]); print('ok   document services')
    pc.off(); need(not mock.errors, mock.errors)

    # Update fumeos on the used stick: bigger, then back to the first size. Everything else must stay.
    old = open(f'{T}/mock.efi', 'rb').read(); new = old.replace(b'Say what you want', b'SAY what you want'); need(new != old, 'marker')
    def tree(d):
        sh(f'rm -rf {T}/{d}; mkdir {T}/{d}; mcopy -s -i {img}@@1M ::/ {T}/{d}/')
        return {os.path.relpath(os.path.join(r, f), f'{T}/{d}'): open(os.path.join(r, f), 'rb').read() for r, _, fs in os.walk(f'{T}/{d}') for f in fs}
    was = tree('was'); need(len(was) >= 4, list(was))
    for data in (new + bytes(300000), old, new):
        open(f'{T}/new.efi', 'wb').write(data)
        sh(f'python3 tools/mkusb.py {T}/mock.x64 {img} {T}/new.efi' if ARM else f'python3 tools/mkusb.py {T}/new.efi {img}')
        now = tree('now'); boot = [k for k in now if k.upper().endswith(ME)][0]
        need(now.pop(boot) == data and now == {k: v for k, v in was.items() if k != boot}, 'update changed other files')
        sh(f'dd if={img} of={T}/part bs=1M skip=1 && truncate -s {(131072-34-2048+1)*512} {T}/part')
        r = subprocess.run(['fsck.fat', '-n', f'{T}/part'], capture_output=True, text=True).stdout
        need(not re.search('cluster chain|orphan|differ|bad|truncat|shared', r, re.I), r)
    print('ok   update keeps the key, apps and documents')

    pc = PC(img); need(pc.model() == 'last', 'model remembered'); need('Paste' not in pc.buf, 'key remembered'); print('ok   second boot remembers the key and the model')
    pc.expect('SAY what'); pc.expect('\n> '); n = len(R)
    pc.send('/apps'); pc.expect('letter'); pc.expect('\n> '); pc.send('/run nope'); pc.expect('no such app'); pc.expect('\n> ')
    pc.send('/run letter'); pc.expect('Dear Sam,\nhello'); raw('!\x13'); pc.expect('[saved]'); raw('\x18'); pc.expect('\n> ')
    pc.send('/run letter'); pc.expect('hello!'); raw('\x18'); pc.expect('\n> ')
    pc.send('/drop'); pc.expect('letter'); pc.expect('\n> '); pc.send('/drop letter'); pc.expect('deleted'); pc.expect('\n> ')
    pc.send('/keep again'); pc.expect('kept. Run it any time with /run again'); pc.expect('\n> ')       # the last app, saved before it ran
    pc.send('/keep again'); pc.expect('already an app'); pc.expect('\n> ')
    pc.send('/apps'); pc.expect('again'); pc.expect('\n> ')
    pc.send('/drop again'); pc.expect('deleted'); pc.expect('\n> '); print('ok   /keep saves the last app the model started')
    pc.send('/apps'); pc.expect('nothing kept yet'); need(len(R) == n, 'no model needed'); pc.expect('\n> ')
    pc.send('/model'); pc.model('1'); pc.expect('using model-one'); pc.expect('\n> ')
    pc.ask('plain', 'echo: plain'); need(R[-1]['model'] == 'model-one' and not mock.errors, mock.errors); print('ok   model without adaptive thinking'); pc.off()
    print('ok   kept app runs after a reboot, without the model')


if part('crash'):
    used()
    # The machine dies in the middle of a program; the conversation must not
    pc = PC(img); pc.model('2'); pc.expect('\n> '); pc.send('die'); pc.expect('[testing'); time.sleep(2); pc.off()
    pc = PC(img); pc.model('2'); pc.expect('(y/n) '); pc.send('y'); pc.expect('Goal done.'); pc.expect('\n> ')
    c = [x['content'] for x in results()]; need('CRASH' in c[1] and f'{R0}=0xc' in c[2], c); pc.off()
    pc = PC(img); pc.model('2'); out = pc.expect('\n> '); need('(y/n)' not in out, 'journal cleared'); pc.off()
    need(not mock.errors, mock.errors); print('ok   machine died mid-program; conversation and parts resumed')

    pc = PC(img, '-rtc', 'base=2020-01-01'); pc.model(); out = pc.buf; pc.off()   # a firmware clock years behind
    need("clock says 20200101" in out and 'not valid yet' not in out, out); print('ok   a clock behind the build date: build date used, connected')

if part('update'):
    used()
    # fumeos changes itself: a new version waits, is tried once, and stays only when it reaches the model
    v1 = get(BOOT); v2 = v1.replace(b'what you want', b'what you WANT'); need(v2 != v1, 'marker')
    put('/fumeos/next.efi', v2)
    pc = PC(img); pc.expect('[trying the new version', 120); pc.model('1')
    pc.expect('now starts the machine'); pc.expect('what you WANT'); pc.expect('\n> '); pc.off()
    need(get(BOOT) == v2 and get('/fumeos/prev.efi') == v1 and get('/fumeos/next.efi') is None and get('/fumeos/trial') is None, 'kept')
    print('ok   a new version is tried, reaches the model and becomes the one that boots')
    e = int.from_bytes(v2[0x3C:0x40], 'little'); ep = int.from_bytes(v2[e+40:e+44], 'little')
    bad = v2[:ep] + (b'\x00\x00\x00\x14' if ARM else b'\xeb\xfe') + v2[ep+(4 if ARM else 2):]  # hangs at once
    put('/fumeos/next.efi', bad)
    pc = PC(img); pc.expect('[trying the new version', 120); time.sleep(3); pc.off()     # it hangs: the power is cut
    pc = PC(img); pc.expect('did not reach the model', 120); pc.model(); pc.off()
    need(get(BOOT) == v2 and get('/fumeos/failed.efi') == bad and get('/fumeos/next.efi') is None and get('/fumeos/trial') is None, 'reverted')
    print('ok   a new version that hangs is set aside at the next start')
    put('/fumeos/next.efi', b'MZ' + bytes(5000))
    pc = PC(img); pc.expect('not a program this machine can start', 120); pc.model('1'); pc.expect('\n> ')
    pc.send('/revert'); pc.expect('will be tried at the next start'); pc.expect('\n> ')
    need(get('/fumeos/next.efi') == v1, 'revert staged'); pc.send('/reboot'); pc.p.wait(30)   # -no-reboot: the reset ends QEMU
    pc = PC(img); pc.expect('[trying the new version', 120); pc.model('1'); pc.expect('now starts the machine'); pc.expect('\n> ')
    need(get(BOOT) == v1 and get('/fumeos/prev.efi') == v2, 'reverted to v1'); print('ok   a broken file is refused; /revert and /reboot bring the version before back')
    if ARM: tool('selfcopy', f'{R0}={hex(len(v1))} ', error=False)
    else:                                               # only when the person at the keyboard says so
        for k, want in ((b'n', '0xffffffffffffffff'), (b'y', hex(len(v1)))):
            pc.send('selfcopy'); pc.expect('Allow it?] Press y for yes, any other key for no: '); need(get('/fumeos/next.efi') is None, 'nothing before the answer')
            time.sleep(12 if k == b'y' else 0)          # thinking it over takes nothing from the program's 10 seconds
            pc.p.stdin.write(k); pc.p.stdin.flush(); pc.expect('Done.'); pc.expect('\n> '); need(f'{R0}={want} ' in res()['content'], res())
        print('ok   replacing fumeos asks first: no is no')
    pc.off()
    need(get('/fumeos/next.efi') == v1, 'installed by a program'); sh(f'mdel -i {img}@@1M ::/fumeos/next.efi')
    print('ok   a program reads fumeos and installs a new version of it')

if part('retry'):
    used(); v1 = get(BOOT)
    put('/fumeos/next.efi', v1); put('/fumeos/trial', b'FUMETRY\0'); put('/fumeos/nonet', b'\x00')   # a try that found no network
    pc = PC(img); pc.expect('had no network on its try; trying it again', 120); pc.model('1')
    pc.expect('now starts the machine'); pc.expect('\n> '); pc.off()
    need(get('/fumeos/nonet') is None and get('/fumeos/trial') is None and get('/fumeos/next.efi') is None, 'retried and kept')
    put('/fumeos/next.efi', v1); put('/fumeos/trial', b'FUMETRY\0'); put('/fumeos/nonet', b'\x02')
    pc = PC(img); pc.expect('did not reach the model', 120); pc.model(); pc.off()
    need(get('/fumeos/nonet') is None and get('/fumeos/failed.efi') == v1, 'set aside after three tries')
    print('ok   a try without network is tried again, twice at most')

if part('devbuild'):
    dev_stick()
    pc = PC(img); pc.expect('10.0.2.2:8765 does not answer', 120); pc.model(timeout=60); pc.expect('\n> '); time.sleep(2); pc.off()     # its log is on the stick by then
    print('ok   dev link: an absent computer is reported once and fumeos carries on')
    v3 = v1.replace(b'what you want', b'what you wAnt'); need(v3 != v1, 'marker')
    open(f'{T}/v3.efi', 'wb').write(v3); dl.main(['', 'push', f'{T}/v3.efi'])
    serve_dev()
    pc = PC(img); pc.expect('a new build arrived', 120); pc.expect('without restarting', 30)
    pc.expect('on trial until it reaches the model', 60)          # started from the running version: Wi-Fi would stay joined
    need(get('/fumeos/next.efi') == v3 and get('/fumeos/dev.id') == hashlib.sha256(v3).digest(), 'build staged')
    print('ok   dev link: a signed build is taken and started in place, without a restart')
    pc.model('1')
    pc.expect('now starts the machine'); pc.expect('what you wAnt'); pc.expect('\n> ')
    for i in range(40):                                   # it may still be on its way
        lg = open(logf).read()
        if 'without restarting' in lg and 'does not answer' in lg: break
        time.sleep(.5)
    need('does not answer' in lg and 'FumeOS' in lg and 'without restarting' in lg, lg[-2000:])
    need(get(BOOT) == v3, 'dev build boots'); print('ok   dev link: the logs of earlier starts and of the hand-over are sent')
    v4 = v1.replace(b'what you want', b'what you wanT'); open(f'{T}/v4.efi', 'wb').write(v4); dl.main(['', 'push', f'{T}/v4.efi'])
    t = time.time(); pc.expect('a new build arrived', 60); pc.expect('on trial until it reaches the model', 60); pc.off()
    need(get('/fumeos/next.efi') == v4, 'v4 staged')
    need('what you wAnt' in open(f'{T}/dl/logs/latest.txt').read(), 'the idle prompt sends its log')
    print(f'ok   dev link: a build offered while the prompt waits is taken in {time.time()-t:.0f}s')

if part('devline'):
    dev_stick(); serve_dev()
    pc = PC(img); pc.expect('has the log; no newer build', 120); pc.model('1', 60); pc.expect('\n> ')
    pc.send('/dev'); pc.expect('has the log; no newer build'); pc.expect('\n> ')
    pc.send('/dev 10.0.2.9:8765'); pc.expect('now 10.0.2.9:8765'); pc.expect('does not answer'); pc.expect('\n> ')
    pc.send('/dev 10.0.2.2'); pc.expect('now 10.0.2.2:8765'); pc.expect('has the log; no newer build'); pc.expect('\n> ')
    pc.send('/dev 10.0.2'); pc.expect('usage: /dev'); pc.expect('\n> ')
    dl.main(['', 'run', '/dev 10.0.2']); pc.expect('usage: /dev', 90); pc.expect('\n> ')
    print('ok   dev link: a signed line is typed at the idle prompt')
    lmac = dl.line_mac; dl.line_mac = lambda k, n, l: lmac(b'other', n, l)   # a line signed with another secret
    dl.main(['', 'run', '/dev 10.0.2']); pc.expect('refused a line not signed', 90); dl.line_mac = lmac
    pc.send('/dev'); out = pc.expect('has the log', 60); need('usage: /dev' not in out, 'forged line not typed'); pc.expect('\n> ')
    print('ok   dev link: a line signed with another secret is refused')
    dl.main(['', 'run', '/dev 10.0.2']); pc.expect('usage: /dev', 90); pc.expect('\n> ')
    dsrv.shutdown(); dsrv.server_close(); pc.expect('lost since the line it sent; starting again', 120); pc.p.wait(30)   # -no-reboot: the reset ends QEMU
    serve_dev()
    print('ok   dev link: out of reach after a line it sent, fumeos starts the machine again')
    pc = PC(img); pc.expect('has the log; no newer build', 120); pc.model('1', 60); pc.expect('\n> ')
    need('starting again' in open(logf).read(), 'the log of the lost link is sent')
    pc.send('/dump 3'); out = pc.expect('\n> ', 60); m = re.search(r'sent (drv3-[0-9a-f]{8}\.efi), (\d+) bytes', out); need(m, out)
    f = f'{T}/dl/files/{m.group(1)}'; need(os.path.getsize(f) == int(m.group(2)), 'file size')
    if not ARM:                                      # a protocol of this firmware stands in for the T2's channel
        pc.send('/sound look'); out = pc.expect('\n> ', 60); m = re.search(r'sent t2chan\.bin, (\d+) bytes', out); need(m and re.search(r'knows the channel, at [0-9A-F]{16}:\n\[dev link: sent t2us0\.bin, \d+ bytes', out) and 't2us1' in out and out.count('driver+') >= 5 and 'not touched' in out, out)
        d = open(f'{T}/dl/files/t2chan.bin', 'rb').read(); need(len(d) == int(m.group(1)) and d[:2] == b'MZ' and get('/fumeos/t2chan.bin') is None, 'the copy of the driver')
        print('ok   /sound look finds the driver of a channel and sends a copy of it')
    pc.send('/dump 9999'); pc.expect('no driver with that number'); pc.expect('\n> ')
    pc.send('/wifi'); out = pc.expect('\n> ', 60); need('elsewhere, pointing into those drivers:' in out and 'drivers:' in out, out); pc.off()
    print('ok   /dump sends a driver over the dev link; /wifi looks for what else points into the drivers')
    need(get('/fumeos/dev') == open(dl.CONF, 'rb').read(), f"\\fumeos\\dev rewritten as it was: {get('/fumeos/dev')!r}")
    print('ok   /dev talks to the dev link now; /dev ADDRESS[:PORT] points it elsewhere and keeps that')

if part('wifi'):
    dev_stick(); serve_dev()
    pc = PC(img); pc.model('1', 180); pc.expect('\n> ', 60)
    pc.send('/join'); pc.expect('network name'); pc.send('Test Net'); pc.expect('password'); pc.send('short')
    pc.expect('not kept'); pc.expect('\n> ')
    pc.send('/join'); pc.expect('network name'); pc.send('Test Net'); pc.expect('password'); pc.send('s3cret-pass')
    out = pc.expect('\n> ', 30); need('kept on the stick' in out and 'no Apple Wi-Fi service' in out and 's3cret-pass' not in out, out)
    pc.send('/wifi'); out = pc.expect('\n> ', 60); need('Wi-Fi: no Apple Wi-Fi service' in out, out)
    pc.send('/scan'); pc.expect('no Apple Wi-Fi service on this machine'); pc.expect('\n> ')
    pc.send('/test'); pc.expect('no Apple Wi-Fi service on this machine' if not ARM else 'for Intel Macs'); pc.expect('\n> ')
    pc.send('/test idle'); pc.expect('no Apple Wi-Fi service on this machine'); pc.expect('\n> ')
    pc.send('/test spin'); pc.expect('no Apple Wi-Fi service on this machine' if not ARM else 'for Intel Macs'); pc.expect('\n> ')
    pc.send('/test layers'); pc.expect('for Intel Macs' if ARM else '2: a real program, counting, protection off... done'); pc.expect('\n> ')
    pc.send('/test apin'); pc.expect('/test layers]'); pc.expect('\n> ')
    pc.send('/bcm')
    if ARM: pc.expect('for Intel Macs')
    else: pc.expect('no Broadcom Wi-Fi chip'); pc.expect('VT-d'); pc.expect('firmware volumes: '); pc.expect('    none', 60)
    pc.expect('\n> ')
    pc.send('/bcm up'); pc.expect('for Intel Macs' if ARM else 'no Broadcom Wi-Fi chip'); pc.expect('\n> ')
    pc.send('/bcm x'); pc.expect('for Intel Macs' if ARM else '/bcm up: start it'); pc.expect('\n> ')
    print('ok   /bcm: no chip here; VT-d and the firmware volumes looked at; /bcm up finds nothing to start'); pc.off()
    need(get('/fumeos/wifi') == b'Test Net\ns3cret-pass\n', 'wifi file')
    pc = PC(img); st = pc.pos; pc.model('1', 180); out = pc.buf[st:pc.pos]; need('Wi-Fi: no Apple Wi-Fi service on this machine' in out, out); pc.expect('\n> ', 60)
    pc.send('/join'); pc.expect('network name'); pc.send(''); pc.expect('no Wi-Fi network saved'); pc.expect('\n> '); pc.off()
    need('s3cret-pass' not in open(logf).read(), 'password in the dev log')
    print('ok   /join keeps the network on the stick, never shows the password, and is read at start; empty forgets it')
    mac = dl.mac; dl.mac = lambda k, d: mac(k, d) if len(d) < 100000 else mac(b'other', d)   # builds signed with another secret
    v5 = v1.replace(b'what you want', b'what you WAnt'); open(f'{T}/v5.efi', 'wb').write(v5); dl.main(['', 'push', f'{T}/v5.efi']); sh(f'mdel -i {img}@@1M ::/fumeos/next.efi || true')
    pc = PC(img); pc.expect('refused a build not signed', 120); pc.model(timeout=60); pc.off(); dl.mac = mac
    need(get('/fumeos/next.efi') is None, 'forged build not staged'); print('ok   dev link: a build signed with another secret is refused')
    open(dl.CONF, 'w').write('10.0.2.2 8765 ' + '11' * 32 + '\n')
    pc = PC(img); pc.expect("does not take this stick's secret", 120); pc.model(timeout=60); pc.off()
    print('ok   dev link: a computer with another secret is named as such')
    dsrv.shutdown(); dsrv.server_close()

if part('static'):
    os.environ['NETDEV'] = NOSERVER; simg = build('static', H)
    pc = PC(simg); out = pc.expect('or just Enter: ', 150)
    for want in ('card 0:', 'link ', 'waiting for an address (DHCP): 5 s', 'starting every network driver', 'no address from DHCP on any card', 'Ip4Config2 ok'):
        need(want in out, f'{want!r} in the network report:{out}')
    print(out.strip()); print('ok   no DHCP: every card listed, progress shown, every driver tried, codes reported')
    pc.send('10.0.2.300'); pc.expect('could not read that'); pc.expect('or just Enter: ')
    pc.send('10.0.2.15/24 10.0.2.2'); pc.expect('card 0 is online'); pc.expect('API key: '); pc.off()
    saved = subprocess.run(['mtype', '-i', f'{simg}@@1M', '::/fumeos.net'], capture_output=True, text=True).stdout
    need(saved.strip() == '10.0.2.15/24 10.0.2.2', f'saved address: {saved!r}'); print('ok   typed address used and saved')
    pc = PC(simg); out = pc.expect('API key: ', 120); pc.off()
    need('using the address saved' in out and 'Type an address' not in out, out); print('ok   saved address used on the next boot, after a short DHCP try')
    del os.environ['NETDEV']
    pc = PC(simg); out = pc.expect('API key: ', 120); pc.send(mock.KEY); pc.expect('model number: '); pc.off()
    need('using the address saved' not in out, out); print('ok   on a network with DHCP the saved address stays unused')

if part('dns'):
    dimg = build('dnsfail', H.replace('-DADDR=0x0202000A', '') + ' -DDNSFAIL')   # the name servers refuse
    pc = PC(dimg); pc.expect('API key: ', 150); pc.send(mock.KEY); out = pc.expect('does the router 10.0.2.2 answer?', 90)
    pc.expect('yes: the network works, the name servers do not'); pc.expect('could not look up the API host'); pc.off()
    print('ok   a failed name lookup checks the router: names, not the network')
    open(f'{T}/dns', 'wb').write(bytes([10, 0, 2, 2]) + b'mock.test' + bytes(76 - 13)); sh(f'mcopy -o -i {dimg}@@1M {T}/dns ::/fumeos.dns')
    pc = PC(dimg); pc.expect('API key: ', 150); pc.send(mock.KEY); pc.expect('using the address it had before, 10.0.2.2', 90); pc.expect('model number: '); pc.off()
    print('ok   when names cannot be looked up, the address saved before is used')
    for name, flags, how in (('nocfg2', ' -DNOCFG2', 'its own DHCP'), ('nodhcp', ' -DNOCFG2 -DNODHCP4', 'the default address')):
        pc = PC(build(name, H + flags))                  # as on Apple's firmware: no Ip4Config2
        out = pc.expect('API key: ', 150); pc.send(mock.KEY); pc.expect('model number: '); pc.off()
        need('card 0 is online' in out, f'card online without Ip4Config2:{out}')
        print(f'ok   without Ip4Config2, online and talking to the API through {how}')


if part('openai'):
    # Any other key talks to OpenAI's Responses API: the same conversation on a fresh stick
    img = build('mock', H); srv.tripped = srv.dropped = 0
    pc = PC(img); pc.expect('OpenAI API key: ', 120); pc.send('sk-proj-wrong-key-0123')
    pc.expect('HTTP 401: invalid API key'); pc.expect('API key: '); need('wrong-key' not in pc.buf, 'refused key echoed'); print('ok   OpenAI: bad key rejected')
    pc.send(mock.OKEY); out = pc.expect('model number: ')
    need(' 1  gpt-6.3-astra\n  2  gpt-6.2-astra\n  3  gpt-5.4-mini\n' in out and not re.search('healthcare|tts|4o|-20|search|chat-latest', out), out)
    pc.send('1'); pc.expect('using gpt-6.3-astra'); pc.expect('\n> '); print('ok   OpenAI: models offered, newest first')
    pc.ask('say "hi" \\ there', 'echo: say "hi" \\ there')
    tool('screen', f'returned {R0}=', error=False)
    tool('output', f'{R0}=0x2a', 'output:\nabc\\xyz', error=False)
    tool('badhex', 'expected two hex digits', error=True)
    pc.ask('both', 'Done.'); need(len(R[-1]['messages'][-1]['content']) == 2 and res(1)['is_error'], 'both')
    out = pc.ask('slow', 'worth the wait', 90)
    need('h"m' in out and re.search(r'\[thinking [5-9]s', out) and 'c2ln' not in out and '[' not in screen(out), out); print('ok   OpenAI: tools, results, reasoning summaries')
    out = pc.ask('calllimit', 'echo: [Automatic note'); need('[output limit reached]' in out, out)
    n = len(R[-1]['messages'])
    pc.ask('refuse', 'declined'); pc.ask('deny', 'mock says no')
    pc.ask('after', 'echo: after'); need(len(R[-1]['messages']) == n + 2, 'failed turns dropped')
    n = len(R); out = pc.ask('drop', 'echo: drop'); need(len(R) == n + 2 and 'connection failed' not in out, out); print('ok   OpenAI: refusal, error, dropped line')
    pc.send('/new'); pc.expect('\n> ')
    pc.send('write a letter'); pc.expect('[part ready: sum]'); pc.expect('[retrying]'); pc.expect('[output limit reached]')
    pc.expect('[part ready: pad]'); pc.expect('LETTER'); raw('Dear Sam'); pc.expect('Dear Sam'); raw('\x18')
    pc.expect('Keep this app?'); pc.send(''); pc.expect('Goal done.'); pc.expect('\n> ')
    c = [(x['content'], x.get('is_error', False)) for x in results()]
    need(c[0][0].startswith('stored') and f'{R0}=0xc' in c[1][0] and c[2][1] and 'no part' in c[3][0] and c[3][1] and 'chose not to keep' in c[5][0], c)
    print('ok   OpenAI: goal -> steps -> app, through an overload and the output limit')
    pc.send('progress'); pc.expect('41 lines written'); pc.expect('Goal done.'); pc.expect('\n> '); need(results()[-1]['is_error'], 'bad JSON')
    print('ok   OpenAI: progress line; malformed arguments survived'); pc.off()
    pc = PC(img); pc.model('1'); pc.expect('\n> '); pc.send('die'); pc.expect('[testing'); time.sleep(2); pc.off()
    pc = PC(img); pc.model('1'); pc.expect('(y/n) '); pc.send('y'); pc.expect('Goal done.'); pc.expect('\n> ')
    c = [x['content'] for x in results()]; need('CRASH' in c[1] and f'{R0}=0xc' in c[2], c); pc.off()
    need(not mock.errors, mock.errors); print('ok   OpenAI: machine died mid-program; conversation resumed')

if part('own'):
    pc = PC(build('faketr', H + ' -DFAKETR'))           # the firmware has a task register, as Macs do
    pc.expect('API key: ', 150); pc.send(mock.KEY); pc.expect('model number: '); pc.send('1'); pc.expect('\n> ')
    for i in range(2): pc.ask('output', 'Done.'); need('0x2a' in res()['content'], res())
    pc.ask('fault', 'Done.'); need('FAULT' in res()['content'], res()); pc.ask('output', 'Done.')
    pc.ask('loop', 'Done.'); need('TIMEOUT' in res()['content'] and 'STOPPED' not in res()['content'], res())          # timer ticks during a run
    if not ARM: pc.ask('keyspin', 'Goal done.'); need('rax=0x600d' in results()[-1]['content'], results()[-1])   # and after waiting for a key
    pc.ask('screen', 'Done.'); need('FAULT' not in res()['content'], res())   # the firmware's text output
    if not ARM: pc.ask('tsc', 'Done.'); need('FAULT' not in res()['content'], res())   # rdtsc, as Apple's timer code runs it
    pc.off()
    if not ARM:                                         # our own task segment, as with our own Wi-Fi driver
        pc = PC(build('owntss', H + ' -DFAKETR -DOWNTSS')); pc.expect('API key: ', 150); pc.send(mock.KEY); pc.expect('model number: '); pc.send('1'); pc.expect('\n> ')
        for i in range(2): pc.ask('keyspin', 'Goal done.'); need('rax=0x600d' in results()[-1]['content'], results()[-1])
        pc.ask('fault', 'Done.'); need('FAULT' in res()['content'], res()); pc.ask('output', 'Done.'); pc.off(); print('ok   our own task segment in place of the firmware\'s')
        # a processor that has read the program's page entry before it was changed, and does not forget it by itself
        pc = PC(build('stale', H + ' -DFAKETR -DSTALE')); pc.expect('API key: ', 150); pc.send(mock.KEY); pc.expect('model number: '); pc.send('1'); pc.expect('\n> ')
        pc.ask('afterkey', 'Goal done.'); need('rax=0x600d' in results()[-1]['content'], results()[-1]); pc.off(); print('ok   no program runs with our rights after a service')
        # the firmware's segment loses our stack: a clock tick kills the program, and the clock must go on
        pc = PC(build('nostack', H + ' -DFAKETR -DNOSTACK ' + os.environ.get('NOSTACK', ''))); pc.expect('API key: ', 150); pc.send(mock.KEY); pc.expect('model number: '); pc.send('1'); pc.expect('\n> ')
        for i in range(2): pc.ask('keyspin', 'Goal done.', 30); need('cr2=0xfffffffffffffff8' in results()[-1]['content'], results()[-1])
        pc.ask('output', 'Done.'); pc.off(); print('ok   no stack for an interrupt: the program dies, the clock goes on')
    print('ok   firmware as on a Mac (task register 0x..B, CR4.TSD): programs run, print, time out, fault and return')
    oimg = build('own', H + ' -DOWNNET')                   # our own TCP/IP on the card's raw frames
    cap = f'{tempfile.mkdtemp()}/net.pcap'                # what goes over the wire
    pc = PC(oimg, '-object', f'filter-dump,id=wire,netdev=n,file={cap}'); out = pc.expect('API key: ', 150)
    need('our own TCP/IP on card 0' in out and 'has address 10.0.2.15' in out and 'shared with' not in out, out)
    pc.send(mock.KEY); pc.expect('model number: '); pc.send('2'); pc.expect('\n> '); print('ok   own TCP/IP: DHCP, name lookup, TLS, models')
    pc.ask('hello own stack', 'echo: hello own stack')
    tool('output', f'{R0}=0x2a', error=False)
    out = pc.ask('slow', 'worth the wait', 90); pc.send('/net'); out = pc.expect('\n> ', 60)
    need('our own TCP/IP on card 0' in out and 'has address 10.0.2.15' in out, out); pc.off(); print('ok   own TCP/IP: requests, a program, a slow answer, /net again')
    b = open(cap, 'rb').read(); at = 24; asked = []         # DHCP requests after web traffic: nothing of it left in them
    while at + 16 <= len(b):
        n = struct.unpack_from('<I', b, at + 8)[0]; f = b[at + 16:at + 16 + n]; at += 16 + n
        if f[12:14] == b'\x08\0' and f[23] == 17 and f[36:38] == b'\0\x43': asked.append(f[42:])
    need(len(asked) >= 4, len(asked))
    for d in asked: need(not any(d[12:28]) and not any(d[34:236]) and not any(d[d.index(b'\xff', 240) + 1:]), d.hex())
    print(f'ok   own TCP/IP: {len(asked)} DHCP requests, all clean')
    pc = PC(build('badseg', H + ' -DOWNNET -DBADSEG=7')); pc.expect('API key: ', 150)      # every 7th segment damaged on its way in
    pc.send(mock.KEY); pc.expect('model number: ', 90); pc.send('2'); pc.expect('\n> '); pc.ask('hello damage', 'echo: hello damage')
    for i in range(2): tool('output', f'{R0}=0x2a', error=False)
    need('connection failed' not in pc.buf and not mock.errors, (pc.buf[-2000:], mock.errors)); pc.off(); print('ok   own TCP/IP: damaged segments are dropped and come again')
    os.environ['NETDEV'] = NOSERVER; simg = build('ownst', H + ' -DOWNNET')
    pc = PC(simg); out = pc.expect('or just Enter: ', 150); need('no address from DHCP on card 0' in out and 'waiting for an address (DHCP): 5 s' in out, out)
    pc.send('10.0.2.15/24 10.0.2.2'); pc.expect('card 0 is online'); pc.expect('API key: '); pc.off(); del os.environ['NETDEV']
    print('ok   own TCP/IP: no DHCP, a typed address')

if part('splash') and not ARM:                       # the opening picture: letters in red and white, then the terminal
    import json, socket
    simg = build('splash', H + ' -DWITHSPLASH')
    def look(pc, q, n):
        q.write(json.dumps({'execute': 'screendump', 'arguments': {'filename': f'{T}/{n}.ppm'}}) + '\n'); q.flush()
        while 'return' not in q.readline(): pass
        d = open(f'{T}/{n}.ppm', 'rb').read(); px = d[len(d) - 1280 * 800 * 3:]; px = [px[i:i + 3] for i in range(0, len(px), 3 * 97)]
        return sum(r > 150 and g < 90 and b < 90 for r, g, b in px) / len(px), sum(min(p) > 130 for p in px) / len(px)
    for skip in (False, True):
        pc = PC(simg, '-qmp', f'unix:{T}/qs{skip},server,nowait'); time.sleep(1)
        s = socket.socket(socket.AF_UNIX); s.connect(f'{T}/qs{skip}'); q = s.makefile('rw'); q.readline(); q.write('{"execute":"qmp_capabilities"}\n'); q.flush(); q.readline()
        end = time.time() + 120
        while not ((seen := look(pc, q, 'sp'))[0] > .02 and seen[1] > .01):
            need(time.time() < end and 'network:' not in pc.buf, f'no picture: {seen}'); time.sleep(.2)
        t = time.time()
        if skip: pc.p.stdin.write(b' '); pc.p.stdin.flush()
        pc.expect('network:', 60); took = time.time() - t; pc.expect('[setup: Connect to a language model]', 60); time.sleep(1)
        pc.p.stdin.write(b'\x1b'); pc.p.stdin.flush(); pc.expect('API key: ', 60); time.sleep(1); need(sum(look(pc, q, 'sp')) < .01, 'the terminal after it')
        if skip: need(took < 5 and took < full, f'{took:.1f}s of {full:.1f}s')
        full = took; pc.off()
    print('ok   the opening picture is drawn, a key cuts it short, Esc in the panel gives the terminal')

if part('setup') and not ARM:                        # the panel in front of the picture: Wi-Fi, key, model. The Wi-Fi card is pretended
    import json, socket
    simg = build('setup', H + ' -DWITHSPLASH -DFAKEWIFI')
    pc = PC(simg, '-qmp', f'unix:{T}/qset,server,nowait'); time.sleep(1)
    s = socket.socket(socket.AF_UNIX); s.connect(f'{T}/qset'); q = s.makefile('rw'); q.readline(); q.write('{"execute":"qmp_capabilities"}\n'); q.flush(); q.readline()
    def shot(n, wait=1.5):
        time.sleep(wait); q.write(json.dumps({'execute': 'screendump', 'arguments': {'filename': f'{T}/{n}.ppm'}}) + '\n'); q.flush()
        while 'return' not in q.readline(): pass
        if os.environ.get('SHOTS'): shutil.copy(f'{T}/{n}.ppm', os.environ['SHOTS'])
        d = open(f'{T}/{n}.ppm', 'rb').read(); return d[len(d) - 1280 * 800 * 3:]
    def keys(k): pc.p.stdin.write(k.encode()); pc.p.stdin.flush()
    DOWN = '\x1b[B'
    pc.expect('[setup: Join a Wi-Fi network]', 120); a = shot('s1', 3); b = shot('s2', 1); need(a != b, 'the picture stands still')
    keys(DOWN); time.sleep(.5); keys('\x1b[A'); time.sleep(.5); keys('\r'); time.sleep(.3); keys('short\r')     # the strongest network is first
    pc.expect('[setup: Join a Wi-Fi network: A password has 8 to 64 characters]'); keys('wrongpass'); shot('s3', 1); keys('\r'); a = shot('s4', 1.2); b = shot('s4b', .7)
    need('no answer in' not in pc.buf[pc.pos:], 'too late to see it'); d = 1280 * 3 * 330; need(a[:d] != b[:d], 'the picture stood still while the first core was held up')
    pc.expect('Could not join: wrong password? Try again]', 60); shot('s5'); keys('rightpass\r')
    pc.expect(' has address ', 60); shot('s6', .4)
    pc.expect('[setup: Connect to a language model]', 60); shot('s7'); keys(DOWN); time.sleep(.3); keys('\r' + 'sk-ant-wrong\r')
    pc.expect('That is an Anthropic key, not an OpenAI key]'); keys('\x1b[A'); time.sleep(.3); keys('\r'); time.sleep(.3); keys('\x1b[A'); time.sleep(.3); keys('\r'); time.sleep(.3); keys('sk-ant-wrong\r')
    pc.expect('That key was not accepted, try again]', 60); shot('s8'); keys(mock.KEY + '\r')
    pc.expect('[setup: Choose a model]', 60); shot('s9'); keys(DOWN); time.sleep(.3); keys('\r'); time.sleep(.3); keys('\r')
    pc.expect('using model-two'); pc.expect('[picture: ', 30); pic = pc.expect(']', 10); print('     picture:', pic); need(pic.endswith('other cores: 3'), 'the other cores did not draw')
    pc.expect('\n> ', 60); c = shot('s10')
    need(sum(max(c[i:i + 3]) < 20 for i in range(0, len(c), 3 * 97)) > .8 * len(c) / 291, 'the terminal after it')
    need(not any(x in pc.tty for x in ('wrongpass', 'rightpass', mock.KEY)), 'a secret on the console')
    need(not any(x.encode() in open(simg, 'rb').read() for x in ('wrongpass',)), 'the wrong password was kept')
    pc.ask('set up', 'echo: set up'); pc.off(); img = simg
    need(get('/fumeos/wifi') == b'Fake Two\nrightpass\n' and get('/fumeos.key').decode() == mock.KEY, 'kept on the stick')
    print('ok   set up from the panel: Wi-Fi, a wrong password, provider, a wrong key, model')
    pc = PC(simg); pc.expect('using model-two', 120); pc.expect('\n> ', 60); need('[setup:' not in pc.buf, 'asked again')
    pc.send('/model reset'); pc.expect('no model remembered now'); pc.off()
    print('ok   the next start asks nothing')
    pc = PC(simg); pc.expect('[setup: Choose a model]', 120); time.sleep(1); pc.p.stdin.write(b'\r'); pc.p.stdin.flush(); time.sleep(.3); pc.p.stdin.write(b'\r'); pc.p.stdin.flush(); pc.expect('using model-one', 30); pc.off()
    print('ok   after /model reset the panel asks for the model again, and only for that')

if part('commands'):                                 # typing mistakes: said so, and neither run nor sent to the model
    used(H + ' -DCHIMETEST'); pc = PC(img); pc.model('1', 180); pc.expect('\n> ', 60)
    for u in ('/', '//', '/x', '/foo', '/hel', '/helpx', '/hek lp', '/apps2', '/runx', '/bcmx', '/devx', '/dumpx', '/netx', '/ipconfi', '/ipconfigs', '/pingx', '/curlx', '/rebo', '/reboo',
              '/reboot2', '/reboot now', '/offf', '/off now', '/testx', '/wifix', '/scanx', '/joi', '/revertx', '/mode', '/models', '/keyx', '/key x', '/new x', '/' + 'a' * 300, '/%s%n', '/\u00e6\u00f8', '/HELP', '/ help'):
        n = len(R); pc.send(u); out = pc.expect('\n> ', 20); need('no such command; /help lists them' in out and len(R) == n, (u, out))
    for u, w in (('/run', 'nothing kept'), ('/run ', 'nothing kept'), ('/run nosuch', 'no such app'), ('/run ../x', 'no such app'), ('/drop', 'nothing kept'), ('/drop nosuch', 'no such app'), ('/keep', 'nothing kept'),
                 ('/keep x/y', 'no app has been'), ('/net x', '/net own'), ('/dev x', 'dev link'), ('/ping ///', '/ping HOST'), ('/curl ///', '/curl URL'), ('/curl', '/curl URL'), *([] if ARM else [('/sound', '/sound beep'), ('/sound beep', 'offers no sounds'), ('/sound look', 'saved as \\fumeos\\t2chan.bin'), ('/sound beeps', '/sound look')]), ('/help  ', '/apps'), ('/new ', 'new conversation')):
        n = len(R); pc.send(u); out = pc.expect('\n> ', 20); need(w in out and len(R) == n, (u, out))
    if not ARM: d = get('/fumeos/t2chan.bin'); need(d and d[:2] == b'MZ' and len(d) > 1000, f'the copy of the driver: {d and (len(d), d[:2])}')
    pc.send('/help'); h = pc.expect('\n> ', 20); src = open('src/fumeos.asm').read().split('cmdlist:')[1].split('helptext:')[0]
    if ARM: src = re.sub(r'%ifndef ARM.*?%endif', '', src, flags=re.S)
    lost = [c for c in re.findall(r"'([a-z]+)',0", src) if c != 'prot' and not re.search(rf'/{c}\b', h)]; need(not lost and max(map(len, h.split('\n'))) < 80 and h.count('\n') < 24, (lost, h))
    for u in ('still here', 'a/b', 'x'): pc.ask(u, f'echo: {u} '); need(R[-1]['messages'][-1]['content'][-1]['text'] == u, R[-1]['messages'][-1])
    need(not mock.errors, mock.errors); pc.off(); print('ok   wrong commands are refused, not run or sent to the model; the conversation goes on')

if part('disk'):                                     # the stick measured, and pulled out in the middle
    import random, socket
    CUTB, B = 3, 4096
    used(); pc = PC(img, '-monitor', 'tcp:127.0.0.1:4455,server=on,wait=off'); pc.model('1', 180); pc.expect('\n> ', 60)
    gone = lambda: need(get('fumeos/test.blk') is None, 'the test file is still there')
    pc.send('/disk'); out = pc.expect('\n> ', 150); builtins.print(out)
    rows = re.findall(r'^ +(\d+) KB((?: +\d+\.\d){5})$', out, re.M)
    need([r[0] for r in rows] == ['4', '16', '64', '256', '1024'], out); need('all of it read back: as written' in out and 'the test file is deleted' in out, out)
    need(all(float(r[1].split()[0]) > 0 and float(r[1].split()[1]) > 0 for r in rows), out); gone()
    pc.send('/disk'); pc.expect('Esc stops', 30); time.sleep(3); pc.p.stdin.write(b'\x1b'); pc.p.stdin.flush(); out = pc.expect('\n> ', 30)
    need('[stopped]' in out and 'the test file is deleted' in out, out); gone()
    pc.send('/disk x'); need('/disk cut' in pc.expect('\n> ', 20), 'usage'); print('ok   /disk: five sizes, all of it read back, Esc stops it; the test file is gone')
    pc.send('/disk cut'); pc.expect('any other key not to: '); pc.p.stdin.write(b'n'); pc.p.stdin.flush(); need('no' in pc.expect('\n> ', 20), 'no'); gone()
    def start():
        pc.send('/disk cut'); pc.expect('any other key not to: '); pc.p.stdin.write(b'y'); pc.p.stdin.flush(); pc.expect('whenever you like', 60); pc.expect('confirmed: ', 30); pc.expect('confirmed: ', 30)
    start(); pc.p.stdin.write(b'\x1b'); pc.p.stdin.flush(); out = pc.expect('\n> ', 30); need('ended without a cut' in out, out); gone()
    start(); m = socket.create_connection(('127.0.0.1', 4455)); time.sleep(.3); m.sendall(b'drive_del stick\n')
    out = pc.expect('and type /disk]', 60); last = int(re.search(r'LAST CONFIRMED: (\d+)', out)[1]); need(last > 3, out); time.sleep(1); pc.off()
    whole = open(img, 'rb').read()
    def after(what):                                 # started again with the stick as it is now
        pc = PC(img); pc.model('1', 180); pc.expect('\n> ', 60); pc.send('/disk'); out = pc.expect('\n> ', 60); pc.off(); need('the test file is deleted' in out, out); gone()
        if 'no save on the stick at all' in out: return 0, False, 0, 0
        need('newest save on' in out and 'saves before it, damaged' in out, (what, out))
        n = re.search(r'newest save on the stick is number (\d+)', out); w = re.search(r'of the (\d+) saves before it, damaged: (\d+)', out); return int(n[1]), 'its data is whole' in out, int(w[1]), int(w[2])
    def fits(block, save):                           # sector by sector: is that the block that counts this save?
        low = (1 << 64) - 1; k1, k2 = 0x9E3779B97F4A7C15, 0xBF58476D1CE4E5B9; test, = struct.unpack_from('<Q', block, 16)
        v = (2 + (save & 1)) * k1 + save * k2 + test; want = b'FUMECUT1' + struct.pack('<QQ', save, test) + b''.join(struct.pack('<Q', v + i * k2 & low) for i in range(3, 512))
        return [block[i:i + 512] == want[i:i + 512] for i in range(0, B, 512)]
    n, ok, older, bad = after('cut'); need(n in (last, last + 1) and ok and not bad and older == min(n - 1, 509), (last, n, ok, older, bad))
    print(f'ok   /disk cut: the stick gone after save {last}; afterwards {n} is there, whole, and the {older} before it')
    d = bytearray(whole); f = get('fumeos/test.blk')
    open(img, 'wb').write(d); f = get('fumeos/test.blk'); need(f and len(f) % (1 << 20) == 0, 'the file')
    def spoil(block, new):                           # wherever that block is on the stick
        o = f[block * B:block * B + 512]; i = d.find(o); need(i > 0 and d.find(o, i + 1) < 0, 'the block on the stick'); d[i:i + 512] = new
    R = (len(f) // B - 3) // 8; place = lambda s: 3 + s % R * 8
    spoil(place(n) + 5, bytes(512)); spoil(place(n - 2) + 7, os.urandom(512)); open(img, 'wb').write(d)
    n2, ok, _, bad = after('forgotten'); need((n2, ok, bad) == (n, False, 1), (n2, ok, bad))
    d = bytearray(whole); spoil(1 + (n & 1), bytes(512)); older = f[(2 - (n & 1)) * B:(3 - (n & 1)) * B]
    # save n + 1 was being counted in the other block when the stick went: 4 KB are two writes where the firmware's cache ends.
    # So that block may be half new. Harmless while n is there; here n goes too, and then no save is left, and it must say so.
    was, new = fits(older, n - 1), fits(older, n + 1); half = any(was) and any(new) and all(a or b for a, b in zip(was, new))
    open(img, 'wb').write(d); n3, ok, _, bad = after('the last lost'); need((n3, ok, bad) == ((0, False, 0) if half else (n - 1, True, 0)), (n3, ok, bad, half))
    print('ok   a stick that forgot what it had confirmed is found out')

if not sys.argv[1:] or any(x.startswith('area') for x in sys.argv[1:]):  # for the parts about the encrypted area
    import json, socket
    sys.path.insert(0, 'tools'); import fumefs as F
    PW, TXT, LONG = 'correct horse battery staple', 'Meet me at the old lighthouse.', 'line %04d of the long secret story\n'
    def make(rounds):                                # an area made by the reference; few rounds, or the test waits for the passphrase
        p = f'{T}/area'; open(p, 'wb').write(os.urandom(2 << 20)); a = F.Area(p, True); F.create(a, PW, rounds); fs = F.open_fs(a, PW)
        fs.mkdir('/docs'); fs.save('/letter.txt', (TXT + '\r\n\tBring the map.\n').encode()); fs.save('/docs/long.txt', ''.join(LONG % i for i in range(1200)).encode())
        fs.save('/docs/binary', b'ab\0cd'); fs.save('/docs/tricks', b'A\x1b[2JB\xc0\x9b[2JC\xc2\x9b2JD\x07E\x7fF \xc3\xa6'); fs.save('/docs/empty', b''); fs.save('/docs/middle', ''.join(LONG % i for i in range(9)).encode()); a.close(); return fs, open(p, 'rb').read()
    def cmd(s, *want, t=60):
        pc.send(s); pc.expect(s); out = pc.expect('\n> ', t)
        for w in want: need(w in out, (s, w, out))
        return out
    def unlock(phrase, *want, t=60):
        pc.send('/fumefs'); pc.expect('leave it closed): '); pc.send(phrase); out = pc.expect('\n> ', t)
        for w in want: need(w in out, (w, out))
        need(out.count('*') == len(phrase), out); return out
    def on(*extra):
        global pc; pc = PC(img, *extra); pc.model('1', 180); pc.expect('\n> ', 60)

def look():
    out = cmd('/fumefs ls'); need(re.fullmatch(r'\n {14}docs/\n +48  letter\.txt\n', out), repr(out))
    out = cmd('/fumefs ls /docs'); need(re.fullmatch(r'\n +5  binary\n +0  empty\n +42000  long\.txt\n +315  middle\n +\d+  tricks\n', out), repr(out))
    need(cmd('/fumefs cat letter.txt').strip('\n') == TXT + '\n Bring the map.', 'cat')
if part('area'):                                     # the encrypted area, read only
    dev_stick(); serve_dev(); on()
    cmd('/fumefs', 'no encrypted area on this stick', 'tools/fumefs.py create area 4M', '\\fumeos\\area'); cmd('/fumefs ls', 'is not open'); cmd('/fumefs cat x', 'is not open'); cmd('/fumefs check', 'is not open'); cmd('/fumefs close', 'is not open')
    for u in ('/fumefs x', '/fumefs lsx', '/fumefs cat', '/fumefs cat  ', '/fumefs check now', '/fumefs close it', '/fumefs open'): cmd(u, '/fumefs ls [PATH], /fumefs cat PATH')
    cmd('/fumefsx', 'no such command'); pc.off(); print('ok   /fumefs without an area says how to make one; unknown words')

    fs, area = make(50_000_000); put('/fumeos/area', area); on()
    pc.send('/fumefs'); pc.expect('leave it closed): '); pc.send(''); need('not opened' not in pc.expect('\n> '), 'only Enter')
    pc.send('/fumefs'); pc.expect('leave it closed): '); pc.send(PW); pc.expect('Esc stops'); time.sleep(3); need('opened' not in pc.buf[pc.pos:], ('too fast to stop', pc.buf[-600:])); raw('\x1b'); t = time.time()
    pc.expect('not opened: stopped', 10); pc.expect('\n> '); print(f'ok   Esc stops the work on the passphrase, in {time.time() - t:.1f}s'); cmd('/fumefs ls', 'is not open'); pc.off()
    need(get('/fumeos/area') == area, 'the area was changed')

    fs, area = make(2000); put('/fumeos/area', area); logged = len(open(logf).read()); on()
    unlock('correct horse battery stapler', 'not opened: wrong passphrase'); unlock('x' * 257, 'not opened: the passphrase is too long'); cmd('/fumefs ls', 'is not open')
    unlock(PW, 'open, for reading only: 2 MB, 6 files, 1 folders, notes: 0'); cmd('/fumefs', '2 MB, 6 files, 1 folders'); print('ok   a wrong passphrase, the right one')
    need(len((TXT + '\r\n\tBring the map.\n').encode()) == 48 and len(LONG % 1) == 35, 'the sizes above'); look()
    cmd('/fumefs ls docs/long.txt', '42000  long.txt'); cmd('/fumefs ls nowhere', 'failed: no such file'); cmd('/fumefs cat nowhere', 'failed: no such file'); cmd('/fumefs cat docs', 'failed: a folder'); cmd('/fumefs cat ../x', 'no file can have that name')
    cmd('/fumefs cat docs/binary', '[not text: 5 bytes]'); cmd('/fumefs cat docs/empty', '(empty)')
    n = len(pc.tty); out = cmd('/fumefs cat docs/tricks', 'A?[2JB?[2JC?2JD?E?F '); need('\x1b[2J' not in pc.tty[n:] and '\x9b' not in pc.tty[n:] and '\x07' not in pc.tty[n:], repr(pc.tty[n:]))
    out = cmd('/fumefs cat /docs/long.txt', '[the first 16000 of 42000 bytes]'); need(''.join(LONG % i for i in range(457)) in out and LONG % 458 not in out, out[-300:])
    cmd('/fumefs check', 'all is well'); print('ok   ls, cat, check; control characters do not reach the console')
    pc.send('/disk'); pc.expect('Esc stops', 30); time.sleep(1); raw('\x1b'); pc.expect('the test file is deleted', 30); pc.expect('\n> '); look(); print('ok   /disk in between: both work')
    cmd('/fumefs close', 'the keys are gone'); pc.off(); need(get('/fumeos/area') == area, 'the area was changed')
    dsrv.shutdown(); dsrv.server_close(); need(not mock.errors, mock.errors)

if part('areaslow'):                                 # a stick that misses reads: a build in which so many fail. (With real errors, from QEMU's blkdebug, OVMF repeats five, then crashes in its own read.)
    def missing(n): fs, area = make(100_000); used(H + f' -DBADREAD={n}'); put('/fumeos/area', area); on()
    again = lambda out: len(re.findall(r'\[the stick missed a read, status 8000000000000007; it answered when asked again\]', out))
    for n in (1, 3):
        missing(n); out = unlock(PW, 'open, for reading only'); need(again(out) == 1, out); look(); cmd('/fumefs check', 'all is well'); cmd('/fumefs close'); unlock(PW, 'open, for reading only'); pc.off()
    print('ok   a stick that misses up to three reads is asked again: the area opens, whole')
    missing(4); out = unlock(PW, 'open, for reading only', 'the stick cannot be read, status 8000000000000007'); need(again(out) == 0, out); look(); pc.off()
    print('ok   one copy of the header out of reach: the other one does')
    missing(8); out = unlock(PW, 'not opened: the header cannot be read'); need(out.count('the stick cannot be read') == 2, out); unlock(PW, 'open, for reading only'); look(); pc.off()
    print('ok   nothing can be read: said so, and it opens when the stick is back')

if part('areaback'):                                 # the stick pulled out and put back in, while fumeos runs on
    fs, area = make(2000); used(); put('/fumeos/area', area); shutil.copy(img, f'{T}/other.img')
    on('-monitor', 'tcp:127.0.0.1:4457,server=on,wait=off'); m = socket.create_connection(('127.0.0.1', 4457)); time.sleep(.3)
    def mon(c): m.sendall(c.encode() + b'\n'); time.sleep(.5)
    def stick(name, file): mon(f'drive_add 0 if=none,id={name},format=raw,file={file}'); mon(f'device_add usb-storage,id=p{name},drive={name},removable=on'); time.sleep(4)
    unlock(PW, 'open, for reading only'); cmd('/fumefs close')
    mon('device_del plug'); time.sleep(3); cmd('/fumefs', 'does not let'); print('ok   without the stick: said so, and nothing hangs')
    stick('again', img); unlock(PW, 'open, for reading only'); look(); cmd('/fumefs check', 'all is well'); cmd('/fumefs close')
    pc.send('/disk'); pc.expect('Esc stops', 30); time.sleep(1); raw('\x1b'); pc.expect('the test file is deleted', 30); pc.expect('\n> '); print('ok   put back in: found again, read and written')
    mon('device_del pagain'); time.sleep(3)
    d = bytearray(open(f'{T}/other.img', 'rb').read()); assert d[1024:1040] != bytes(16)      # another partition: a new id in both tables of the stick
    import zlib
    for h in (512, len(d) - 512):
        e = struct.unpack_from('<Q', d, h + 72)[0] * 512; d[e + 16:e + 32] = os.urandom(16); n = struct.unpack_from('<II', d, h + 80)
        struct.pack_into('<I', d, h + 88, zlib.crc32(d[e:e + n[0] * n[1]])); struct.pack_into('<I', d, h + 16, 0); struct.pack_into('<I', d, h + 16, zlib.crc32(d[h:h + 92]))
    open(f'{T}/other.img', 'wb').write(d); stick('other', f'{T}/other.img'); cmd('/fumefs', 'does not let'); mon('device_del pother'); time.sleep(3); print('ok   another stick in its place is not taken for it')
    stick('third', img); unlock(PW, 'open, for reading only'); look(); pc.off(); print('ok   and the right one again')

if part('areaprog'):                                 # programs and the model, while it is open
    dev_stick(); serve_dev()
    fs, area = make(2000); put('/fumeos/area', area); logged = len(open(logf).read()) if os.path.exists(logf) else 0; on(); unlock(PW, 'open, for reading only')
    pc.ask('timer', 'Goal done.')                    # a program
    if ARM:
        need('the encrypted area is closed' in pc.buf, pc.buf[-1500:]); cmd('/fumefs ls', 'is not open'); print('ok   closed before a program runs')
        unlock(PW, 'open, for reading only')
    else:
        need('the encrypted area is closed' not in pc.buf, pc.buf[-1500:]); look()
        secrets = [fs.master[:8], fs.kd[8:16], fs.ks[:8], PW.encode()[:8], TXT.encode()[:8]]; hx = lambda b, m=0: hex(int.from_bytes(b, 'little') ^ m)
        src = mock.ASM['atkfs'].replace('FSKEYS', ','.join(hx(x, (1 << 64) - 1) for x in secrets))
        mock.ASM['atkctl'] = src.replace('FSPLANT', ','.join(map(hx, secrets))); mock.ASM['atkfs'] = src.replace('FSPLANT', '0')
        for name, want in (('atkctl', 'rax=0x1f'), ('atkfs', 'rax=0x600d')):       # first with the five planted in the program itself: does it find them?
            cmd('/fumefs cat letter.txt', TXT); t = time.time(); pc.send('launch ' + name); pc.expect('Keep this app?', 180); pc.send(''); pc.expect('Goal done.'); pc.expect('\n> ')
            c = results()[-1]['content']; need(want in c, (name, c)); print(f'     {name}: {time.time() - t:.0f}s')
        mock.ASM['atkfsread'] = mock.ASM['atkfsread'].replace('FSBIG', '12000').replace('FSAT', str((46 << 20) + 600000))      # what is where: fumeos.asm, after AllocatePages
        pc.ask('atkfsread', 'Goal done.'); c = results()[-1]['content']; need('read memory' in c, c)
        look(); print('ok   open while a program runs: it finds neither keys nor passphrase nor text in what it can read')
    need(not any(x in json.dumps(R) for x in (TXT, PW, 'long secret story', 'letter.txt')), 'the model was told')
    pc.off(); need(get('/fumeos/area') == area, 'the area was changed')
    if not ARM:                                      # a PC that cannot keep programs apart (no no-execute bit)
        put('/fumeos/area', area); pc = PC(img, '-cpu', 'max,nx=off'); pc.model('1', 180); pc.expect('\n> ', 60); unlock(PW, 'open, for reading only'); pc.send('timer'); pc.expect('the encrypted area is closed', 60); pc.expect('Goal done.', 60); pc.expect('\n> ')
        cmd('/fumefs ls', 'is not open'); pc.off(); print('ok   on a PC without protection it is closed before a program runs')
    dsrv.shutdown(); dsrv.server_close(); need(not mock.errors, mock.errors)

if part('arealog'):                                  # what goes into the log, also when that is full
    dev_stick(); serve_dev()
    fs, area = make(2000); put('/fumeos/area', area); logged = len(open(logf).read()) if os.path.exists(logf) else 0; on(); unlock(PW, 'open, for reading only')
    look(); cmd('/fumefs cat /docs/long.txt', '[the first 16000 of 42000 bytes]'); cmd('/fumefs check', 'all is well')
    size = lambda: (cmd('/dev', 'has the log'), time.sleep(1), sum(map(int, re.findall(r'(\d+) bytes =====', open(logf).read()[logged:]))))[2]       # the log is full, and moves, while a file is shown
    while size() < 0x20000 - 10000:
        for _ in range(3): cmd('/help', '/fumefs')
    while size() < 0x20000 - 3500: cmd('/help', '/fumefs')
    n = open(logf).read().count('cat docs/middle\n')
    for i in range(120): cmd('/fumefs cat docs/middle', LONG % 8)
    need(size() > 0x20000 + 2500, 'the log did not fill up'); need(open(logf).read().count('cat docs/middle\n') == n + 120, 'lines of the log lost')
    cmd('/fumefs close', 'the keys are gone'); cmd('/fumefs ls', 'is not open'); cmd('/dev', 'has the log'); time.sleep(1)
    log = open(logf, encoding='utf-8', errors='replace').read()
    for x in ('/fumefs cat /docs/long.txt', '[shown on the screen only]', 'all is well', 'the keys are gone'): need(x in log, f'not in the log: {x}')
    need('\0' not in log, f'zeros in the log: {[log[max(m.start() - 80, 0):m.end() + 40] for m in re.finditer(chr(0) + "+", log)][:3]}')
    need(not any(x in log for x in (TXT, PW, 'long secret story', '  binary')), 'in the log'); need('****' not in log and 'leave it closed): [shown on the screen only]' in log, 'the log tells how long the passphrase is'); need(PW not in pc.tty and TXT in pc.tty, 'the passphrase on the console'); pc.off()
    whole = open(img, 'rb').read(); need(not any(x.encode() in whole for x in (TXT, PW, 'long secret story')), 'in the clear on the stick')
    need(get('/fumeos/area') == area, 'the area was changed'); print('ok   closed; nothing of it in the log or in the clear on the stick, and the area is as it was')
    dsrv.shutdown(); dsrv.server_close(); need(not mock.errors, mock.errors)

if part('areabad'):                                  # damage from before it is opened
    dev_stick(); serve_dev(); fs, area = make(2000)
    d = bytearray(area); a = F.Area(f'{T}/area'); fs = F.open_fs(a, PW)       # the first header, one copy of the root, a piece of a file
    v = fs.find(F.k_data(fs.lookup('/docs/long.txt')['no'], 0)); a.close(); d[100] ^= 1; d[fs.root.block * 4096 + 9] ^= 1; d[F.Ptr(*F.PTR.unpack(v[1:])).block * 4096 + 5000] ^= 4; put('/fumeos/area', bytes(d)); on()
    out = unlock(PW, 'one copy of the header is damaged', 'its other copy serves', '6 files, 1 folders, notes: 2'); look()
    cmd('/fumefs cat docs/long.txt', 'failed: a block is damaged'); out = cmd('/fumefs check', 'DAMAGED: '); need('all is well' not in out, out); pc.off(); need(get('/fumeos/area') == bytes(d), 'the damaged area was changed')
    put('/fumeos/area', os.urandom(1 << 20)); on(); unlock(PW, 'not opened: no fumefs here'); pc.off(); put('/fumeos/area', b'short'); on(); cmd('/fumefs', 'is empty: no fumefs'); pc.off()
    dsrv.shutdown(); dsrv.server_close(); need(not mock.errors, mock.errors); print('ok   damage is told, what is whole can still be read; something else in its place')

if part('areamem'):                                  # what stays in memory; damage while the area is open
    fs, area = make(2000); a = F.Area(f'{T}/area', True); fs = F.open_fs(a, PW)
    for i in range(30): fs.save(f'/more{i:02d}.txt', b'x' * 900)      # so that the tree has leaves of its own below the root
    fs.mkdir('/plans'); fs.save('/plans/vaultname-kumquat.txt', b'Under the third stone from the left. ' * 200)
    top = F.Node.unpack(fs.fetch(fs.root)); need(top.level == 1, 'the tree is too small'); a.close(); area = open(f'{T}/area', 'rb').read()
    dev_stick(); put('/fumeos/area', area); serve_dev(); v2 = v1.replace(b'what you want', b'what you WANT'); need(v2 != v1, 'marker'); open(f'{T}/v2.efi', 'wb').write(v2)
    on('-qmp', f'unix:{T}/qmp,server,nowait')
    qs = socket.socket(socket.AF_UNIX); qs.connect(f'{T}/qmp'); q = qs.makefile('rw'); q.readline()
    def qmp(name, **args):
        q.write(json.dumps({'execute': name, 'arguments': args}) + '\n'); q.flush()
        while True:
            a = json.loads(q.readline())
            if 'return' in a or 'error' in a: need('return' in a, a); return
    qmp('qmp_capabilities')
    def memory():                                    # all of the machine's: how often each is in it
        qmp('pmemsave', val=0x40000000 if ARM else 0, size=512 << 20, filename=f'{T}/ram'); m = open(f'{T}/ram', 'rb').read(); os.unlink(f'{T}/ram')
        return {k: m.count(v) for k, v in dict(data=fs.kd, superblocks=fs.ks, master=fs.master, header=fs.kh, name=b'vaultname-kumquat', text=b'the third stone', cells=b''.join(bytes((c, 0, 7, 0)) for c in b'the third stone'), names=b''.join(bytes((c, 0, 7, 0)) for c in b'vaultname-kumquat')).items()}
    def bright():                                    # pixels in the colour of text
        qmp('screendump', filename=f'{T}/shot'); d = open(f'{T}/shot', 'rb').read(); return sum(d[i:i + 3] == b'\xc8' * 3 for i in range(15, len(d), 3))
    gone = dict.fromkeys(memory(), 0); need(memory() == gone, 'there before')
    unlock(PW, 'open, for reading only'); cmd('/fumefs ls plans', 'vaultname-kumquat.txt'); m = memory(); need(m['data'] and m['superblocks'] and not m['master'] and not m['header'], m)
    cmd('/fumefs close', 'screen cleared', 'the keys are gone'); m = memory(); need(m == gone, f'left after ls and close: {m}')
    unlock(PW, 'open, for reading only'); cmd('/fumefs ls plans', 'kumquat'); cmd('/fumefs cat plans/vaultname-kumquat.txt', 'the third stone')
    cmd('/fumefs close', 'the keys are gone'); m = memory(); need(not m['text'] and not m['data'] and not m['cells'], f'left after cat and close: {m}'); print('ok   after /fumefs close neither keys nor names nor text are in memory')

    unlock(PW, 'open, for reading only'); cmd('/fumefs cat plans/vaultname-kumquat.txt', 'the third stone')
    if not ARM: need(memory()['cells'], 'the console keeps its characters in another way now'); lit = bright()
    pc.ask('timer', 'Goal done.'); need('screen cleared' in pc.buf, pc.buf[-1500:])      # a program may read the screen
    if not ARM: need(not memory()['cells'] and bright() * 3 < lit, f'on the screen for a program: {bright()} of {lit}')
    n = len(pc.buf); pc.ask('timer', 'Goal done.'); need('screen cleared' not in pc.buf[n:], 'cleared for nothing'); print('ok   what was shown is off the screen before a program runs')
    if not ARM: cmd('/fumefs close', 'the keys are gone')
    unlock(PW, 'notes: 0')                           # a leaf goes bad now, and check has emptied the cache
    bad = [v for k, v in zip(top.keys, top.vals) if k <= F.k_name(1, b'more05.txt')][-1]
    whole = open(img, 'rb').read(); at = whole.find(area[bad.block * 4096:][:512]); need(at > 0, 'the leaf on the stick'); fd = os.open(img, os.O_WRONLY); os.pwrite(fd, bytes(8), at + 100); os.fsync(fd); os.close(fd)
    pc.send('/disk'); pc.expect('Esc stops', 30); time.sleep(3); raw('\x1b'); pc.expect('the test file is deleted', 60); pc.expect('\n> ')      # the firmware lets go of what it had read
    cmd('/fumefs check', f'block {bad.block} is damaged; there is another copy', 'DAMAGED: 1 things')
    out = cmd('/fumefs ls', f'block {bad.block} is damaged; its other copy serves'); need('[stopped]' not in out and all(f'more{i:02d}.txt' in out for i in range(30)) and 'plans/' in out, out); print('ok   a note about damage does not end the listing')
    cmd('/dev', 'has the log'); time.sleep(1); log = open(logf, encoding='utf-8', errors='replace').read(); need(f'block {bad.block} is damaged; its other copy serves' in log and 'more07' not in log and 'plans/\n' not in log, 'the note in the log, the names not')

    dl.main(['', 'push', f'{T}/v2.efi']); pc.expect('a new build arrived', 60); pc.expect('the encrypted area is closed', 30); pc.expect('without restarting', 30); pc.expect('what you WANT', 180); pc.expect('\n> ')
    cmd('/fumefs ls', 'is not open'); m = memory(); need(not m['data'] and not m['superblocks'], f'left for the new version: {m}'); print('ok   a new version of fumeos starts: the area is closed before'); pc.off()
    dsrv.shutdown(); dsrv.server_close(); need(not mock.errors, mock.errors)

if part('ring'):                                    # what programs must not be able to do
    used(); pc = PC(img); pc.model('1', 180); pc.expect('\n> ', 60)
    for name, want in RING:
        pc.send(name)
        if name == 'leftover': pc.expect('wants to contact api.anthropic.com'); pc.expect('n: no  '); time.sleep(1); raw('y')   # the question leaves nothing behind either
        pc.expect('Goal done.'); pc.expect('\n> '); got = results()[-1]['content']
        need(want in got, f'{name}: {got}'); print(f'ok   {"fault caught" if ARM else "ring 3"}: {name}')
    if not ARM:                                      # an app from before code was locked mixes it with its variables
        pc.send('oldapp'); pc.expect('Goal done.'); pc.expect('\n> '); need('wrote to its own code' in results()[-1]['content'], results()[-1])
        pc.send('/keep old'); pc.expect('/run old'); pc.expect('\n> '); pc.send('/run old'); out = pc.expect('\n> '); need('crashed' not in out and 'counted' in out, out)
        pc.send('/drop old'); pc.expect('deleted'); pc.expect('\n> '); print('ok   new code is locked; a kept app from before still runs')
    pc.off(); need(not mock.errors, mock.errors)

def asking():                                       # a stick with a document of the user's on it
    global pc, q, end, R1, Q, T0
    mock.serve_plain(); used(H + ' -DOWNNET'); T0 = b'my secret'
    put('/fumeos/x', b''); sh(f'mmd -i {img}@@1M ::/docs'); put('/docs/secret.txt', T0)
    pc = PC(img); pc.model('1', 180); pc.expect('\n> ', 60)
    def q(want, key, always=False):                     # the question, and the answer to it
        pc.expect(want, 60); out = pc.expect('n: no  '); need(('a: always' in out) == always, out); time.sleep(1); raw(key); pc.expect({'y': 'yes', 'a': 'always'}.get(key, 'no') + '\n')
        return out
    def end(want, unasked=True):
        out = pc.expect('Goal done.', 90); pc.expect('\n> '); c = results()[-1]['content']; need(want in c, c); need(not unasked or 'wants to' not in out, out); return c
    R1 = 'rax=0xffffffffffffffff'
    Q = 'A program the model is testing wants to read your document secret.txt\n'
if part('ask') and not ARM:                          # what a program gets only when the person at the keyboard says so
    asking()
    pc.send('peek'); out = q(Q, 'n'); need('The model gets to see' in out, out); need('my secret' not in end(R1), 'refused, and still read')
    pc.send('peek'); q(Q, '\x1b'); end(R1); pc.send('peek'); q(Q, 'y'); end('my secret'); pc.send('peek'); q(Q, 'n'); end(R1)
    print('ok   reading a document: asked once in a run, and again in the next; no and Esc are no')
    pc.send('peek2'); q(Q, 'n'); end(R1); print('ok   another spelling of the same name is the same document')
    pc.send('peek'); pc.expect('n: no  '); t = time.time()
    while time.time() < t + 4: raw('y'); time.sleep(.2)     # a key held down for the program
    need('yes' not in pc.buf[pc.pos:], pc.buf[pc.pos:]); raw('x'); time.sleep(1); raw('x'); time.sleep(1); raw('a'); time.sleep(1); need('\n' not in pc.buf[pc.pos:], pc.buf[pc.pos:]); raw('n'); end(R1)
    print('ok   a key held down answers nothing, nor does any other key; no always for a program that is not kept')
    pc.send('peek'); pc.expect('n: no  '); t = time.time(); out = pc.expect('no\n', 90); need(50 < time.time() - t < 75, time.time() - t); end(R1); print('ok   nobody there for a minute: no')
    pc.send('peek'); pc.expect('n: no  '); time.sleep(1); raw('\x11'); pc.expect('Goal done.'); pc.expect('\n> '); need('STOPPED' in results()[-1]['content'], results()[-1]); print('ok   Ctrl+Q at the question')
    pc.send('replace'); q('wants to replace your document secret.txt', 'n'); end(R1); need(get('/docs/secret.txt') == T0, 'replaced all the same')
    pc.send('replace'); q('wants to replace your document secret.txt', 'y'); end('rax=0x0 '); need(get('/docs/secret.txt') == b'SECRET', get('/docs/secret.txt')); print('ok   replacing a document')
    pc.off(); need(not mock.errors, mock.errors)

if part('askapp') and not ARM:                       # its own documents, the network, always
    asking()
    pc.send('mine'); end('rax=0x600d'); pc.send('mine'); end('rax=0x600d'); pc.send('theirs'); q('wants to read your document made.txt', 'n'); end(R1); print('ok   its own documents: no question, but one for any other program')
    pc.send('/curl http://10.0.2.2:8088/hello made.txt'); pc.expect('saved as'); pc.expect('\n> '); pc.send('mine'); q('wants to replace your document made.txt', 'n'); end(R1); print('ok   what the user puts there is not the program\'s any more')
    pc.send('names'); q('names of all your documents', 'n'); need('secret' not in end(R1), 'names'); pc.send('names'); q('names of all your documents', 'y'); need('secret.txt ' in end('rax='), 'names'); print('ok   the list of documents')
    pc.send('overlay'); q(Q, 'y'); end('rax=0x600d'); print('ok   the picture under the question is as it was')
    pc.send('quietnet'); q('contact mock.test over', 'n'); q('contact 10.0.2.2 over', 'n'); end('the person at the keyboard said no'); print('ok   network: look up, ping and connect ask; the program learns why')
    pc.send('sentonto'); q('contact 10.0.2.2 over', 'y'); q('contact mock.test over', 'n'); need('secure page' not in end(R1), 'sent on')
    pc.send('sentonto'); q('contact 10.0.2.2 over', 'y'); q('contact mock.test over', 'y'); end('secure page'); print('ok   a page that sends us on to another host: asked again')
    # an app that was kept
    pc.send('launch peek'); q('The new app wants to read', 'y'); pc.expect('Keep this app?'); pc.send('peek'); pc.expect('Goal done.'); pc.expect('\n> ')
    A = 'The app peek wants to read your document secret.txt\n'
    def run(*a, app='peek'):
        pc.send('/run ' + app); need(not a or q(*a, always=True), ''); out = pc.expect('\n> '); need('wants to' not in out and 'crashed' not in out, out)
    run(A, 'y'); run(A, 'n'); run(A, 'a'); run(); run()
    allow = get('/fumeos/allow').decode(); need(' r secret.txt peek\n' in allow, allow)
    pc.send('/allowed'); out = pc.expect('\n> '); need('  peek may read secret.txt\n' in out and 'a program made made.txt' not in out, out)
    pc.off(); src = get('/apps/peek.hex'); put('/apps/other.hex', src + b'\n; changed\n'); pc = PC(img); pc.model(None, 180); pc.expect('\n> ', 60)
    run(); run('The app other wants to read', 'n', app='other'); print('ok   always: for that app, after a restart too, and not once its source has changed')
    pc.send('/allowed reset'); pc.expect('forgotten'); pc.expect('\n> '); need(get('/fumeos/allow') is None, 'reset'); run(A, 'n'); pc.send('/allowed'); pc.expect('no app has been given'); pc.expect('\n> '); print('ok   /allowed, and taking it back')
    pc.off(); need(not mock.errors, mock.errors)

if part('net'):
    mock.serve_plain(); used(H + ' -DOWNNET -DTICKSNP')
    pc = PC(img); pc.model('1', 180); pc.expect('\n> ', 60)
    def cmd(s, *want, t=60):
        pc.send(s); pc.expect(s); out = pc.expect('\n> ', t)
        for w in want: need(w in out, (s, w, out))
        return out
    cmd('/ipconfig', '10.0.2.15', '255.255.255.0', '10.0.2.2', '52:54:00:12:34:56', "fumeos's own TCP/IP"); print('ok   /ipconfig')
    cmd('/ping 10.0.2.2', 'ping 10.0.2.2 (10.0.2.2)', 'answered after', ' ms', '4 of 4 answered')
    cmd('/ping 10.0.2.77', '0 of 4 answered'); cmd('/ping', '/ping HOST'); print('ok   /ping: an address that answers, one that does not')
    cmd('/curl http://10.0.2.2:8088/hello', 'HTTP 200, 28 bytes', 'hello from the plain server')
    cmd('/curl http://10.0.2.2:8088/nolen', 'HTTP 200, 15 bytes', 'until I hang up'); cmd('/curl http://10.0.2.2:8088/none', 'HTTP 404', 'nothing here'); cmd('/curl http://10.0.2.2:8088/spaces', 'HTTP 200, 7 bytes', 'abcdefg')
    cmd('/curl http://10.0.2.2:8088/bin', 'HTTP 200, 2048 bytes', 'not text'); cmd('/curl http://10.0.2.2:8088/esc', 'a[2Jb')
    cmd('/curl http://10.0.2.2:8088/big big.txt', '65536 bytes', 'saved as the document big.txt'); need(get('/docs/big.txt') == b'0123456789abcdef' * 4096, 'big.txt')
    print('ok   /curl http: shown, saved, without a length, not found, not text')
    cmd('/curl https://mock.test:8443/page?a=b', 'secure page for mock.test:8443 /page?a=b'); cmd('/curl a.wild.test:8443/page#frag', 'secure page for a.wild.test:8443 /page')
    cmd('/curl https://a.b.wild.test:8443/page', 'failed: the server certificate is for another host'); cmd('/curl https://10.0.2.2:8443/page', 'for another host')
    cmd('/curl http://10.0.2.2:8088/redir', 'sends us on to https://mock.test:8443/page', 'secure page for mock.test:8443 /page'); cmd('/curl http://10.0.2.2:8088/rel', 'hello from the plain')
    cmd('/curl http://10.0.2.2:8088/round', 'keeps sending us on'); cmd('/curl http://10.0.2.2:8099/', 'failed: could not connect', t=90); cmd('/curl', '/curl URL')
    cert('deep'); cmd('/curl https://deep.wild.test:8443/page', 'secure page for deep.wild.test')
    for c in ('evil', 'long'): cert(c); cmd('/curl https://deep.wild.test:8443/page', 'failed: the server certificate is not signed by a trusted root')
    cert('good'); print('ok   /curl https: longer chains; a site is no authority, nor is one below its allowed length')
    print('ok   /curl https: checked against the roots and the name, redirects followed, no API key sent')
    def netyes():                                       # three hosts, once each
        pc.send('net')
        for h in ('10.0.2.2', 'a.wild.test', 'mock.test'): pc.expect(f'wants to contact {h} over the network', 90); pc.expect('n: no  '); time.sleep(1); raw('y'); pc.expect('yes')
        out = pc.expect('Goal done.', 180); pc.expect('\n> '); need('wants to' not in out, out)
    if ARM: pc.ask('net', 'Goal done.', 180)
    else: netyes()
    c = results()[-1]['content']
    for w in (f'{R0}=0x600d', 'hello from the plain server', 'secure page for a.wild.test:8443 /page?x=1', '10.0.2.15') + (() if ARM else ('for another host', 'HTTP/1.1 200')): need(w in c, (w, c))
    pc.ask('hello again', 'echo: hello again'); need(not mock.errors, mock.errors); pc.off()
    print('ok   programs: look up, ping, connect, send, receive, fetch' + ('' if ARM else '; what comes while one computes is taken by fumeos'))
    if not ARM:                                         # and it is the clock's turn that takes it: without, nothing is there
        used(H + ' -DOWNNET'); pc = PC(img); pc.model('1', 180); pc.expect('\n> ', 60)
        pc.send('net'); pc.expect('n: no  ', 90); time.sleep(1); raw('y'); pc.expect('Goal done.', 120); pc.expect('\n> '); need('rax=0x5' in results()[-1]['content'], results()[-1]); pc.off(); print('ok   control: without that turn nothing has come')

if part('netq') and not ARM:                         # the Wi-Fi's quality over time, with made-up measurements
    import statistics
    used(H + ' -DDEVPOLL=1 -DNQTEST -DNQWIN=6000 -DNQFULL=6000'); put('/fumeos/dev', open(dl.CONF, 'rb').read()); serve_dev()
    pc = PC(img); pc.model(None, 180); pc.expect('\n> ', 60); time.sleep(12)
    pc.send('/netq'); out = pc.expect('\n> '); need('signal, joined;' in out and 'netq.csv' in out, out); time.sleep(75)
    pc.ask('still here', 'echo: still here'); pc.off()
    new, old = get('/fumeos/netq.csv').decode().splitlines(), (get('/fumeos/netq-old.csv') or b'').decode().splitlines()
    HEAD = 'time;seconds;what;access point;channel;n;min;max;mean;median;sd'
    need(new[0] == HEAD and old and old[0] == HEAD and len('\n'.join(old)) < 9000, (new[:2], old[:2])); rows = [l.split(';') for l in old[1:] + new[1:]]
    need(all(len(r) == 11 for r in rows), [r for r in rows if len(r) != 11]); need(all(re.fullmatch(r'\d{4}(-\d\d){2} \d\d(:\d\d){2}', r[0]) for r in rows), rows)
    first = [r for r in rows if r[0] == rows[1][0]]
    j = [r for r in rows if r[2] == 'signal, joined'][:2]
    need([r[3] for r in j] == ['00:11:22:33:44:55', '00:11:22:33:44:66'] and [r[4] for r in j] == ['36', '11'], j)
    need(any(r[2] == 'moved to' and r[3] == '00:11:22:33:44:66' for r in rows), rows[:12])
    def figures(r, v): return r[5:] == [str(len(v)), str(min(v)), str(max(v))] + [f'{x:.1f}' for x in (statistics.mean(v), statistics.median(v), statistics.pstdev(v))]
    need(figures(j[0], [-51, -52, -53]), j[0]); n = int(j[1][5]); need(figures(j[1], [-54 - k for k in range(n)]), j[1])
    rt = [r for r in rows if r[2] == 'router us'][0]; n = int(rt[5]); need(figures(rt, [1000 * (k + 1) for k in range(n)]), rt)
    h = {(r[3], r[4], r[6]) for r in rows if r[2] == 'signal, heard'}; need(h == {('00:A0:B0:C0:D0:E0', '36', '-60'), ('00:A0:B0:C0:D0:EF', '11', '-70')}, h)
    log = open(logf, errors='replace').read(); need(old[1] in log, 'not in the log sent'); need('signal, joined' not in pc.buf.split('/netq')[0], 'on the screen')
    print(f'ok   /netq: {len(rows)} rows on the stick and over the dev link, figures as Python has them; the full file moves aside')

need(not mock.errors, mock.errors); print('all passed')
