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
import subprocess
import sys
import tempfile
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
            while not (work / 'port').exists() and time.monotonic() < deadline:
                assert server.poll() is None
                select.select([], [], [], .02)
            P = 'http://127.0.0.1:' + (work / 'port').read_text()
            U = P + '/v1'
            base = dict(os.environ, HOME=temp, OPENAI_API_KEY='AGENT-SECRET-42')
            for name in ('OPENAI_MODEL', 'OPENAI_BASE_URL', 'AGENT_CONTEXT'):
                base.pop(name, None)

            def run(args, env=None, cwd=None):
                """the agent's exit status and its stdout and stderr together"""
                p = subprocess.run([sys.executable, str(root / 'tests/ty/pyrun.py'),
                                    str(root / 'pkg/src/agent/agent.ty'), *args], cwd=cwd or temp,
                                   env=dict(base, **(env or {})), input='', text=True,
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
            jcfg.write_text('{broken')
            rc, out = run(['-y', 'hi'], j)
            ok(rc == 2 and 'config.json: expected a string at byte 1' in out, "malformed JSON exits 2 and says where", out)
            jcfg.write_text(json.dumps({"profile": "one", "profiles": {"one": {"url": U, "model": "finish", "key": "secret"}}}))
            jcfg.chmod(0o644)
            rc, out = run(['-y', 'hi'], j)
            ok(rc == 2 and 'refusing key in a file readable by others; chmod 600 ~/.config/agent/config.json' in out,
               "a world-readable JSON key is refused, saying chmod 600", out)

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
            ok(rc == 0 and 'No session was started in this directory; resuming the latest, started in ' + str(w1) in out,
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
