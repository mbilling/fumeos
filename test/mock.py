"""A stand-in for the Messages API and, for other keys, OpenAI's Responses API: checks what fumeos
sends, streams back scripted replies. Responses requests are recorded in the Messages shape, so the
same checks in run.py read both."""
import http.server, json, os, re, socket, ssl, threading, time
SLOW = 4                                    # seconds a 'slow' answer keeps quiet, twice: the timer must count

KEY = 'sk-ant-test-0123456789abcdefghijklmnopqrstuvwxyz'
OKEY = 'sk-proj-test-0123456789abcdefghijklmnopqrstuvwxyz'
OMODELS = ['tts-1', 'gpt-6.2-astra', 'gpt-6.3-astra-healthcare', 'gpt-4o', 'gpt-5.5-2026-04-23', 'gpt-5-search-api',
           'gpt-6.3-astra', 'gpt-5.4-mini', 'chat-latest']
PROGRAMS = {
    'screen': ("53 4883EC20 488B4A40 488D15 %msg ; a comment: \"quoted\"\nFF5108 4883C420 5B C3\n"
               ":msg 'HELLO-FROM-MODEL-CODE' 0D00 0A00 0000", None),
    # rdi=out; copy a string through a short loop, return 0x2a
    'output': ('488D35 %s\n:l 8A06 418800 49FFC0 48FFC6 84C0 75 !l\nB82A000000 C3\n:s "abc\\xyz" 00', None),
    'fault': ("B878563412 ; mov eax,0x12345678\n31C9 48F7F1 ; div by zero\nC3", None),
    'pagefault': ("48B80000000000FFFF7F ; non-canonical\n8B00 C3", None),
    'loop': (":l EB !l", 2),
    # a firmware call that does not come back in time: Stall for 71 minutes
    'tsc': ("0F31 C3 ; rdtsc; ret", None),
    # the cores service: every other core adds 1 to a counter; returns service result << 8 | counter (QEMU: 4 cores)
    'mpcount': ("534883ec20488d0d1a000000488d151700000041ff5238c1e0080b050a0000004883c4205bc3f0ff01c300000000", None),
    # the cores service 20 times in a row (Apple's Wi-Fi died of that): -> runs << 8 | the counter, 60 each
    'mploop': ("53 56 4883EC28 4C89D3 31F6 C744242014000000 :l 488D0D%proc 488D15%cnt FF5338 01C6 FF4C2420 75!l "
               "89F0 C1E008 0B05%cnt 4883C428 5E 5B C3 :proc F0FF01 C3 :cnt 00000000", None),
    # /test's programs, taken from src/join.inc, with short counts
    **{f'wt{i}': (prog, None) for i, prog in enumerate(
        [''.join(re.findall(r'"([^"]*)"', blk)).replace('BEB0040000', 'BE0A000000').replace('BED0070000', 'BE05000000').replace('BE60EA0000', 'BE0A000000')
         for blk in re.findall(r'wt_p\d: (db .*?,0)\n', open('src/join.inc').read(), re.S)], 1)},
    # firmware calls in a loop that never ends: Stall 50 ms, again and again
    'stalls': ("4889D3 4883EC28 :l B950C30000 488B4360 FF90F8000000 EB !l", 2),
    # code in memory the firmware typed as data, as Apple's boot services are: AllocatePool, put a ret there, call it
    'poolcall': ("53 4883EC30 488B4260 B902000000 BA10000000 4C8D442428 FF5040 488B442428 C600C3 FFD0 B82A000000 4883C430 5B C3", None),
    'fwhang': ("4883EC28 488B4260 B9FFFFFFFF FF90F8000000 4883C428 C3", 2),
    'badhex': ("90 90 zz C3", None),
    # the same, in assembly; the example is the one in the model's own instructions
    'example': (open('src/prompt.txt').read().split('Example: print a line, wait for a key, return it\n')[1].split('\n\n')[0], None),
    'badasm': ("asm\n  mov eax,1\n  mov eax,rbx ; no\n  ret", None),
    'badlabel': ("asm\n  call nowhere\n  ret", None),
    'noasm': ("  mov eax,1\n  ret", None),
    'nolabel': ("E8 %nowhere C3", None),
    # the sound service where there is no sound: a question, samples, and samples that are not the program's -> how many said -1
    'nosound': ("asm\n  push rbx\n  push rsi\n  sub rsp,40\n  mov rbx,r10\n  xor esi,esi\n  xor ecx,ecx\n  xor edx,edx\n  call .one\n  lea rcx,[pcm]\n  mov edx,256\n  call .one\n"
                "  mov ecx,4096\n  mov edx,256\n  call .one\n  mov eax,esi\n  add rsp,40\n  pop rsi\n  pop rbx\n  ret\n.one:\n  sub rsp,40\n  call [rbx+0xA0]\n  add rsp,40\n  cmp rax,-1\n  jne .r\n  inc esi\n.r: ret\nsection .data\npcm: times 512 dw 7", None),
    # fumeos copies itself: AllocatePool, image(buffer, room), install(buffer, length) -> the length
    'selfcopy': ("53415441554883ec304c89d3488b4260b902000000ba000040004c8d442420ff50404c8b6424204c89e1ba00004000ff53484989c54c89e14c89eaff53504885c0490f44c54883c430415d415c5bc3", None),
}
if os.environ.get('ARCH') == 'arm':                 # the same tests in AArch64 words, labels patched by word@label
    PROGRAMS = {
        'screen': ("A9BF7BFD F9402020 10000001@msg ; a comment: \"quoted\"\nF9400410 D63F0200 A8C17BFD D65F03C0\n"
                   ":msg 'HELLO-FROM-MODEL-CODE' 0D00 0A00 0000", None),
        'output': ('10000001@s\n:l 38401423 38001443 35000003@l\nD2800540 D65F03C0\n:s "abc\\xyz" 00', None),
        'fault': ("D28ACF00 F2A24680 ; x0=0x12345678\n00000000 ; udf\nD65F03C0", None),
        'pagefault': ("D2DFFFE0 ; x0=0xffff00000000\nF9400001 D65F03C0", None),
        'loop': (":l 14000000@l", 2),
        'badhex': ("D503201F zz D65F03C0", None),
        'nolabel': ("94000000@nowhere D65F03C0", None),
        'nofix': ("D503201F@x :x D65F03C0", None),
        'selfcopy': ("A9BD7BFD A90153F3 F90013F5 AA0403F3 F9403029 F9402129 D2800040 D2A00801 9100A3E2 D63F0120 F94017F4 AA1403E0 D2A00801 F9402670 D63F0200 AA0003F5 AA1403E0 AA1503E1 F9402A70 D63F0200 F100001F DA9F02A0 F94013F5 A94153F3 A8C37BFD D65F03C0", None),
        'unal': ('"abc" D65F03C0', None),
        # the example in the model's own instructions, as written there
        'example': (open('src/prompt-arm.txt').read().split('Example: print a line, wait for a key, return it\n')[1].split('\n\n')[0], None),
    }
