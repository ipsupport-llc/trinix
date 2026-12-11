"""Host checks of the agent's own logic, under CPython (as protocol.py):
models lists, the config file against the environment and the flags,
key files readable by others, JSON profiles, URLs, the outcomes of HTTP
errors, bad JSON, a dead network and the rounds limit, saved sessions
and the --log files. They need nothing of trinix, so they run here in
seconds; tests/agent/run.sh keeps in the guest what does (the package,
cc and make, jails, TLS)."""
import json
import os
from pathlib import Path
import select
import socket
import subprocess
import sys
import tempfile
import threading
import time

root = Path(__file__).resolve().parents[2]
fails = 0


def ok(cond, label, detail=""):
    global fails
    if cond:
        print("ok   agent-logic: " + label)
    else:
        print("FAIL agent-logic: " + label + (": " + detail if detail else ""))
        fails += 1


def check():
    with tempfile.TemporaryDirectory(dir=root / 'out', prefix='test-agent-logic-') as temp:
        work = Path(temp)
        server = subprocess.Popen([sys.executable, '-I', str(root / 'tests/agent/server.py'), temp])
        try:
            deadline = time.monotonic() + 20
            while not ((work / 'port').exists() and (work / 'port').read_text().strip()) and time.monotonic() < deadline:
                assert server.poll() is None
                select.select([], [], [], .02)
            P = 'http://127.0.0.1:' + (work / 'port').read_text()
            U = P + '/v1'
            base = dict(os.environ, HOME=temp, OPENAI_API_KEY='AGENT-SECRET-42')
            for name in ('OPENAI_MODEL', 'OPENAI_BASE_URL', 'AGENT_CONTEXT', 'COLUMNS'):
                base.pop(name, None)

            def run(args, env=None, cwd=None, given=''):
                """the agent's exit status and its stdout and stderr together;
                an env value of None removes that variable"""
                merged = dict(base, **(env or {}))
                merged = {k: v for k, v in merged.items() if v is not None}
                p = subprocess.run([sys.executable, str(root / 'tests/ty/pyrun.py'),
                                    str(root / 'pkg/src/agent/agent.ty'), *args], cwd=cwd or temp,
                                   env=merged, input=given, text=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
                return p.returncode, p.stdout

            log = str(work / 'agent.jsonl')
            # the endpoint's answers as outcomes
            rc, out = run(['--log', log, '-y', '-u', U, 'hi'], {'OPENAI_API_KEY': 'wrong'})
            ok(rc == 4 and 'agent: HTTP 401: Incorrect API key provided' in out, "a 401 shows the endpoint's message", out)
            rc, out = run(['-u', 'ftp://x/v1', 'hi'])
            ok(rc == 2 and 'agent: ftp://x/v1: not an http:// or https:// URL' in out, "a URL that is not http(s) is refused", out)
            rc, out = run(['-y', '--log', log, '-u', U, '-m', 'loop', '--rounds', '3', 'go'])
            ok(rc == 3 and out.count('stopped after 3 rounds') == 1, "--rounds sets the limit, status 3", out)
            rc, out = run(['-y', '--log', log, '-u', U, '-m', 'badjson', 'hi'])
            ok(rc == 4, "bad JSON response outcome", out)
            rc, out = run(['-y', '--log', log, '-u', 'http://127.0.0.1:1', '-m', 'test', 'hi'])
            ok(rc == 4, "network outcome", out)
            p = subprocess.run([sys.executable, '-I', str(root / 'tests/agent/logcheck.py'), log, '3', '4'],
                               capture_output=True, text=True)
            ok(p.returncode == 0, "the --log file of those runs", p.stdout + p.stderr)

            # no silent success: stream errors, early ends, empty and cut answers
            rc, out = run(['-y', '-u', U, '-m', 'sseerror', 'hi'])
            ok(rc == 4 and 'stream blew up' in out, "an SSE error event fails the task and says why", out)
            rc, out = run(['-y', '-u', U, '-m', 'earlyend', 'hi'])
            ok(rc == 4 and 'ended before the answer finished' in out, "a stream that ends early fails", out)
            rc, out = run(['-y', '-u', U, '-m', 'empty', 'hi'])
            ok(rc == 4 and 'empty answer with no tool call' in out, "an empty answer with no call is not success", out)
            rc, out = run(['-y', '-u', U, '-m', 'arraycontent', 'hi'])
            ok(rc == 0 and 'array content ok' in out, "array-form content is read as text", out)
            rc, out = run(['-y', '-u', U, '-m', 'lengthcall', 'hi'])
            ok(rc == 0 and 'recovered after length' in out and 'cut off by the output limit' in out
               and not (work / 'cut.txt').exists(),
               "a length stop runs no tools and tells the model to write less", out)
            # a thinking-only answer is no reply: it is said on screen,
            # the model is asked once for the answer, and a second one
            # fails plainly with the exchange taken back out
            for mode in ('thinkonly', 'thinkonlyplain'):
                rc, out = run(['-y', '-u', U, '-m', mode, 'hi'])
                ok(rc == 0 and 'answer after thinking' in out and 'sent only reasoning' in out,
                   mode + ": reasoning with no answer is named and asked again, not silence", out)
            stuck = {'HOME': str(work / 'stuck-home')}
            rc, out = run(['-y', '-u', U, '-m', 'thinkstuck', 'hi'], stuck)
            ok(rc == 4 and 'only reasoning, with no answer and no tool call, twice' in out,
               "reasoning-only twice fails the task and says why, never a silent ready", out)
            rc, out = run(['-r', '-y', 'check', 'now'], stuck)
            ok(rc == 0 and 'clean after failure' in out,
               "after that failure the conversation holds no dangling exchange", out)
            # a reset connection mid-stream: the part on screen is
            # named as a part, the task fails, the session stays usable
            reset = {'HOME': str(work / 'reset-home')}
            rc, out = run(['-y', '-u', U, '-m', 'resetstream', 'hi'], reset)
            ok(rc == 4 and 'partial reply' in out and ('connection was lost while the answer was arriving' in out
               or 'ended before the answer finished' in out or 'ends inside a chunk' in out),
               "a reset mid-stream fails with what happened, not a bare reply", out)
            rc, out = run(['-r', '-y', 'check', 'now'], reset)
            ok(rc == 0 and 'clean after reset' in out,
               "after a reset the conversation holds no dangling exchange", out)

            # survive the network: retries for 5xx, 429 and a closed connection
            before = (work / 'requests').read_text().count(' flaky') if (work / 'requests').exists() else 0
            rc, out = run(['-y', '-u', U, '-m', 'flaky', 'hi'])
            after = (work / 'requests').read_text().count(' flaky')
            ok(rc == 0 and 'flaky ok' in out and after - before == 3 and out.count('retrying in 0 s') == 2,
               "two 503s with Retry-After are retried, the third request succeeds", out)
            before = (work / 'requests').read_text().count(' always429')
            rc, out = run(['-y', '-u', U, '-m', 'always429', 'hi'])
            after = (work / 'requests').read_text().count(' always429')
            ok(rc == 4 and 'HTTP 429' in out and after - before == 4,
               "a 429 that never stops fails after three retries", out)

            def proxy(real_port, closes, seen):
                """close the first `closes` connections at once, relay the next"""
                ls = socket.socket()
                ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                ls.bind(('127.0.0.1', 0))
                ls.listen(5)
                seen['port'] = ls.getsockname()[1]

                def serve():
                    try:
                        for n in range(closes + 1):
                            conn, _ = ls.accept()
                            if n < closes:
                                conn.close()
                                continue
                            up = socket.create_connection(('127.0.0.1', real_port), timeout=30)
                            socks = [conn, up]
                            while True:
                                ready, _, _ = select.select(socks, [], [], 30)
                                if not ready:
                                    break
                                done = False
                                for s in ready:
                                    data = s.recv(65536)
                                    if not data:
                                        done = True
                                        break
                                    (up if s is conn else conn).sendall(data)
                                if done:
                                    break
                            up.close()
                            conn.close()
                    finally:
                        ls.close()

                threading.Thread(target=serve, daemon=True).start()
                return seen['port']

            seen = {}
            pport = proxy(int((work / 'port').read_text()), 2, seen)
            rc, out = run(['-y', '-u', 'http://127.0.0.1:%d/v1' % pport, '-m', 'finish', 'hi'])
            ok(rc == 0 and 'finished with finish' in out and out.count('retrying in') == 2,
               "a connection closed before any answer is retried", out)

            # bound the shell: a per-call timeout and capped head-and-tail output
            rc, out = run(['-y', '-u', U, '-m', 'sleeptool', 'hi'])
            ok(rc == 0 and 'timeout ok' in out, "sh past its timeout is killed and the result says so (124)", out)
            rc, out = run(['-y', '-u', U, '-m', 'bigout', 'hi'])
            ok(rc == 0 and 'big output capped' in out, "huge sh output reaches the model as head and tail, counted", out)

            # the context diet: stubbed writes, capped messages, reasoning echoed
            rc, out = run(['-y', '-c', '3000', '-u', U, '-m', 'bigwrite', 'hi'])
            ok(rc == 0 and 'write stubbed' in out, "an old write's content is stubbed in history", out)
            rc, out = run(['-y', '-u', U, '-m', 'thinktool', 'hi'])
            ok(rc == 0 and 'reasoning echoed' in out, "chat reasoning_content goes back with the assistant message", out)
            rc, out = run(['-y', '-c', '3000', '-u', U, '-m', 'checkcap', 'x' * 30000])
            ok(rc == 0 and 'message capped' in out, "one huge message is capped before it is sent", out)

            # tools that match the model: aliases, read-only sh, closest edit, loops
            rc, out = run(['-y', '-u', U, '-m', 'aliases', 'hi'])
            ok(rc == 0 and 'aliases ok' in out and (work / 'alias.txt').read_text() == 'uno\ntwo\nuno\n',
               "Read/Write/Edit and file_path/old_string/new_string/replace_all work", out)
            rc, out = run(['-u', U, '-m', 'rosh'], given='go\ny\n\n')
            ok(rc == 0 and 'rosh done' in out and (work / 'rosh-made').exists() and out.count('run it?') == 1,
               "a read-only sh runs without asking; a writing one still asks", out)
            rc, out = run(['-y', '-u', U, '-m', 'badedit', 'hi'])
            ok(rc == 0 and 'closest ok' in out and (work / 'close.txt').read_text() == 'alpha\nB\ndelta\n',
               "a failed edit names the closest line", out)
            before = (work / 'requests').read_text().count(' failloop')
            rc, out = run(['-y', '-u', U, '-m', 'failloop', 'hi'])
            after = (work / 'requests').read_text().count(' failloop')
            ok(rc == 3 and 'same failing call repeated 3 times' in out and after - before == 3,
               "the same failing call three times stops the task early", out)

            # execute what the model meant: text calls, object arguments, one nudge
            for mode in ('textcall', 'fencecall', 'xmlcall'):
                rc, out = run(['-y', '-u', U, '-m', mode, 'hi'])
                written = work / (mode + '.txt')
                want = 'via ' + mode + ('' if mode == 'xmlcall' else '\n')   # the XML form's values lose their wrapping newlines
                ok(rc == 0 and mode + ' done' in out and written.exists() and written.read_text() == want,
                   mode + ": a call written as text runs as a tool", out)
            rc, out = run(['-y', '-u', U, '-m', 'objargs', 'hi'])
            ok(rc == 0 and 'object args done' in out and (work / 'objargs.txt').read_text() == 'object args\n',
               "object-form arguments run", out)
            rc, out = run(['-y', '-u', U, '-m', 'announce', 'hi'])
            ok(rc == 0 and 'announce done' in out and (work / 'announce.txt').read_text() == 'nudged\n',
               "announcing an action with no call gets one nudge, then the call runs", out)
            rc, out = run(['-y', '-u', U, '-m', 'sampling', 'hi'])
            sampling = [json.loads(line) for line in (work / 'sampling').read_text().splitlines()]
            ok(rc == 0 and sampling[-1] == {"temperature": 0.2, "max_tokens": 8192, "max_output_tokens": None},
               "the default temperature and output cap are sent", out + str(sampling))
            shome2 = work / 'sampling-home'
            scfg = shome2 / '.config/agent/config.json'
            scfg.parent.mkdir(parents=True)
            scfg.write_text(json.dumps({"profile": "s", "profiles": {"s": {"url": U, "model": "sampling",
                                                                           "temperature": 0.7, "max_tokens": 1234}}}))
            scfg.chmod(0o600)
            rc, out = run(['-y', 'hi'], {'HOME': str(shome2), 'OPENAI_API_KEY': ''})
            sampling = [json.loads(line) for line in (work / 'sampling').read_text().splitlines()]
            ok(rc == 0 and sampling[-1]["temperature"] == 0.7 and sampling[-1]["max_tokens"] == 1234,
               "a profile's temperature and max_tokens are sent", out + str(sampling))
            scfg.write_text(json.dumps({"profile": "s", "profiles": {"s": {"url": U, "model": "sampling", "temperature": 9}}}))
            rc, out = run(['-y', 'hi'], {'HOME': str(shome2), 'OPENAI_API_KEY': ''})
            ok(rc == 2 and 'temperature must be a number from 0 to 2' in out, "a bad temperature is refused", out)

            # unrepresentable text in a write or edit is warned about, counted
            rc, out = run(['-y', '-u', U, '-m', 'cjk', 'hi'])
            ok(rc == 0 and 'cjk warned' in out and (work / 'cjk.txt').read_text() == '?? ?? ??? ? привет\n',
               "CJK and emoji in a write and an edit warn with their count, and the file keeps '?'", out)
            # on screen and in the log the same characters are named
            elog = str(work / 'emoji.jsonl')
            rc, out = run(['-y', '--log', elog, '-u', U, '-m', 'emoji', 'hi'])
            ok(rc == 0 and 'Привет! [U+1F642] готово' in out and 'Привет! ?' not in out
               and '[U+1F642]' in (work / 'emoji.jsonl').read_text(),
               "an emoji in the answer shows as [U+1F642] on screen and in the --log, not '?'", out)
            rc, out = run(['-y', '-u', U, '-m', 'emojiesc', 'hi'])
            ok(rc == 0 and 'hi [U+1F642] ok' in out,
               "a \\u surrogate pair shows as its own code point's name", out)

            # the plain display: wrapped by words at the terminal
            # width, markdown as text, a waiting line, a clear end
            for cols in ('40', '80'):
                rc, out = run(['-y', '-u', U, '-m', 'showcase', 'hi'], {'COLUMNS': cols})
                lines = out.splitlines()
                ok(rc == 0 and max(len(line) for line in lines) <= int(cols)
                   and 'without losing a single word at the' in ' '.join(lines)
                   and 'edge.' in out and 'привет мир' in ' '.join(lines),
                   "at COLUMNS=" + cols + " every line fits and no word is cut at the edge (Cyrillic counted)", out)
                ok('Plan for today' in out and '**' not in out and '`' not in out and '```' not in out
                   and 'build it well' in ' '.join(lines) and 'code: c' in out
                   and 'int main(void)' in out and '  - first thing' in out and '[U+1F642]' in out,
                   "at COLUMNS=" + cols + " markdown shows as text: heading, bold, code block, list", out)
                ok('waiting for showcase' in out and '[done: 1 round' in ' '.join(lines) and '; context ' in out,
                   "at COLUMNS=" + cols + " the wait and the end of the answer are said", out)
            # one header line per tool call, its JSON nowhere on screen
            rc, out = run(['-y', '-u', U, '-m', 'aliases', 'hi'])
            ok(rc == 0 and '▸ write alias.txt: 4 lines' in out and '▸ edit alias.txt +1 -1' in out
               and '▸ read alias.txt 1-200' in out and '"arguments"' not in out and '"file_path"' not in out,
               "tool calls show one header line each, with no JSON on screen", out)

            # a multi-line command: its first line and (+N lines), never
            # folded into one long line; no per-answer statistics line
            rc, out = run(['-y', '-u', U, '-m', 'heredoc', 'hi'])
            ok(rc == 0 and "▸ sh cat > hd.txt <<'EOF' (+4 lines)" in out.splitlines()
               and 'EOF cat hd.txt' not in out and '[answer:' not in out
               and out.count('[done:') == 1 and ' tok at ' in out and 'tok/s;' in out
               and (work / 'hd.txt').read_text() == 'first body\nsecond body\n',
               "a heredoc shows its first line and (+4 lines); one done line ends the task", out)
            # an edit both ways past the fold: added lines are seen
            rc, out = run(['-y', '-u', U, '-m', 'bigedit', 'hi'])
            ok(rc == 0 and '▸ edit big.txt +8 -8' in out and '  - old1' in out and '  - old6' in out
               and '  + new1' in out and '  + new6' in out and out.count('... (2 more lines)') == 2
               and '  - old8' not in out and '  + new8' not in out,
               "an edit shows +added -removed and the changed lines both ways, folded", out)

            # /goal: set, shown, cleared; the model gets it with the
            # system prompt and a task goes on by itself until the
            # model ends with GOAL DONE, which clears the goal
            ghome = work / 'goal-home'
            rc, out = run(['-u', U, '-m', 'goaldone'], {'HOME': str(ghome)},
                          given='/goal GOAL-MARKER\n/goal\n/goal off\n/goal\n\n')
            ok(rc == 0 and 'goal: GOAL-MARKER' in out and 'goal: off' in out and 'goal: none' in out,
               "/goal sets, shows and clears a standing goal", out)
            ghome = work / 'goal-work'
            rc, out = run(['-u', U, '-m', 'goaldone'], {'HOME': str(ghome)},
                          given='/goal GOAL-MARKER\nstart\n\n')
            gsaved = sorted((ghome / '.local/share/agent/sessions').glob('*.json'))
            ok(rc == 0 and 'goal step one' in out and 'continuing toward the goal (1 of 10)' in out
               and 'goal work finished' in out and 'agent: goal reached' in out and 'no goal seen' not in out
               and '[done: 2 rounds' in out and json.loads(gsaved[-1].read_text()).get('goal') == '',
               "a goal goes with each request and work continues until GOAL DONE", out)
            # a model that never says it stops at the profile's limit
            nhome = work / 'goal-never'
            ncfg = nhome / '.config/agent/config.json'
            ncfg.parent.mkdir(parents=True)
            ncfg.write_text(json.dumps({"profile": "g", "profiles": {"g": {"url": U, "model": "goalnever",
                                                                           "goal_rounds": 2}}}))
            ncfg.chmod(0o600)
            rc, out = run([], {'HOME': str(nhome), 'OPENAI_API_KEY': ''},
                          given='/goal GOAL-MARKER\nstart\n\n')
            ok(rc == 3 and out.count('still working on goal') == 3
               and 'goal not reached after 2 continuations' in out,
               "goal_rounds stops a model that never says GOAL DONE, and says so", out)
            ncfg.write_text(json.dumps({"profile": "g", "profiles": {"g": {"url": U, "model": "goalnever",
                                                                           "goal_rounds": 0}}}))
            rc, out = run(['-y', 'hi'], {'HOME': str(nhome), 'OPENAI_API_KEY': ''})
            ok(rc == 2 and 'goal_rounds must be a number, 1 or more' in out,
               "a goal_rounds of 0 is refused, so a goal always stops", out)
            # resume keeps the goal (saved before any task ran)
            rhome = work / 'goal-resume'
            rc, out = run(['-u', U, '-m', 'goaldone'], {'HOME': str(rhome)}, given='/goal GOAL-MARKER\n\n')
            rsid = sorted((rhome / '.local/share/agent/sessions').glob('*.json'))[-1].stem
            rc, out = run(['-r', rsid, '-y', 'start'], {'HOME': str(rhome)})
            ok(rc == 0 and 'goal: GOAL-MARKER' in out and 'agent: goal reached' in out and 'no goal seen' not in out,
               "resume keeps the session's goal", out)

            # a key shorter than 8 characters is not redacted out of words
            rc, out = run(['-y', '-u', U, '-m', 'finish', 'hi'], {'OPENAI_API_KEY': 'k'})
            ok(rc == 0 and 'finished with finish' in out and '[done:' in out and '[redacted]' not in out,
               "a one-character key leaves ordinary text intact", out)

            # models
            rc, out = run(['-u', U, '-m', 'list'])
            ok(rc == 0 and '1. gpt-4.1-mini *' in out and '2. test' in out, "models list, numbered, the current one marked", out)
            rc, out = run(['-u', U, '-m', 'list'], {'OPENAI_API_KEY': 'wrong'})
            ok(rc == 4 and 'HTTP 401' in out, "models failure exits 4", out)

            # the config file, the environment, the flags, unsafe keys
            home = work / 'agent-home'
            cfg = home / '.config/agent/config'
            cfg.parent.mkdir(parents=True)
            cfg.write_text('# settings\nurl ' + U + '\nmodel test\ncontext 4096\nkey wrong\ntheme light\n')
            cfg.chmod(0o600)
            h = {'HOME': str(home), 'OPENAI_API_KEY': ''}
            rc, out = run(['-m', 'list'], h)
            ok(rc == 0 and '2. test *' in out, "config supplies model and URL", out)
            rc, out = run(['-m', 'list'], dict(h, OPENAI_MODEL='tui'))
            ok(rc == 0 and '3. tui *' in out, "environment overrides config", out)
            cfg.chmod(0o644)
            rc, out = run(['-m', 'list'], h)
            ok(rc == 2 and 'refusing key in a file readable by others' in out, "an unsafe key file is refused", out)
            rc, out = run(['-u', U, '-m', 'finish', '-c', '8192', 'hi'], h)
            ok(rc == 2, "an unsafe key cannot be bypassed by flags", out)
            cfg.chmod(0o600)
            rc, out = run(['-u', U, '-m', 'finish', '-c', '8192', 'hi'],
                          dict(h, OPENAI_BASE_URL='http://127.0.0.1:1', OPENAI_MODEL='badjson', AGENT_CONTEXT='10'))
            ok(rc == 0, "the flags override config and environment", out)

            # JSON profiles
            jhome = work / 'jhome'
            jcfg = jhome / '.config/agent/config.json'
            jcfg.parent.mkdir(parents=True)
            jcfg.write_text(json.dumps({"profile": "one", "theme": "light", "profiles": {
                "one": {"url": U, "model": "finish", "context": 8192},
                "two": {"url": P + '/echo/v1', "model": "echo-model", "context": 4096}}}))
            jcfg.chmod(0o600)
            j = {'HOME': str(jhome), 'OPENAI_API_KEY': ''}
            ok(run(['-P', 'one', '-y', 'hi'], j)[0] == 0, "a JSON profile works with -P")
            ok(run(['--profile', 'two', '-y', 'hi'], j)[0] == 0, "--profile switches the endpoint")
            requests = (work / 'requests').read_text() if (work / 'requests').exists() else ''
            ok('/echo/v1/chat/completions echo-model' in requests, "the switch reached /echo/v1 with echo-model")
            ok(run(['-P', 'missing', '-y', 'hi'], j)[0] == 2, "an unknown profile exits 2")
            # skills: the user's and the project's, listed for the model,
            # one run by /NAME ARGS (its instructions and the arguments
            # are the task); the project's wins a name both have
            for where, name, desc in ((jhome / '.config/agent/skills', 'hello', 'greets'),
                                      (jhome / '.config/agent/skills', 'shared', 'the user one'),
                                      (work / '.agent/skills', 'shared', 'the project one')):
                (where / name).mkdir(parents=True, exist_ok=True)
                (where / name / 'SKILL.md').write_text(f'---\nname: {name}\ndescription: {desc}\n---\nSay hello to the arguments.\n')
            rc, out = run(['-P', 'two', '-y', '/hello world'], j)
            ok(rc == 0 and 'echoed 5 lines, the last: Arguments: world (skills: hello, shared)' in out,
               "a skill runs as /NAME ARGS, and the model sees the skills listed", out)
            requests = (work / 'requests').read_text() if (work / 'requests').exists() else ''
            rc, out = run(['-P', 'two', '-y', '/shared'], j)
            ok(rc == 0 and 'echoed 3 lines, the last: Say hello to the arguments.' in out,
               "a skill without arguments: its instructions", out)
            jcfg.write_text('{broken')
            rc, out = run(['-y', 'hi'], j)
            ok(rc == 2 and 'config.json: expected a string at byte 1' in out, "malformed JSON exits 2 and says where", out)
            jcfg.write_text(json.dumps({"profile": "one", "profiles": {"one": {"url": U, "model": "finish", "key": "secret"}}}))
            jcfg.chmod(0o644)
            rc, out = run(['-y', 'hi'], j)
            ok(rc == 2 and 'refusing key in a file readable by others; chmod 600 ~/.config/agent/config.json' in ' '.join(out.split()),
               "a world-readable JSON key is refused, saying chmod 600", out)

            # a resume never empties the key: endpoint model needkey
            # answers 401 "missing API key" without an Authorization
            # header and records the header it saw, so each path below
            # proves which key a resumed request carried. Sessions
            # hold no key (checked with the saved sessions below too).
            def last_auth():
                f = work / 'needkey-auth'
                return f.read_text().splitlines()[-1] if f.exists() and f.read_text() else ''

            def keyhome(name, cfg):
                hdir = work / name
                c = hdir / '.config/agent/config.json'
                c.parent.mkdir(parents=True)
                c.write_text(json.dumps(cfg))
                c.chmod(0o600)
                return hdir, c

            def only_sid(hdir):
                return sorted((hdir / '.local/share/agent/sessions').glob('*.json'))[-1].stem

            # the owner's case: the key is in the environment only and
            # the session's profile (still in the config) has none;
            # agent -r, -r ID and -r N all keep the environment's key
            h1, c1 = keyhome('keyhome1', {"profile": "p", "profiles": {"p": {"url": U, "model": "needkey", "context": 8192}}})
            e1 = {'HOME': str(h1), 'OPENAI_API_KEY': 'ENV-KEY-1'}
            rc, out = run(['-y', 'first'], e1)
            ok(rc == 0 and 'key ok' in out and last_auth() == 'Bearer ENV-KEY-1', "needkey: the first run sends the environment key", out)
            sid1 = only_sid(h1)
            for form, rargs in (("by id", ['-r', sid1]), ("bare", ['-r']), ("by number", ['-r', '1'])):
                rc, out = run(rargs + ['-y', 'again'], e1)
                ok(rc == 0 and 'key ok' in out and last_auth() == 'Bearer ENV-KEY-1',
                   "resume " + form + " keeps the environment key the saved profile lacks", out)
            # a profile chosen with -P is the running key when the
            # saved profile and the environment have none
            c1.write_text(json.dumps({"profile": "p", "profiles": {
                "p": {"url": U, "model": "needkey", "context": 8192},
                "other": {"url": U, "model": "needkey", "context": 8192, "key": "OTHER-KEY-1"}}}))
            rc, out = run(['-P', 'other', '-r', sid1, '-y', 'again'], {'HOME': str(h1), 'OPENAI_API_KEY': None})
            ok(rc == 0 and 'key ok' in out and last_auth() == 'Bearer OTHER-KEY-1',
               "resume after -P keeps that profile's key when the saved profile has none", out)
            # the saved profile is gone from the config: the key of
            # the profile the agent now starts with is kept
            c1.write_text(json.dumps({"profile": "other", "profiles": {
                "other": {"url": U, "model": "needkey", "context": 8192, "key": "OTHER-KEY-1"}}}))
            rc, out = run(['-r', sid1, '-y', 'again'], {'HOME': str(h1), 'OPENAI_API_KEY': None})
            ok(rc == 0 and 'key ok' in out and last_auth() == 'Bearer OTHER-KEY-1',
               "resume with the saved profile deleted keeps the running profile's key", out)
            ok(not any('ENV-KEY-1' in f.read_text() or 'OTHER-KEY-1' in f.read_text()
                       for f in (h1 / '.local/share/agent/sessions').glob('*.json')),
               "no key of any of those paths is written into the session")
            # the key is in the session's own profile in config.json,
            # nothing in the environment
            h2, c2 = keyhome('keyhome2', {"profile": "p", "profiles": {
                "p": {"url": U, "model": "needkey", "context": 8192, "key": "PROFILE-KEY-1"}}})
            e2 = {'HOME': str(h2), 'OPENAI_API_KEY': None}
            rc, out = run(['-y', 'first'], e2)
            ok(rc == 0 and last_auth() == 'Bearer PROFILE-KEY-1', "needkey: the profile key is sent", out)
            sid2 = only_sid(h2)
            rc, out = run(['-r', sid2, '-y', 'again'], e2)
            ok(rc == 0 and 'key ok' in out and last_auth() == 'Bearer PROFILE-KEY-1',
               "resume sends the saved profile's key from config.json", out)
            rc, out = run(['-r', sid2, '-y', 'again'], dict(e2, OPENAI_API_KEY='ENV-KEY-2'))
            ok(rc == 0 and last_auth() == 'Bearer ENV-KEY-2',
               "on resume the environment still wins over the profile, as at startup", out)
            # the key is in the old config file (profile default)
            h3 = work / 'keyhome3'
            oc = h3 / '.config/agent/config'
            oc.parent.mkdir(parents=True)
            oc.write_text('url ' + U + '\nmodel needkey\nkey OLD-KEY-1\n')
            oc.chmod(0o600)
            e3 = {'HOME': str(h3), 'OPENAI_API_KEY': None}
            rc, out = run(['-y', 'first'], e3)
            ok(rc == 0 and last_auth() == 'Bearer OLD-KEY-1', "needkey: the old config's key is sent", out)
            rc, out = run(['-r', only_sid(h3), '-y', 'again'], e3)
            ok(rc == 0 and 'key ok' in out and last_auth() == 'Bearer OLD-KEY-1',
               "resume sends the old config's key", out)
            # no key anywhere: the 401 says so and says where to put one
            rc, out = run(['-y', '-u', U, '-m', 'needkey', 'hi'], {'OPENAI_API_KEY': None})
            ok(rc == 4 and 'HTTP 401: missing API key' in out and 'no API key is set' in out,
               "a 401 with no key anywhere names the cause", out)

            # saved sessions (protocol.py: saving, resuming, redaction)
            shome = work / 'session-home'
            s = {'HOME': str(shome), 'OPENAI_API_KEY': 'SESSION-SECRET'}
            sd = shome / '.local/share/agent/sessions'
            w1 = work / 'session-work'
            w1.mkdir()
            ok(run(['-y', '-m', 'session', '-u', U, 'remember', 'SESSION-MARKER'], s, w1)[0] == 0, "session save")
            sid = sorted(sd.glob('*.json'))[0].stem
            ok(run(['-r', sid, '-y', 'recall'], s, w1)[0] == 0, "explicit resume by id")
            ok(all((f.stat().st_mode & 0o777) == 0o600 for f in sd.glob('*.json')), "session files are mode 600")
            ok(not any('SESSION-SECRET' in f.read_text() for f in sd.glob('*.json')), "a session has no key")
            w2 = work / 'session-empty'
            w2.mkdir()
            rc, out = run(['-r', '-y', 'hi'], s, w2)
            ok(rc == 0 and 'No session was started in this directory; resuming the latest, started in ' + str(w1) in ' '.join(out.split()),
               "no session here: the latest one, and where", out)
            sample = sorted(sd.glob('*.json'))[0]
            for i in range(1, 102):
                (sd / ('%010d-%032d.json' % (i, i))).write_text(sample.read_text())
            run(['-y', '-m', 'finish', '-u', U, 'hi'], s, w1)
            ok(len(list(sd.glob('*.json'))) == 100, "at most 100 sessions are kept", str(len(list(sd.glob('*.json')))))

            # Responses with --log
            rlog = str(work / 'responses.jsonl')
            w3 = work / 'responses'
            w3.mkdir()
            rc, out = run(['-y', '-a', 'responses', '-e', 'high', '-m', 'reasoner', '-u', U, '--log', rlog, 'go'], cwd=w3)
            p = subprocess.run([sys.executable, '-I', str(root / 'tests/agent/logcheck.py'), rlog, '0'],
                               capture_output=True, text=True)
            ok(rc == 0 and p.returncode == 0, "the --log file of a Responses run", out + p.stdout + p.stderr)
        finally:
            server.terminate()
            try:
                server.wait(timeout=5)
            except subprocess.TimeoutExpired:
                server.kill()
                server.wait(timeout=5)
    return fails


if __name__ == '__main__':
    sys.exit(1 if check() else 0)
