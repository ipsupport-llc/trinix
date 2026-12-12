"""agent's terminal interface against server.py, on either machine."""
import os
import json
import importlib.util
import select
import subprocess
import sys
import time

sys.path.insert(0, os.path.abspath('tests/lib'))
from tuipty import Guest, put

m = sys.argv[1] if len(sys.argv) > 1 else 'trivm'
offline = '--guest' in sys.argv
# under the suite's own name: run-all removes out/test-agent-*.img when
# the trivm suite ends, while rv64agent may still be running
out = f'out/test-{"agent" if m == "trivm" else "rv64agent"}-pty-{m}' + ('-guest' if offline else '') + '-' + str(os.getpid())
os.makedirs(out, exist_ok=True)
for name in ('port', 'cancel-started', 'stream-cancel-started'):
    path = os.path.join(out, name)
    if os.path.exists(path): os.unlink(path)
image = out + '.img'
srv = None if offline else subprocess.Popen([sys.executable, '-I', 'tests/agent/server.py', out])
g = None


def file_ready(name):
    end = time.monotonic() + 30
    path = os.path.join(out, name)
    while time.monotonic() < end:
        if os.path.exists(path) and os.path.getsize(path): return
        if srv.poll() is not None: raise AssertionError('endpoint exited')
        if g: g.pump(.02)                   # keep reading the console meanwhile
        else: select.select([], [], [], .02)
    raise AssertionError('endpoint did not write ' + name)