NOP, RET, LOOP = ('D503201F', 'D65F03C0', ':l 14000000@l') if os.environ.get('ARCH') == 'arm' else ('90', 'C3', ':l EB !l')
RAW = '{"code": "C3", "seconds": }'               # malformed on purpose
ASM = {}                                            # goal -> hex, also from run.py
NOTEPAD = ''                                        # run.py fills this in with assembled hex
# a goal the fake model breaks into steps: each entry is one reply's tool call
def scenario(goal):
    if os.environ.get('ARCH') == 'arm': return scenario_arm(goal)
    if goal == 'write a letter': return [
        ('part', {'name': 'sum', 'code': ':sum 8D0411 C3 ; lea eax,[rcx+rdx]'}),
        ('exec', {'code': 'B905000000 BA07000000 E8 %sum C3 <sum'}),
        ('part', {'name': 'bad', 'code': 'E9 %elsewhere 4'}),
        ('exec', {'code': 'C3 <nosuch'}),
        ('part', {'name': 'pad', 'code': NOTEPAD}),
        ('app', {'code': '; "<sum" stays text in a comment <sum\n<pad'})]
    if goal == 'assembly': return [
        ('part', {'name': 'tab', 'code': '; squares\nasm\ntab: times 4 dq 1<<4\n.end:\ntab_say: db `<none\\n`,0\ntab_sum:\n  lea rsi,[tab]\n  xor eax,eax\n.l: add rax,[rsi]\n  add rsi,8\n  lea rcx,[tab.end]\n  cmp rsi,rcx\n  jb .l\n  jmp tab_done'}),
        ('exec', {'code': 'asm\n  mov rdi,r8\n  lea rsi,[tab_say]\n  mov ecx,7\n  rep movsb\n  jmp tab_sum\ntab_done: ret\n<tab'})]
    if goal == 'progress': return [('exec', {'code': '\n'.join(f'90 ; line {i} says "hi"' for i in range(1, 41)) + '\nC3'}), ('exec', RAW)]
    if goal == 'reuse': return [('kept', {'name': 'letter', 'action': 'source'}), ('kept', {'name': 'letter', 'action': 'run'}),
                                ('kept', {'name': '..', 'action': 'run'}), ('kept', {'name': 'gone', 'action': 'run'})]
    if goal in ASM: return [('exec', {'code': ASM[goal], 'seconds': 5})]
    if goal == 'die': return [('part', {'name': 'sum', 'code': ':sum 8D0411 C3'}), ('exec', {'code': ':l EB !l', 'seconds': 60}),
                              ('exec', {'code': 'B905000000 BA07000000 E8 %sum C3 <sum'})]
    if goal == 'spin': return [('app', {'code': ':l EB !l'})]
    if goal.startswith('launch ') and goal[7:] in ASM: return [('app', {'code': ASM[goal[7:]]})]
    if goal == 'oldapp': return [('app', {'code': 'asm\n  sub rsp,40\n  inc byte [n]\n  lea rcx,[t]\n  call [r10]\n  add rsp,40\n  ret\nn: db 0\nt: db "counted",10,0'})]
    if goal == 'crashapp': return [('app', {'code': '0F0B'})]
    # call print and key forever from inside services: Ctrl+Q must get out of there too
    if goal == 'stuck': return [('app', {'code': '4883EC28 4C89D3 :l 48C7C1FFFFFFFF FF5308 EB !l'})]
    # raw UEFI-free check of list, load of a missing file, and save with a path in the name
    if goal == 'docs': return [('exec', {'code': '''56 53 4883EC28 4C89D3 4C89C6
        4889F1 BA00040000 FF5320 ; list
        488D0D %no 4889F2 41B800010000 FF5310 48FFC0 75 !bad
        488D0D %evil 4889F2 41B801000000 FF5318 48FFC0 75 !bad
        B801000000 EB !out
        :bad 31C0 :out 4883C428 5B 5E C3
        :no "missing.txt" 00 :evil "../fumeos.key" 00'''})]

