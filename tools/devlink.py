#!/usr/bin/env python3
"""The other end of fumeos's dev link: hands a machine running fumeos new builds, and
keeps the logs it sends back.

  devlink.py init ADDRESS [PORT]   make a secret; print what goes in \\fumeos\\dev on the stick
  devlink.py stick VOLUME [BUILD]  write \\fumeos\\dev (and a build to try) onto a mounted stick
  devlink.py push [FILE...]        offer these builds (default build/BOOTX64-marks.EFI)
  devlink.py run LINE              have fumeos type LINE at its prompt, the next time it asks
  devlink.py serve                 answer fumeos; logs go to build/devlink/logs/

Builds and lines are signed with the secret, so nothing else on the network can start
code on the machine; a line is signed together with a number fumeos chose for that ask,
so it cannot be sent again later. Only private network addresses are answered.
"""
import hashlib, hmac, ipaddress, os, shutil, socket, socketserver, struct, sys, time

ROOT = os.environ.get('DEVLINK_DIR') or os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'build', 'devlink'))
CONF = os.path.join(ROOT, 'conf')          # address port secret: the stick's \fumeos\dev
OFFER = os.path.join(ROOT, 'offer')        # X64.efi / A64.efi: what fumeos is offered
LOGS = os.path.join(ROOT, 'logs')
FILES = os.path.join(ROOT, 'files')         # what fumeos sends with /dump
CMDS = os.path.join(OFFER, 'lines')        # lines to type at fumeos's prompt, one each ask
CMD_MAX = 200
ROOM = 0x400000                            # fumeos's UPD_ROOM


def conf():
    try:
        addr, port, secret = open(CONF).read().split()
    except (OSError, ValueError):
        sys.exit('no dev link yet: devlink.py init ADDRESS')
    return addr, int(port), bytes.fromhex(secret)


def mac(key, data):
    return hmac.new(key, hashlib.sha256(data).digest(), hashlib.sha256).digest()


def note(line):
    os.makedirs(LOGS, exist_ok=True)
    line = time.strftime('%Y-%m-%d %H:%M:%S ') + line
    print(line, flush=True)
    with open(os.path.join(LOGS, 'events.txt'), 'a') as f:
        f.write(line + '\n')


class Link(socketserver.BaseRequestHandler):
    def need(self, n):
        b = b''
        while len(b) < n:
            c = self.request.recv(n - len(b))
            if not c:
                raise EOFError
            b += c
        return b

    def handle(self):
        who = self.client_address[0]
        ip = ipaddress.ip_address(who)
        if not (ip.is_private or ip.is_link_local):
            return
        _, _, key = conf()
        self.request.settimeout(60)
        try:
            while True:
                try:
                    op = self.need(4)
                except EOFError:
                    return
                if op == b'LOG ':
                    n, = struct.unpack('<I', self.need(4))
                    m = self.need(32)
                    data = self.need(n)
                    if not hmac.compare_digest(m, mac(key, data)):
                        note(f'{who}: a log with the wrong signature, dropped')
                        self.request.sendall(b'X')
                        return
                    self.keep_log(who, data)
                    self.request.sendall(b'K')
                elif op == b'FILE':
                    n, = struct.unpack('<I', self.need(4))
                    m = self.need(32)
                    name = self.need(32).split(b'\0')[0].decode('ascii', 'replace')
                    if n > 16 << 20:
                        note(f'{who}: a file of {n} bytes, too large')
                        return
                    data = self.need(n)
                    if not hmac.compare_digest(m, mac(key, data)):
                        note(f'{who}: a file with the wrong signature, dropped')
                        self.request.sendall(b'X')
                        return
                    safe = ''.join(c for c in name if c.isalnum() or c in '.-_') or 'file'
                    os.makedirs(FILES, exist_ok=True)
                    with open(os.path.join(FILES, safe), 'wb') as f:
                        f.write(data)
                    note(f'{who}: file {safe}, {n} bytes')
                    self.request.sendall(b'K')
                elif op == b'LINE':
                    nonce = self.need(32)
                    line = None if behind(who) else take_line()   # a line given now would die with the old build
                    if line is None:
                        self.request.sendall(struct.pack('<I', 0))
                    else:
                        self.request.sendall(struct.pack('<I', len(line)) + line_mac(key, nonce, line) + line)
                        note(f'{who}: sent the line {line.decode("utf-8", "replace")!r}')
                elif op == b'NEXT':
                    have = self.need(32)
                    arch = self.need(4).decode('ascii', 'replace').strip()
                    HAS[who] = arch, have
                    path = os.path.join(OFFER, arch + '.efi')
                    try:
                        img = open(path, 'rb').read()
                    except OSError:
                        img = b''
                    if not img or len(img) > ROOM or hashlib.sha256(img).digest() == have:
                        self.request.sendall(struct.pack('<I', 0))
                    else:
                        self.request.sendall(struct.pack('<I', len(img)) + mac(key, img) + img)
                        note(f'{who}: sent build {hashlib.sha256(img).hexdigest()[:12]} ({arch}, {len(img)} bytes)')
                    return
                else:
                    note(f'{who}: unknown request {op!r}')
                    return
        except (EOFError, socket.timeout, ConnectionError) as e:
            note(f'{who}: connection ended early ({e.__class__.__name__})')

    def keep_log(self, who, data):
        os.makedirs(LOGS, exist_ok=True)
        text = data.decode('utf-8', 'replace')
        stamp = time.strftime('%Y-%m-%d %H:%M:%S')
        with open(os.path.join(LOGS, 'fumeos.log'), 'a') as f:
            f.write(f'\n===== {stamp} from {who}, {len(data)} bytes =====\n{text}')
        with open(os.path.join(LOGS, 'latest.txt'), 'w') as f:
            f.write(text)
        note(f'{who}: log, {len(data)} bytes')


