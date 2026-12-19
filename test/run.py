"""Boots fumeos from a virtual USB stick and drives it over the serial console.
ARCH=arm runs the same suite on the ARM build, in a 64-bit ARM virtual machine."""
import os, re, shutil, subprocess, sys, threading, time
sys.path.insert(0, 'test'); sys.dont_write_bytecode = True
import mock
T = '/tmp/t'; os.makedirs(T, exist_ok=True)
sh = lambda c: subprocess.run(c, shell=True, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

ARM = os.environ.get('ARCH') == 'arm'
R0, ME, NOP = ('x0', 'BOOTAA64.EFI', 'D503201F') if ARM else ('rax', 'BOOTX64.EFI', '90')

def build(name, flags=''):
    sh(f'cd src && nasm -f bin {flags} -o {T}/{name}.x64 fumeos.asm')
    sh(f'cd src && python3 ../tools/arm.py fumeos.asm {T}/{name}.a64 {flags}')
    sh(f'rm -f {T}/{name}.img; python3 tools/mkusb.py {T}/{name}.x64 {T}/{name}.img {T}/{name}.a64')
    shutil.copy(f'{T}/{name}.{"a64" if ARM else "x64"}', f'{T}/{name}.efi')
    return f'{T}/{name}.img'

def position_independent():
    for o in (0, 0x100000):
        sh(f'cd src && python3 ../tools/arm.py fumeos.asm {T}/o{o}.bin --base {o}' if ARM else f'cd src && nasm -f bin -DORIGIN={o} -o {T}/o{o}.bin fumeos.asm')
    a, b = (open(f'{T}/o{o}.bin', 'rb').read()[0x1000:] for o in (0, 0x100000))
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
    def send(self, s):
        self.p.stdin.write(s.encode() + b'\r'); self.p.stdin.flush()
    def ask(self, s, want, timeout=60):
        self.send(s); out = self.expect(want, timeout); self.expect('\n> '); print(f'ok   {s[:40]}'); return out
    def off(self):
        self.p.kill(); self.p.wait()

def need(cond, what):
    if not cond: print('FAIL', what); sys.exit(1)

d = position_independent(); need(not d, f'absolute references at {d}'); print('ok   position independent')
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
gen good prime256v1; sign good inter "-sha256 -days 30" "subjectAltName=DNS:x.test,DNS:mock.test"
gen wrong prime256v1; sign wrong inter "-sha256 -days 30" "subjectAltName=DNS:mock.tess,DNS:a.mock.test"
gen old prime256v1; sign old inter "-sha256 -not_before 20250101000000Z -not_after 20250201000000Z" "subjectAltName=DNS:mock.test"
cp inter.key rogue.key; cp inter.csr rogue.csr; sign rogue other "-sha384 -days 30" "basicConstraints=critical,CA:TRUE"
cat good.pem inter.pem > good.crt; cat wrong.pem inter.pem > wrong.crt; cat old.pem inter.pem > old.crt; cat good.pem rogue.pem > rogue.crt
cat good.pem wrong.pem > nointer.crt""")
cert = lambda n: mock.ctx.load_cert_chain(f'{T}/{n}.crt', f"{T}/{'good' if n in ('rogue', 'nointer') else n}.key")
cert('good'); srv = mock.serve()
H = f"""-DHOST="'mock.test'" -DOHOST="'mock.test'" -DADDR=0x0202000A -DPORT=8443 -DTESTROOT='"{T}/root.bin"'"""

img = build('mock', H)
pc = PC(img, '-qmp', f'unix:{T}/qmp,server,nowait')
pc.expect('fumeos\n', 120); pc.expect('API key: ', 60); print(f'ok   booted from USB to key prompt in {time.time()-pc.t0:.0f}s')
cert('wrong'); pc.send('sk-ant-wrong')
for n, why in (('old', 'for another host'), ('rogue', 'has expired'), ('nointer', 'not signed by a trusted root'), ('good', 'not signed by a trusted root')):
    pc.expect(why); pc.expect('Enter to retry '); cert(n); pc.send(''); print('ok   refused certificate:', why)
need(not mock.seen_keys, 'key sent to an unauthenticated server')
pc.expect('invalid x-api-key'); pc.expect('API key: '); print('ok   bad key rejected')
pc.send(mock.KEY); out = pc.expect('model number: ')
need('*' * len(mock.KEY) in out and mock.KEY not in pc.buf, 'key masked'); need('1  model-one' in out and '2  model-two' in out, out)
pc.send('7'); pc.expect('model number: '); pc.send('2'); pc.expect('using model-two'); pc.expect('\n> '); print('ok   key pasted, model chosen')

R = mock.requests
res = lambda n=-1: R[-1]['messages'][-1]['content'][n]
def tool(name, *want, error):
    pc.ask(name, 'Done.')
    for w in want: need(w in res()['content'], f'{name}: {w!r} not in {res()["content"]!r}')
    need(res().get('is_error', False) == error, f'{name}: is_error')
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
    tool('fault', 'vector=0x0 ', 'ax=0x12345678', '(base+0x7)', error=True)
    tool('pagefault', 'vector=0xd ', '(base+0xa)', error=True)
tool('loop', 'TIMEOUT', error=True)
tool('badhex', 'expected two hex digits', 'near: zz ' + ('D65F03C0' if ARM else 'C3'), error=True)
tool('nolabel', 'undefined label', error=True)
pc.ask('both', 'Done.'); need(len(R[-1]['messages'][-1]['content']) == 2, 'two results'); need('abc' in res(0)['content'] and res(1)['is_error'], 'both')
out = pc.ask('slow', 'worth the wait', 90)
need('[waiting 3s' in out and '[waiting 9s' in out and 'h"m' in out and re.search(r'\[thinking 1\ds', out) and 'c2ln' not in out, out)
need('\x1b[36m' in pc.tty, 'thoughts in colour')
def screen(s):                                      # replay backspaces: what is left to see
    rows = [[]]; c = 0
    for ch in s:
        if ch == '\n': rows.append([]); c = 0
        elif ch == '\b': c = max(0, c - 1)
        else: rows[-1][c:c+1] = [ch]; c += 1
    return '\n'.join(''.join(r).rstrip() for r in rows)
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
n = len(R); pc.send('/help'); h = pc.expect('\n> '); need(all(c in h for c in ('/apps', '/run', '/drop', '/new', '/model', '/key', '/off', 'Esc', 'Ctrl+Q')) and max(map(len, h.split('\n'))) < 80 and h.count('\n') < 24 and len(R) == n, h); print('ok   /help')
pc.send('/new'); pc.expect('\n> '); pc.ask('fresh', 'echo: fresh'); need(len(R[-1]['messages']) == 1, '/new')

# A goal, not a program: steps, parts, launch, then keep it or not
def results(): return [b for m in R[-1]['messages'] if m['role'] == 'user' for b in m['content'] if b['type'] == 'tool_result']
def raw(s): pc.p.stdin.write(s.encode()); pc.p.stdin.flush()
if ARM:                                              # no rings on ARM yet: faults are caught, not prevented
    mock.NOTEPAD = a64(open('test/notepad-arm.s').read())
    mock.ASM.update(brk=a64('brk #0'), wild=a64('mov x16, #0xffff00000000\nbr x16'), null=a64('mov x0, #0\nldr x0, [x0]\nret'),
                    timer=a64('mov x0, #0x600d\nret'), pixels=a64(open('test/pixels-arm.s').read()))
    RING = (('brk', '(brk)'), ('wild', 'instruction abort'), ('null', 'far=0x0 '), ('timer', 'x0=0x600d'), ('pixels', 'x0=0x600d'))
else:
    sh(f'nasm -f bin -o {T}/notepad.bin test/notepad.asm')
    for name, code in re.findall(r'^;;; (\w+)\n(.*?)(?=^;;;|\Z)', open('test/ring3.asm').read(), re.M | re.S):
        open(f'{T}/r.asm', 'w').write('bits 64\ndefault rel\n' + code); sh(f'nasm -f bin -o {T}/r.bin {T}/r.asm')
        mock.ASM[name] = open(f'{T}/r.bin', 'rb').read().hex(' ')
    mock.NOTEPAD = open(f'{T}/notepad.bin', 'rb').read().hex(' ')
    RING = (('overrun', 'wrote outside its own memory'), ('firmware', 'wrote outside'), ('null', 'cr2=0x0 '), ('secret', 'read memory'),
            ('wild', 'jumped'), ('badstack', 'FAULT'), ('deep', 'FAULT'), ('cli', 'vector=0xd'), ('int3', 'vector=0x3 '),
            ('heap', 'rax=0x600d'), ('pixels', 'rax=0x600d'), ('timer', 'rax=0x600d'), ('ports', 'rax=0x600d'))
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
for g, k in (('spin', 'Ctrl+Q'), ('stuck', 'Ctrl+Q')):
    pc.send(g); pc.expect('force-quits'); time.sleep(1); raw('\x11'); pc.expect('Goal done.'); pc.expect('\n> ')
    need('STOPPED' in results()[-1]['content'], results()[-1]); print(f'ok   Ctrl+Q leaves a {g} app')
pc.send('progress'); pc.expect('41 lines written'); pc.expect('Goal done.'); pc.expect('\n> ')
drawn = re.findall(r'\r *(\d+)  ' + NOP + r' ; line (\d+) says "hi" *(?=\r)', re.sub(r'\x1b\[[0-9;?=]*[A-Za-z]', '', pc.tty))
need(len(drawn) > 30 and all(a == b for a, b in drawn), drawn)
need([m['content'] for m in R[-1]['messages'] if m['role'] == 'assistant'][-1][-1]['input'] == {} and results()[-1]['is_error'], 'bad JSON'); print('ok   progress line; malformed tool input survived')
for name, want in RING:
    pc.send(name); pc.expect('Goal done.'); pc.expect('\n> '); got = results()[-1]['content']
    need(want in got, f'{name}: {got}'); print(f'ok   {"fault caught" if ARM else "ring 3"}: {name}')
pc.send('crashapp'); pc.expect('Goal done.'); pc.expect('\n> '); need(('undefined instruction' if ARM else 'vector=0x6') in results()[-1]['content'], results()[-1]); print('ok   app crash goes back to the model')
mock.REFUSE_WEB = True; n = len(R); out = pc.ask('noweb', 'echo: noweb')
need('carrying on without it' in out and len(R) == n + 2 and [t['name'] for t in R[-1]['tools']] == ['exec', 'part', 'app', 'kept'], out)
mock.REFUSE_WEB = False; print('ok   a key without web tools carries on without them')
pc.send('docs'); pc.expect('Goal done.'); pc.expect('\n> '); need(f'{R0}=0x1 ' in results()[-1]['content'] and 'letter.txt ' in results()[-1]['content'], results()[-1]); print('ok   document services')
pc.off(); need(not mock.errors, mock.errors)

# The machine dies in the middle of a program; the conversation must not
pc = PC(img); pc.expect('model number: ', 120); pc.send('2'); pc.expect('\n> '); pc.send('die'); pc.expect('[testing'); time.sleep(2); pc.off()
pc = PC(img); pc.expect('model number: ', 120); pc.send('2'); pc.expect('(y/n) '); pc.send('y'); pc.expect('Goal done.'); pc.expect('\n> ')
c = [x['content'] for x in results()]; need('CRASH' in c[1] and f'{R0}=0xc' in c[2], c); pc.off()
pc = PC(img); pc.expect('model number: ', 120); pc.send('2'); out = pc.expect('\n> '); need('(y/n)' not in out, 'journal cleared'); pc.off()
need(not mock.errors, mock.errors); print('ok   machine died mid-program; conversation and parts resumed')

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

pc = PC(img); pc.expect('model number: ', 120); need('Paste' not in pc.buf, 'key remembered'); print('ok   second boot remembers the key')
pc.send('1'); pc.expect('SAY what'); pc.expect('\n> '); n = len(R)
pc.send('/apps'); pc.expect('letter'); pc.expect('\n> '); pc.send('/run nope'); pc.expect('no such app'); pc.expect('\n> ')
pc.send('/run letter'); pc.expect('Dear Sam,\nhello'); raw('!\x13'); pc.expect('[saved]'); raw('\x18'); pc.expect('\n> ')
pc.send('/run letter'); pc.expect('hello!'); raw('\x18'); pc.expect('\n> ')
pc.send('/drop'); pc.expect('letter'); pc.expect('\n> '); pc.send('/drop letter'); pc.expect('deleted'); pc.expect('\n> ')
pc.send('/apps'); pc.expect('nothing kept yet'); need(len(R) == n, 'no model needed'); pc.expect('\n> ')
pc.ask('plain', 'echo: plain'); need(R[-1]['model'] == 'model-one' and not mock.errors, mock.errors); print('ok   model without adaptive thinking'); pc.off()
print('ok   kept app runs after a reboot, without the model')
pc = PC(img, '-rtc', 'base=2020-01-01'); out = pc.expect('model number: ', 120); pc.off()   # a firmware clock years behind
need("clock says 20200101" in out and 'not valid yet' not in out, out); print('ok   a clock behind the build date: build date used, connected')
NOSERVER = 'socket,id=n,listen=127.0.0.1:47999'    # a card with no network behind it: DHCP never answers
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
for name, flags, how in (('nocfg2', ' -DNOCFG2', 'its own DHCP'), ('nodhcp', ' -DNOCFG2 -DNODHCP4', 'the default address')):
    pc = PC(build(name, H + flags))                  # as on Apple's firmware: no Ip4Config2
    out = pc.expect('API key: ', 150); pc.send(mock.KEY); pc.expect('model number: '); pc.off()
    need('card 0 is online' in out, f'card online without Ip4Config2:{out}')
    print(f'ok   without Ip4Config2, online and talking to the API through {how}')

# Any other key talks to OpenAI's Responses API: the same conversation on a fresh stick
img = f'{T}/oai.img'; sh(f'rm -f {img}; python3 tools/mkusb.py {T}/mock.x64 {img} {T}/mock.a64'); srv.tripped = srv.dropped = 0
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
need('h"m' in out and re.search(r'\[thinking 1\ds', out) and 'c2ln' not in out and '[' not in screen(out), out); print('ok   OpenAI: tools, results, reasoning summaries')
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
pc = PC(img); pc.expect('model number: ', 120); pc.send('1'); pc.expect('\n> '); pc.send('die'); pc.expect('[testing'); time.sleep(2); pc.off()
pc = PC(img); pc.expect('model number: ', 120); pc.send('1'); pc.expect('(y/n) '); pc.send('y'); pc.expect('Goal done.'); pc.expect('\n> ')
c = [x['content'] for x in results()]; need('CRASH' in c[1] and f'{R0}=0xc' in c[2], c); pc.off()
need(not mock.errors, mock.errors); print('ok   OpenAI: machine died mid-program; conversation resumed'); print('all passed')