def scenario_arm(goal):
    if goal == 'write a letter': return [
        ('part', {'name': 'sum', 'code': ':sum 8B010000 D65F03C0 ; add x0,x0,x1'}),
        ('exec', {'code': 'A9BF7BFD D28000A0 D28000E1 94000000@sum A8C17BFD D65F03C0 <sum'}),
        ('part', {'name': 'bad', 'code': '14000000@elsewhere 4'}),
        ('exec', {'code': 'D65F03C0 <nosuch'}),
        ('part', {'name': 'pad', 'code': NOTEPAD}),
        ('app', {'code': '; "<sum" stays text in a comment <sum\n<pad'})]
    if goal == 'progress': return [('exec', {'code': '\n'.join(f'{NOP} ; line {i} says "hi"' for i in range(1, 41)) + '\n' + RET}), ('exec', RAW)]
    if goal == 'reuse': return [('kept', {'name': 'letter', 'action': 'source'}), ('kept', {'name': 'letter', 'action': 'run'}),
                                ('kept', {'name': '..', 'action': 'run'}), ('kept', {'name': 'gone', 'action': 'run'})]
    if goal in ASM: return [('exec', {'code': ASM[goal], 'seconds': 5})]
    if goal == 'die': return [('part', {'name': 'sum', 'code': ':sum 8B010000 D65F03C0'}), ('exec', {'code': LOOP, 'seconds': 60}),
                              ('exec', {'code': 'A9BF7BFD D28000A0 D28000E1 94000000@sum A8C17BFD D65F03C0 <sum'})]
    if goal == 'spin': return [('app', {'code': LOOP})]
    if goal == 'crashapp': return [('app', {'code': '00000000'})]
    if goal == 'stuck': return [('app', {'code': 'AA0403F3 :l 92800000 F9400670 D63F0200 14000000@l'})]
    if goal == 'docs': return [('exec', {'code': '''A9BE7BFD A90153F3 AA0403F3 AA0203F4
        AA1403E0 D2808001 F9401270 D63F0200 ; list
        10000000@no AA1403E1 D2802002 F9400A70 D63F0200 B100041F 54000001@bad
        10000000@evil AA1403E1 D2800022 F9400E70 D63F0200 B100041F 54000001@bad
        D2800020 14000000@out
        :bad D2800000 :out A94153F3 A8C27BFD D65F03C0
        :no "missing.txt" 00 :evil "../fumeos.key" 00'''})]