def line_mac(key, nonce, line):
    """A line is signed with the number fumeos chose for this ask, so it cannot be sent again."""
    return mac(key, nonce + line)


HAS = {}                                   # machine -> its kind, and the hash of the build it last took


def behind(who):
    """Is a newer build on offer than the one this machine has, as far as we know?"""
    arch, have = HAS.get(who, ('X64', None))
    try:
        return hashlib.sha256(open(os.path.join(OFFER, arch + '.efi'), 'rb').read()).digest() != have
    except OSError:
        return False


def take_line():
    """The first waiting line, taken off the queue; None if there is none."""
    try:
        lines = open(CMDS, 'rb').read().split(b'\n')
    except FileNotFoundError:
        return None
    lines = [l for l in lines if l.strip()]
    if not lines:
        return None
    first, rest = lines[0], lines[1:]
    tmp = CMDS + '.tmp'
    open(tmp, 'wb').write(b''.join(l + b'\n' for l in rest))
    os.replace(tmp, CMDS)
    return first


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main(argv):
    cmd = argv[1] if len(argv) > 1 else 'serve'
    if cmd == 'init':
        if len(argv) < 3:
            sys.exit('devlink.py init ADDRESS [PORT]')
        ipaddress.IPv4Address(argv[2])
        port = int(argv[3]) if len(argv) > 3 else 8765
        os.makedirs(ROOT, exist_ok=True)
        if os.path.exists(CONF):
            _, _, key = conf()          # keep the secret the stick already has
        else:
            key = os.urandom(32)
        fd = os.open(CONF, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        os.write(fd, f'{argv[2]} {port} {key.hex()}\n'.encode())
        os.close(fd)
        print(f'{CONF} written; put it on the stick with: devlink.py stick /Volumes/FUMEOS')
    elif cmd == 'stick':
        if len(argv) < 3 or not os.path.isdir(argv[2]):
            sys.exit('devlink.py stick VOLUME [BUILD] (the stick, mounted)')
        conf()
        d = os.path.join(argv[2], 'fumeos')
        os.makedirs(d, exist_ok=True)
        shutil.copyfile(CONF, os.path.join(d, 'dev'))
        print(f'{d}/dev written')
        if len(argv) > 3:                   # and a build to try at the next start, already offered
            main(['', 'push', argv[3]])
            img = open(argv[3], 'rb').read()
            open(os.path.join(d, 'next.efi'), 'wb').write(img)
            open(os.path.join(d, 'dev.id'), 'wb').write(hashlib.sha256(img).digest())
            for f in ('trial',):
                try:
                    os.remove(os.path.join(d, f))
                except FileNotFoundError:
                    pass
            print(f'{d}/next.efi written: tried at the next start')
    elif cmd == 'push':
        files = argv[2:] or [os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'build', 'BOOTX64-marks.EFI')]
        os.makedirs(OFFER, exist_ok=True)
        for f in files:
            img = open(f, 'rb').read()
            pe = struct.unpack_from('<I', img, 0x3C)[0]
            machine = struct.unpack_from('<H', img, pe + 4)[0]
            arch = {0x8664: 'X64', 0xAA64: 'A64'}.get(machine)
            if img[:2] != b'MZ' or not arch:
                sys.exit(f'{f}: not a UEFI program for x64 or arm64')
            if len(img) > ROOM:
                sys.exit(f'{f}: larger than fumeos takes ({ROOM} bytes)')
            tmp = os.path.join(OFFER, arch + '.tmp')
            open(tmp, 'wb').write(img)
            os.replace(tmp, os.path.join(OFFER, arch + '.efi'))
            note(f'offering {os.path.basename(f)} as {arch}: {hashlib.sha256(img).hexdigest()[:12]}')
    elif cmd == 'run':
        line = ' '.join(argv[2:]).encode()
        if not line.strip() or len(line) > CMD_MAX or b'\n' in line or not line.isascii():
            sys.exit(f'a line of 1 to {CMD_MAX} plain characters, please')
        os.makedirs(OFFER, exist_ok=True)
        with open(CMDS, 'ab') as f:
            f.write(line + b'\n')
        note(f'queued the line {line.decode()!r}')
    elif cmd == 'serve':
        addr, port, _ = conf()
        bind = os.environ.get('DEVLINK_BIND', '0.0.0.0')
        with Server((bind, port), Link) as s:
            note(f'listening on {bind}:{port} (fumeos is told {addr}:{port})')
            s.serve_forever()
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main(sys.argv)