try:
    if not offline:
        file_ready('port')
    port = '8080' if offline else open(os.path.join(out, 'port')).read()
    env = dict(os.environ, MACHINE=m, TRINIX_NO_TRILM='1')
    subprocess.run(['sh', 'os/mkdisk.sh', image], env=env, check=True, stdout=subprocess.DEVNULL)
    put(image, 'tests/lib/autologin', '/etc/autologin')
    build = 'out/os' if m == 'trivm' else 'out/riscv64'
    x = 'trx' if m == 'trivm' else 'elf'
    put(image, build + '/pkg/agent/agent.' + x, '/tmp/agent')
    if offline:
        put(image, 'tests/agent/fixture.c', '/tmp/fixture.c')
        spec = importlib.util.spec_from_file_location('endpoint', 'tests/agent/server.py')
        endpoint = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(endpoint)
        for n in range(5):
            msg = ({'role': 'assistant', 'content': None,
                    'tool_calls': [endpoint.call(n, *endpoint.STEPS[n])]}
                   if n < 4 else {'role': 'assistant', 'content': 'Готово: hello.c prints a greeting.'})
            path = out + '/reply' + str(n)
            # tfs put decodes host text to trytes on trivm, so keep HTTP
            # payload ASCII with JSON escapes; the socket carries bytes.
            payload = json.dumps({'choices': [{'message': msg}],
                                  'usage': {'prompt_tokens': 2000, 'completion_tokens': 20}}).encode()
            response = b'HTTP/1.1 200 OK\r\nContent-Length: %d\r\nConnection: close\r\n\r\n' % len(payload) + payload
            open(path, 'wb').write(response)
            put(image, path, '/tmp/reply' + str(n))
    g = Guest(m, image, out + '/console.log', network=not offline)
    g.step('', "Type 'help'")
    if offline:
        g.step('cc -o /tmp/fixture /tmp/fixture.c && /tmp/fixture &\r', 'fixture ready')
    host = '127.0.0.1' if offline else '10.0.2.2'
    profiles_json = '{"profile":"default","theme":"dark","profiles":{"default":{"url":"http://' + host + ':' + port + '/v1","model":"tui","context":32768,"key":"stored-secret"},"alt":{"url":"http://' + host + ':' + port + '/echo/v1","model":"echo-model","context":8192}}}'
    g.step("export HOME=/tmp/agent-home; mkdir -p $HOME/.config/agent; printf '%s' '" + profiles_json + "' > $HOME/.config/agent/config.json; chmod 600 $HOME/.config/agent/config.json; echo config-ready\r", '\nconfig-ready')
    g.step(f'mkdir /work; cd /work; before=$(stty -g); /tmp/agent --log /tmp/agent-tui.jsonl -m tui -u http://{host}:{port}/v1; test "$(stty -g)" = "$before"; echo restored=$?\r', 'ready')
    g.step('cancel\r', 'fixture cancel waiting' if offline else r'thinking \d+s')
    if not offline:
        file_ready('cancel-started')
    g.step('\x03', 'Request cancelled')
    g.step('make hello\r', r'Run it\? \[y/n/a\]')
    g.step('y', r'edit src/hello.c')
    g.step('a', 'prints a greeting')
    g.step('\x1b[5~', 'You: cancel')
    g.step('\x1b[6~', 'prints a greeting')
    g.step('\x1b[A', 'make hello')
    g.step('\x15', '> ')
    g.resize(28, 95)
    g.step('', 'ready')
    if not offline:
        # Wrapping by words and markdown as text, at 40 then 80
        # columns with Cyrillic; a folded tool call; the done line.
        # (The same shapes run on the host in logic.py's showcase
        # checks; these need the guest's real terminal.)
        for cols in (40, 80):
            g.resize(24, cols)
            # wait for this pass's own last words ("Done now 40."), then
            # its done line: after a resize the screen is redrawn with the
            # older answers, the last pass's "Done now" among them
            got = g.step(f'showcase {cols}\r', rf'Done now {cols}\.[\s\S]*context \d+% of')
            assert b'**' not in got and b'```' not in got and b'code: c' in got, got[-4000:]
            assert 'привет'.encode() in got and b'edge' in got and b'Plan for today' in got
            assert b'[done:' in got and b'context ' in got
        got = g.step('manylines\r', 'many done')
        assert b'sh i=0' in got and b'more lines' in got and b'"arguments"' not in got
        # a multi-line command at 80 and 200 columns: the header is
        # its first line and (+2 lines); the comment line inside it
        # is in neither the header nor the output, only in /cmd.
        # Each pass waits for its own "heredoc done N", as showcase.
        for cols in (80, 200):
            g.resize(24, cols)
            got = g.step(f'heredoc {cols}\r', rf'heredoc done {cols}[\s\S]*\[done:')   # its summary line comes after it
            assert b'(+2 lines)' in got and '▸ sh echo hd-first'.encode() in got, got[-4000:]
            assert b'hd-first' in got and b'hd-last' in got and b'hd-secret-line' not in got
            assert b'[answer:' not in got and b'[done:' in got
        g.step('/cmd\r', 'hd-secret-line')
        g.resize(28, 95)
        g.step('', 'ready')
    g.step('/theme light\r', 'theme: light')
    if not offline:
        g.step('/model\r', r'3\. tui \*')
        g.step('/model 2\r', 'model: test')
        g.step('/model 99\r', 'model number is out of range')
        g.step(f'/url http://{host}:{port}/missing\r', 'endpoint:')
        g.step('/model\r', 'HTTP 404: no such path /missing/models')
        g.step(f'/url http://{host}:{port}/v1\r', 'endpoint:')
        g.step('/model\r', r'2\. test \*')
    g.step('/model other\r', 'model: other')
    g.step('/model tui\r', 'model: tui')
    if not offline:
        g.step('/ai\r', 'alt')
        assert b'default *' in g.buf
        g.step('/ai alt\r', 'profile: alt')
        g.step('echo task\r', 'echoed')
        # a bracketed paste keeps its lines: the prompt counts them, and
        # Enter sends all three as one task; Alt-Enter adds a line too
        g.step('\x1b[200~paste one\rpaste two\rpaste three\x1b[201~', r'3> paste one')
        g.step('\r', 'echoed 3 lines, the last: paste three')
        g.step('alt one\x1b\ralt two\r', 'echoed 2 lines, the last: alt two')
        g.step('/ai default\r', 'profile: default')
    g.step('/api\r', 'api: chat')
    g.step('/api bad\r', 'api must be chat or responses')
    g.step('/api responses\r', 'api: responses')
    g.step('/api chat\r', 'api: chat')
    g.step('/effort\r', 'effort: unset')
    g.step('/effort bad\r', 'effort must be')
    g.step('/effort low\r', 'effort: low')
    g.step('/effort none\r', 'effort: none')
    # the note, then the status line's short form (drawn after it)
    g.step('/context 1000000\r', r'context: 1000000 tokens[\s\S]*of 1M')
    g.step('/context 8192\r', 'context: 8192 tokens')
    g.step('/save\r', 'Configuration saved')
    g.step('/demo\r', r'A question, as before a tool runs')
    g.step('n', 'the answer was n')
    g.step('/nope\r', 'no such command')
    # Tab: a command as far as the matches agree, the matches listed when
    # several are left, a command's argument (a profile, a theme)
    g.step('/ski\t', r'> /skills ')
    g.step('\x15', '> ')
    g.step('/th\t', r'/theme  /think')
    g.step('\x15', '> ')
    g.step('/ai al\t', r'> /ai alt ')
    g.step('\x15', '> ')
    if not offline:
        # /goal: set, in the status line, work goes on by itself
        # until the model's answer ends with GOAL DONE, then cleared
        # the note, then the status line's field (drawn after it)
        g.step('/goal build the thing\r', r'goal: build the thing[\s\S]*\| goal: build the thing')
        g.step('goalwork\r', 'goal reached')
        g.step('/goal\r', 'goal: none')
    g.step('/sessions\r', r'1\. .* /work .* make hello')
    g.step('/new\r', 'Enter sends')
    g.step('/resume 99\r', 'session number is out of range')
    g.step('/resume 1\r', 'Resumed session')
    assert b'You: make hello' in g.buf
    if not offline:
        # A resume after a profile switch keeps a key: a task under
        # default saves this session with that profile (stored-secret);
        # a new session is then switched to alt, which has no key, and
        # resuming the older session brings default (and its key) back.
        # (Resuming the current session could not show this: /ai
        # switches the current session's profile and the switch is
        # saved with it, as a /model change is. The new session runs
        # no task, so it is never saved and the older one stays the
        # newest saved here for the bare -r runs below.) Model
        # needkey answers 401 without any key at all.
        g.step('/ai default\r', 'profile: default')
        g.step('/model tui\r', 'model: tui')
        g.step('showcase\r', r'Done now[\s\S]*context \d+% of')
        g.step('/new\r', 'Enter sends')
        g.step('/ai alt\r', 'profile: alt')
        g.step('/sessions\r', r'1\. .* /work .* make hello')
        g.step('/resume 1\r', 'Resumed session')
        g.step('/model needkey\r', 'model: needkey')
        g.step('keycheck\r', 'key ok')
        g.step('/model tui\r', 'model: tui')
    if not offline:
        # Escape alone at an empty prompt is harmless; the next command still runs.
        g.pump(.1)                  # let earlier repaint output drain; Escape itself is the event
        g.step('\x1b', '> ')
        g.step('/api\r', 'api: chat')
        # Escape abandons a request that has not answered yet, as Ctrl-C does.
        os.unlink(os.path.join(out, 'cancel-started'))
        g.step('cancel\r', 'Esc stops')
        file_ready('cancel-started')
        g.step('\x1b', 'Request cancelled')
        # Typed but unsubmitted text survives cancellation; Ctrl-U clears it here.
        os.unlink(os.path.join(out, 'cancel-started'))
        g.step('cancel\r', r'thinking \d+s')
        file_ready('cancel-started')
        g.step('partial', 'partial')
        g.step('\x1bxy', 'Request cancelled')
        got = g.step('', 'partialxy')     # Escape does not eat the next typed byte
        os.write(g.fd, b'\x15')
        g.pump(.1)
        # Text typed while the endpoint hangs stays live; Enter queues it.
        os.unlink(os.path.join(out, 'cancel-started'))
        g.step('cancel\r', r'thinking \d+s')
        file_ready('cancel-started')
        g.step('next task\r', 'Queued: next task')
        got = g.step('\x03', 'queued reply')
        g.pump(.1)
        assert b'Request cancelled' in got and b'You: next task' in got
        # Escape and Ctrl-C abandon an actively streaming answer.
        for key in ('\x1b', '\x03'):
            path = os.path.join(out, 'stream-cancel-started')
            if os.path.exists(path): os.unlink(path)
            g.step('stream-cancel\r', 'stream starts')
            file_ready('stream-cancel-started')
            g.step(key, 'Request cancelled')
            g.pump(.1)                  # let the turn finish before typing the next one
        # Escape and Ctrl-C at a confirmation cancel rather than answering n.
        g.step('/auto off\r', 'each tool call asks first')
        for key in ('\x1b', '\x03'):
            g.step('sleep tool\r', r'Run it\? \[y/n/a\]')
            g.step(key, 'Request cancelled')
        # A running sh tool is a process group: stop it and its child.
        g.step('sleep tool\r', r'Run it\? \[y/n/a\]')
        os.write(g.fd, b'y')
        g.pump(.3)                      # the command writes nothing before sleeping
        os.write(g.fd, b'\x1b')
        g.step('', 'Request cancelled')
        g.pump(.1)
        # A shell command past its timeout is killed with its group, with
        # no key pressed; the sleeps=0 check below covers its children too.
        g.step('timeout tool\r', r'Run it\? \[y/n/a\]')
        got = g.step('y', 'timeout status kept')
        assert b'timed out after 2 s' in got
        # PgUp during a stream keeps the reader's place: the next piece
        # redraws the scrolled view, and only PgDn shows the new text.
        for name in ('stream-scroll-started', 'scroll-go', 'scroll-go2'):
            path = os.path.join(out, name)
            if os.path.exists(path): os.unlink(path)
        g.step('stream-scroll\r', 'scroll piece one')
        file_ready('stream-scroll-started')
        # one PgUp shows the screenful above the bottom one (no
        # overlap), so wait for a line from the middle of that
        # screenful, not one near the bottom ('timeout status kept'
        # is a few rows above the end: PgUp hides it)
        g.step('\x1b[5~', 'Queued: next task')
        open(os.path.join(out, 'scroll-go'), 'w').write('go')
        got = g.step('', 'Queued: next task')
        assert b'scroll piece two' not in got
        # PgDn twice: a row that arrived while scrolled leaves one
        # row past a single PgDn, as for a user paging to the end
        g.step('\x1b[6~\x1b[6~', 'scroll piece two')
        open(os.path.join(out, 'scroll-go2'), 'w').write('go')
        g.step('', 'scroll done')
        # A shell command that exits itself still reports its real status.
        g.step('exit tool\r', r'Run it\? \[y/n/a\]')
        got = g.step('y', 'exit status kept')
        assert b'[exit status 7]' in got
        g.step('\x04', 'restored=0\n')
        g.step("n=$(ps | grep 'sleep 30' | grep -v grep | wc -l); echo sleeps=$n\r", r'\nsleeps= *0')
        # The cancelled session reloads; reasoning then streams, folds,
        # toggles and survives a replay without entering the request again.
        g.step(f'/tmp/agent --log /tmp/agent-tui.jsonl -r -m tui -u http://{host}:{port}/v1; test "$(stty -g)" = "$before"; echo restored=$?\r', 'Resumed session')
        g.step('/model think\r', 'model: think')
        # the answer, then its statistics line (drawn after it)
        got = g.step('think\r', r'thought through[\s\S]*tok/s')
        assert b'thinking' in got and b'more lines' in got and b'tok/s' in got
        got = g.step('/think show\r', 'final thought')
        assert b'first thought' in got
        got = g.step('/think hide\r', 'thinking: hide')
        # the echo of the submitted command is drawn before the block hides
        got = g.step('/think fold\r', 'thinking: fold')
        assert b'more lines' in got
        got = g.step('\x14\x14', 'final thought')          # Ctrl-T around fold, hide, show
        assert b'final thought' in got
        g.step('/think hide\r', 'thinking: hide')
        g.step('/save\r', 'Configuration saved')
        g.step('\x04', 'restored=0\n')                        # back to the shell, then replay it
        g.step(f'/tmp/agent -r -m tui -u http://{host}:{port}/v1; test "$(stty -g)" = "$before"; echo restored=$?\r', 'Resumed session')
        got = g.step('/think show\r', 'final thought')
        assert b'thinking' in got
        g.step('/model tui\r', 'model: tui')
        g.step('/think fold\r', 'thinking: fold')
        g.step('/auto on\r', 'tools run without asking')
        g.step('/new\r', 'Enter sends')
        g.step('/api responses\r', 'api: responses')
        g.step('/effort high\r', 'effort: high')
        os.unlink(os.path.join(out, 'cancel-started'))
        g.step('cancel\r', r'thinking \d+s')
        file_ready('cancel-started')
        g.step('\x03', 'Request cancelled')
        g.step('make hello\r', 'prints a greeting')
        g.step('/sessions\r', r'1\. .* /work .* make hello')
        g.step('/clear\r', 'Enter sends')
        g.step('/resume 1\r', 'Resumed session')
    assert b'[context: ' not in g.buf      # the status line has it
    assert b'\x1b[0;7m' in g.buf          # an inverse status line
    g.step(' /zzsecret\r', 'no such command')
    g.step('\x04', 'restored=0\n')
    g.step('grep -q "^make hello$" ~/.local/share/agent/history; a=$?; grep -q zzsecret ~/.local/share/agent/history; b=$?; ls -l ~/.local/share/agent/history | grep "^-rw-------" > /dev/null; echo history-file=$a-space=$b-mode=$?\r', '\nhistory-file=0-space=1-mode=0')
    g.step("cf=~/.config/agent/config.json; grep -q stored-secret $cf; a=$?; grep -q '\"theme\": \"light\"' $cf; b=$?; grep -q '\"context\": 8192' $cf; c=$?; grep -q '\"effort\": \"none\"' $cf; d=$?; grep -q '\"alt\": {' $cf; e=$?; ls -l $cf | grep '^-rw-------' > /dev/null; echo config-json=$a-$b-$c-$d-$e-$?\r", '\nconfig-json=0-0-0-0-0-0')
    g.step("grep -q '\"thinking\": \"hide\"' $cf; echo thinking-saved=$?\r", '\nthinking-saved=0')
    g.step('cat src/hello.c; ./hello; echo result=$?\r', '\nresult=0')
    assert 'hello, trinix: привет'.encode() in g.buf
    assert b'\x1b[?1049l' in g.buf
    # The same replies also check the unchanged task/-y and redirected modes.
    for directory, options in (('plain', '-y make hello'), ('piped', '< /tmp/in')):
        if offline:
            g.step('/tmp/fixture plain &\r', 'fixture ready')
        if directory == 'piped':
            g.step("printf 'make hello\\ny\\na\\n\\n' > /tmp/in; echo input-ready\r", '\ninput-ready')
        mark = len(g.buf)
        g.step(f'mkdir /{directory}; cd /{directory}; /tmp/agent -m tui -u http://{host}:{port}/v1 {options}; echo {directory}-work=$?\r', f'{directory}-work=0\n')
        assert b'\x1b[?1049h' not in g.buf[mark:]
    if offline:
        g.step('/tmp/fixture plain & fixture_pid=$!\r', 'fixture ready')
    g.step(f'mkdir /quit; cd /quit; /tmp/agent -m tui -u http://{host}:{port}/v1; test "$(stty -g)" = "$before"; echo prompt-quit=$?\r', 'ready')
    g.step('\x1b[A', '/resume 1')
    g.step('\x15', '> ')
    g.step('/theme\r', 'theme: dark')
    g.step('ask\r', r'Run it\? \[y/n/a\]')
    g.step('\x04', 'prompt-quit=0\n')
    if offline:
        g.step('kill $fixture_pid; wait $fixture_pid; echo fixture-stopped\r', '\nfixture-stopped')
    if not offline:
        g.step(f'/tmp/agent --log /tmp/agent-tui.jsonl -y -m tui -u http://{host}:{port}/v1 plain-cancel; echo cancelled=$?\r', 'plain-cancel')
        file_ready('plain-cancel-started')
        g.step('\x03', '\ncancelled=5')
        g.step('/tmp/agent -y; echo input-cancelled=$?\r', '> ')
        g.step('\x03', '\ninput-cancelled=5')
    g.step('/tmp/agent -y -u ftp://bad hi; echo plain=$?\r', '\nplain=2')
    g.step('shutdown 0\r', 'trinix: shutdown')
    g.close()
    g = None
    with open(out + '/agent.jsonl', 'w') as f:
        got = subprocess.run(['out/tfs', 'cat', image, '/tmp/agent-tui.jsonl'], stdout=f)
    if got.returncode:
        # written by two agent runs and the system shut down cleanly, yet
        # not on the disk: say what the disk holds (seen on CI's riscv64)
        for args in (['ls', image, '/tmp'], ['fsck', image]):
            r = subprocess.run(['out/tfs', *args], capture_output=True, text=True)
            print(f'tfs {args[0]}:', r.stdout[-2000:], r.stderr[-500:])
        raise AssertionError('/tmp/agent-tui.jsonl is not on the disk after a clean shutdown')
    subprocess.run([sys.executable, '-I', 'tests/agent/logcheck.py', out + '/agent.jsonl', '0', '5'], check=True)
    print(f'ok   agent-pty {m}' + (' guest fixture' if offline else '') + f' (Escape/Ctrl-C cancellation in requests, streams, tools and confirmations, queued input, speed, thinking, sessions, history, resize, /commands; task/-y/pipes plain)')
finally:
    if g: g.close()
    if srv:
        srv.terminate()
        try: srv.wait(timeout=5)
        except subprocess.TimeoutExpired:
            srv.kill()
            srv.wait()
    if os.path.exists(image): os.unlink(image)