requests, errors, seen_keys = [], [], []
REFUSE_WEB = False                                  # run.py: the key's organization has web tools off

def check(cond, what):
    if not cond: errors.append(what)

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def chunk(self, b):
        self.wfile.write(b'%x\r\n%s\r\n' % (len(b), b)); self.wfile.flush()
    def start(self, code, ctype):
        self.send_response(code); self.send_header('Content-Type', ctype)
        self.send_header('Transfer-Encoding', 'chunked'); self.end_headers()
    def fail(self, code, msg, ocode=None):
        e = {'message': msg, 'type': 'x', 'param': None, 'code': ocode} if self.oai else {'type': 'x', 'message': msg}
        b = json.dumps({'error': e} if self.oai else {'type': 'error', 'error': e}).encode()
        self.send_response(code); self.send_header('content-length', str(len(b)))
        self.end_headers(); self.wfile.write(b)
    @property
    def oai(self): return 'Authorization' in self.headers
    def authorized(self):
        if not self.oai: return self.headers.get('x-api-key') == KEY
        a = self.headers['Authorization']
        if a == 'Bearer ' + OKEY: return True
        self.fail(401, f'Incorrect API key provided: {a[7:]}. You can find your API key at https://platform.openai.com/account/api-keys.', 'invalid_api_key')

    def do_GET(self):
        if self.path.startswith('/page'):               # what /curl and programs fetch: the key is none of its business
            check(not self.headers.get('x-api-key') and not self.headers.get('Authorization') and 'anthropic-version' not in self.headers, f'API headers sent along: {self.headers}')
            b = f'secure page for {self.headers["Host"]} {self.path}'.encode()
            self.start(200, 'text/plain'); self.chunk(b); return self.chunk(b'')
        seen_keys.append(self.headers.get('Authorization') or self.headers.get('x-api-key'))
        if self.oai:
            if not self.authorized(): return
            check(self.path == '/v1/models' and 'anthropic-version' not in self.headers, f'GET {self.path}')
            b = json.dumps({'object': 'list', 'data': [{'id': m, 'object': 'model', 'created': 1, 'owned_by': 'system'} for m in OMODELS]}).encode()
            self.start(200, 'application/json'); self.chunk(b); return self.chunk(b'')
        if self.headers.get('x-api-key') != KEY: return self.fail(401, 'invalid x-api-key')
        b = json.dumps({'data': [
            {'type': 'model', 'capabilities': {'id': 'decoy', 'x': [1, {'a': ']'}]}, 'id': 'model-one', 'display_name': 'One'},
            {'type': 'model', 'capabilities': {'thinking': {'supported': True, 'types': {'enabled': {'supported': False}, 'adaptive': {'supported': True}}}}, 'id': 'model-two', 'display_name': 'Two "quoted"'}], 'has_more': False}).encode()
        self.start(200, 'application/json')
        for i in range(0, len(b), 37): self.chunk(b[i:i+37])
        self.chunk(b'')

    def do_POST(self):
        raw = self.rfile.read(int(self.headers['Content-Length']))
        try: r = json.loads(raw)
        except Exception as e:
            errors.append(f'bad request JSON: {e}'); return self.fail(400, 'bad json')
        if self.oai:
            if not self.authorized(): return
            check(self.path == '/v1/responses' and 'anthropic-version' not in self.headers, f'POST {self.path}')
            check(r['model'] in ('gpt-6.3-astra', 'gpt-6.2-astra') and r['store'] is False and r['max_output_tokens'] == 64000, 'model/store')
            check(r['reasoning'] == {'summary': 'auto'}, 'reasoning setting')
            check(r.get('include') == ['reasoning.encrypted_content'], 'encrypted reasoning asked for')
            check(all(t['type'] == 'function' and t['strict'] is False and t['parameters']['type'] == 'object' for t in r['tools']), 'function tools')
            r = normalize(r)
        else:
            check(self.path == '/v1/messages' and self.headers.get('anthropic-version') == '2026-10-21', 'version header')
            check(r['model'] in ('model-one', 'model-two'), 'model')
            check(r.get('thinking') == ({'type': 'adaptive', 'display': 'summarized'} if r['model'] == 'model-two' else None), 'thinking setting')
            check(all(t['eager_input_streaming'] for t in r['tools'] if 'input_schema' in t), 'eager')
        requests.append(r)
        check(r['stream'] is True, 'stream')
        names = [t['name'] for t in r['tools']]; client = ['exec', 'part', 'app', 'kept']
        check(names in (client, client + ['web_search', 'web_fetch']) and 'UEFI' in r['system'], f'tools/system: {names}')
        if REFUSE_WEB and 'web_search' in names: return self.fail(400, 'web_search is not enabled for this organization')
        last = r['messages'][-1]; block = last['content'][-1]
        if last['role'] == 'assistant':                 # the continuation of a paused reply
            srv = [b for b in last['content'] if b['type'] == 'server_tool_use']
            check(srv and srv[0]['input'] == {'query': 'UEFI GOP "GUID"'}, f'server tool call kept: {srv}')
            check(any(b['type'] == 'web_search_tool_result' and b['tool_use_id'] == srv[0]['id'] for b in last['content']), 'result kept')
            return self.sse([('text', 'The GUID is 9042A9DE.')], 'end_turn')
        for i, m in enumerate(r['messages']):              # the real APIs refuse a tool call left unanswered
            calls = [b['id'] for b in m['content'] if m['role'] == 'assistant' and b['type'] == 'tool_use']
            after = r['messages'][i + 1]['content'] if i + 1 < len(r['messages']) else []
            check(set(calls) <= {b.get('tool_use_id') for b in after}, f'unanswered tool call {calls}')
        check(last['role'] == 'user', 'last role')
        for m in r['messages']:
            for b in m['content']:
                if b['type'] == 'thinking': check(b == THINK, f'thinking altered: {b}')
        users = [m['content'] for m in r['messages'] if m['role'] == 'user']
        typed = [(i, c[-1]['text']) for i, c in enumerate(users) if c[-1]['type'] == 'text' and not c[-1]['text'].startswith('[Auto')]
        steps = scenario(typed[-1][1])
        if steps:
            n = len([c for c in users[typed[-1][0] + 1:] if c[0]['type'] == 'tool_result'])
            if n == 1 and not self.server.tripped:      # fail once mid-build: overload, then a truncated reply
                self.server.tripped = 1; return self.fail(529, 'overloaded')
            if n == 1 and self.server.tripped == 1:
                self.server.tripped = 2; return self.sse([('call', steps[n])], 'max_tokens')
            if n < len(steps): return self.sse([('text', f'Step {n + 1}.'), ('call', steps[n])], 'tool_use')
            return self.sse([('text', 'Goal done.')], 'end_turn')
        if block['type'] == 'tool_result':
            if block['tool_use_id'].endswith('a') : check(False, 'ids')
            return self.sse([('text', f'result was: {len(last["content"])} block(s). Done.')], 'end_turn')
        t = block['text']
        if t == 'deny': return self.fail(400, 'mock says no')
        if t == 'lookup':                               # a web search the API pauses after
            return self.sse([('text', 'Let me check.'), ('srv', ('web_search', {'query': 'UEFI GOP "GUID"'})),
                             ('raw', {'type': 'web_search_tool_result', 'tool_use_id': f'srvtoolu_{len(requests)}_1',
                                      'content': [{'type': 'web_search_result', 'url': 'https://uefi.org/specs', 'title': 'UEFI "Spec"',
                                                   'encrypted_content': 'ZW5j/+==', 'page_age': None}]})], 'pause_turn')
        if t == 'drop' and not self.server.dropped:     # the line goes dead mid-reply, once
            self.server.dropped = 1; self.start(200, 'text/event-stream')
            self.chunk(b'event: response.created\ndata: {"type":"response.created","response":{"status":"in_progress"}}\n\n' if self.oai else
                       b'event: message_start\ndata: {"type":"message_start","message":{"usage":{}}}\n\n')
            socket.socket.shutdown(self.connection, socket.SHUT_RDWR); return   # no TLS goodbye: a dead line
        if t == 'calllimit': return self.sse([('tool', 'output'), ('text', 'and then it went on and')], 'max_tokens')
        if t == 'refuse': return self.sse([('text', 'partial')], 'refusal')
        if t == 'slow': return self.sse([('text', 'worth the wait')], 'end_turn', slow=True)
        if t == 'both': return self.sse([('tool', 'output'), ('tool', 'badhex')], 'tool_use')
        if t in PROGRAMS: return self.sse([('text', 'Running.'), ('tool', t)], 'tool_use')
        self.sse([('text', 'echo: ' + t + ' ✓')], 'end_turn')

    def sse(self, blocks, stop, slow=False):
        if slow: time.sleep(SLOW)
        if self.oai: return self.osse(blocks, stop, slow)
        self.start(200, 'text/event-stream')
        def ev(d): self.chunk(f'event: {d["type"]}\ndata: {json.dumps(d)}\n\n'.encode())
        ev({'type': 'message_start', 'message': {'id': 'm', 'content': [], 'usage': {}}})
        ev({'type': 'ping'})
        i = 0
        def block(start, deltas):
            nonlocal i
            ev({'type': 'content_block_start', 'index': i, 'content_block': start})
            for d in deltas: ev({'type': 'content_block_delta', 'index': i, 'delta': d})
            ev({'type': 'content_block_stop', 'index': i}); i += 1
        block({'type': 'thinking', 'thinking': '', 'signature': ''},
              [{'type': 'thinking_delta', 'thinking': 'h"m'}, {'type': 'thinking_delta', 'thinking': 'm\n'},
               {'type': 'signature_delta', 'signature': 'c2ln/+=='}])
        if slow: time.sleep(SLOW)
        for n, (k, v) in enumerate(blocks):
            if k == 'text':
                block({'type': 'text', 'text': ''}, [{'type': 'text_delta', 'text': v[j:j+5]} for j in range(0, len(v), 5)])
            elif k == 'srv':                            # a web tool call: streamed like a tool call
                inp = json.dumps(v[1])
                block({'type': 'server_tool_use', 'id': f'srvtoolu_{len(requests)}_{n}', 'name': v[0], 'input': {}},
                      [{'type': 'input_json_delta', 'partial_json': inp[j:j+7]} for j in range(0, len(inp), 7)])
            elif k == 'raw': block(v, [])               # a result block arrives whole
            else:
                name, inp, size = call(k, v)
                block({'type': 'tool_use', 'id': f'toolu_{len(requests)}_{n}', 'name': name, 'input': {}},
                      [{'type': 'input_json_delta', 'partial_json': inp[j:j+size]} for j in range(0, len(inp), size)])
        ev({'type': 'message_delta', 'delta': {'stop_reason': stop, 'stop_sequence': None}, 'usage': {'output_tokens': 1}})
        ev({'type': 'message_stop'}); self.chunk(b'')

    def osse(self, blocks, stop, slow):             # the same reply as Responses API events
        self.start(200, 'text/event-stream')
        seq, out, r = 0, [], len(requests)
        def ev(d):
            nonlocal seq; d['sequence_number'] = seq; seq += 1
            self.chunk(f'event: {d["type"]}\ndata: {json.dumps(d)}\n\n'.encode())
        resp = lambda status, **k: {'id': f'resp_{r}', 'object': 'response', 'status': status, 'model': 'gpt-6.3-astra',
                                    'instructions': 'x' * 5000, 'output': out, 'error': None, **k}
        ev({'type': 'response.created', 'response': resp('in_progress')})
        self.chunk(b': keep-alive\n\n')
        def item(added, deltas, done):
            i = len(out)
            ev({'type': 'response.output_item.added', 'output_index': i, 'item': added})
            for d in deltas: ev({'output_index': i, 'item_id': added['id'], **d})
            SENT[done['id']] = done; out.append(done)
            ev({'type': 'response.output_item.done', 'output_index': i, 'item': done})
        sm = 'h"mm\n'; part = lambda t: {'type': 'summary_text', 'text': t}
        item({'type': 'reasoning', 'id': f'rs_{r}', 'summary': [], 'encrypted_content': 'c2ln/+=='},
             [{'type': 'response.reasoning_summary_part.added', 'summary_index': 0, 'part': part('')},
              {'type': 'response.reasoning_summary_text.delta', 'summary_index': 0, 'delta': 'h"m'},
              {'type': 'response.reasoning_summary_text.delta', 'summary_index': 0, 'delta': 'm\n'},
              {'type': 'response.reasoning_summary_text.done', 'summary_index': 0, 'text': sm},
              {'type': 'response.reasoning_summary_part.done', 'summary_index': 0, 'part': part(sm)}],
             {'type': 'reasoning', 'id': f'rs_{r}', 'summary': [part(sm)], 'encrypted_content': 'c2ln/+=='})
        if slow: time.sleep(SLOW)
        for n, (k, v) in enumerate(blocks):
            if k == 'text':
                if stop == 'refusal': kind, f, p = 'refusal', 'refusal', {'type': 'refusal', 'refusal': v}
                else: kind, f, p = 'output_text', 'text', {'type': 'output_text', 'text': v, 'annotations': [], 'logprobs': []}
                m = {'type': 'message', 'id': f'msg_{r}_{n}', 'role': 'assistant', 'phase': 'final_answer'}
                item({**m, 'status': 'in_progress', 'content': []},
                     [{'type': 'response.content_part.added', 'content_index': 0, 'part': {**p, f: ''}}] +
                     [{'type': f'response.{kind}.delta', 'content_index': 0, 'delta': v[j:j+5]} for j in range(0, len(v), 5)] +
                     [{'type': f'response.{kind}.done', 'content_index': 0, f: v},
                      {'type': 'response.content_part.done', 'content_index': 0, 'part': p}],
                     {**m, 'status': 'completed', 'content': [p]})
            else:
                name, inp, size = call(k, v)
                f = {'type': 'function_call', 'id': f'fc_{r}_{n}', 'call_id': f'call_{r}_{n}', 'name': name}
                cut = stop == 'max_tokens'
                item({**f, 'arguments': '', 'status': 'in_progress'},
                     [{'type': 'response.function_call_arguments.delta', 'delta': inp[j:j+size]} for j in range(0, len(inp), size)] +
                     ([] if cut else [{'type': 'response.function_call_arguments.done', 'arguments': inp}]),
                     {**f, 'arguments': inp, 'status': 'incomplete' if cut else 'completed'})
        if stop == 'max_tokens': ev({'type': 'response.incomplete', 'response': resp('incomplete', incomplete_details={'reason': 'max_output_tokens'})})
        else: ev({'type': 'response.completed', 'response': resp('completed')})
        self.chunk(b'')

def call(k, v):                                     # a scripted tool call -> name, JSON text, delta size
    if k == 'call': name, inp = v
    else:
        code, secs = PROGRAMS[v]; name, inp = 'exec', {'code': code, **({'seconds': secs} if secs else {})}
    inp = inp if isinstance(inp, str) else json.dumps(inp)
    return name, inp, 7 if len(inp) < 2000 else 400

THINK = {'type': 'thinking', 'thinking': 'h"mm\n', 'signature': 'c2ln/+=='}
SENT = {}                                           # output items by id, as streamed: they must come back unchanged

def normalize(o):                                   # a Responses request, in the Messages shape run.py reads
    msgs = []
    for it in o['input']:
        if it.get('role') == 'user':
            check(all(c['type'] == 'input_text' for c in it['content']), f'user item: {it}')
            msgs.append({'role': 'user', 'content': [{'type': 'text', 'text': c['text']} for c in it['content']]})
        elif it.get('type') == 'function_call_output':
            out = it['output']; err = out.startswith('ERROR: ')
            b = {'type': 'tool_result', 'tool_use_id': it['call_id'], 'content': out[7:] if err else out, **({'is_error': True} if err else {})}
            if msgs and msgs[-1]['role'] == 'user' and msgs[-1]['content'][0]['type'] == 'tool_result': msgs[-1]['content'].append(b)
            else: msgs.append({'role': 'user', 'content': [b]})
        else:
            check(SENT.get(it.get('id')) == it, f'output item altered: {it}')
            if it['type'] == 'reasoning': b = THINK
            elif it['type'] == 'message': b = {'type': 'text', 'text': it['content'][0].get('text', '')}
            else:
                try: inp = json.loads(it['arguments'])
                except ValueError: inp = {}
                b = {'type': 'tool_use', 'id': it['call_id'], 'name': it['name'], 'input': inp}
            if msgs and msgs[-1]['role'] == 'assistant': msgs[-1]['content'].append(b)
            else: msgs.append({'role': 'assistant', 'content': [b]})
    return {'model': o['model'], 'stream': o['stream'], 'messages': msgs, 'tools': o['tools'], 'system': o['instructions']}

ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)

class Plain(http.server.BaseHTTPRequestHandler):    # an ordinary web server, for /curl and programs
    def log_message(self, *a): pass
    def do_GET(self):
        check(not self.headers.get('x-api-key') and not self.headers.get('Authorization') and KEY not in str(self.headers), f'key sent in the clear: {self.headers}')
        to = {'/redir': 'https://mock.test:8443/page', '/rel': '/hello', '/round': '/round'}.get(self.path)
        if to: self.send_response(302); self.send_header('Location', to); self.send_header('Content-Length', '0'); return self.end_headers()
        if self.path == '/spaces':                      # as www.dr.dk writes it
            self.wfile.write(b'HTTP/1.1 200 OK\r\nTransfer-Encoding:  chunked\r\n\r\n0004\r\nabcd\r\n3\r\nefg\r\n0\r\n\r\n'); return
        b = {'/hello': b'hello from the plain server\n', '/big': b'0123456789abcdef' * 4096, '/bin': bytes(range(256)) * 8, '/nolen': b'until I hang up',
             '/esc': b'a\x1b[2Jb'}.get(self.path)
        if self.path == '/hello': time.sleep(.2)        # not while the request is still being sent: run.py's control needs that
        self.send_response(200 if b else 404); b = b or b'nothing here'
        if self.path != '/nolen': self.send_header('Content-Length', str(len(b)))
        self.end_headers(); self.wfile.write(b)

def serve_plain(port=8088):
    s = http.server.ThreadingHTTPServer(('127.0.0.1', port), Plain); threading.Thread(target=s.serve_forever, daemon=True).start()

def serve(port=8443):
    s = http.server.ThreadingHTTPServer(('127.0.0.1', port), H)
    s.tripped = s.dropped = 0
    s.handle_error = lambda *a: None               # fumeos hanging up on a bad certificate is the point
    s.socket = ctx.wrap_socket(s.socket, server_side=True, do_handshake_on_connect=False)
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s
