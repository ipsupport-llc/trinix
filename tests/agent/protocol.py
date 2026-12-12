"""Host checks for request schemas and durable conversations."""
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time

root = Path(__file__).resolve().parents[2]


def check():
    with tempfile.TemporaryDirectory(dir=root / 'out', prefix='test-agent-protocol-') as temp:
        work = Path(temp)
        server = subprocess.Popen([sys.executable, '-I', str(root / 'tests/agent/server.py'), temp])
        try:
            deadline = time.monotonic() + 20
            while not ((work / 'port').exists() and (work / 'port').read_text().strip()) and time.monotonic() < deadline:
                assert server.poll() is None
                select.select([], [], [], .02)
            url = 'http://127.0.0.1:' + (work / 'port').read_text() + '/v1'
            env = dict(os.environ, HOME=temp, OPENAI_API_KEY='PROTOCOL-SECRET')
            for name in ('OPENAI_MODEL', 'OPENAI_BASE_URL', 'AGENT_CONTEXT'):
                env.pop(name, None)

            def run(args, expected=0):
                p = subprocess.run([sys.executable, str(root / 'tests/ty/pyrun.py'),
                                    str(root / 'pkg/src/agent/agent.ty'), *args], cwd=temp,
                                   env=env, input='', text=True, capture_output=True, timeout=60)
                assert p.returncode == expected, (args, p.returncode, p.stdout, p.stderr)
                return p.stdout

            for api in ('chat', 'responses'):
                for effort in ('unset', 'none', 'minimal', 'low', 'medium', 'high', 'xhigh'):
                    args = ['-a', api, '-m', 'effort-' + effort, '-u', url, '-y']
                    if effort != 'unset':
                        args += ['-e', effort]
                    assert 'effort checked' in run(args + ['hi'])
                assert 'session saved' in run(['-a', api, '-m', 'session', '-u', url, '-y', 'remember SESSION-MARKER'])
                assert 'session recalled' in run(['-r', '-y', 'recall'])
                sessions = work / '.local/share/agent/sessions'
                files = sorted(sessions.glob('*.json'))
                sid = files[-1].stem
                assert 'session recalled' in run(['-r', sid, '-y', 'recall'])
                for path in files:
                    assert path.stat().st_mode & 0o777 == 0o600
                    data = path.read_text()
                    assert 'PROTOCOL-SECRET' not in data
                    json.loads(data)
            for api in ('chat', 'responses'):
                shown = run(['-a', api, '-m', 'think', '-u', url, '-y', 'think'])
                assert 'thinking' in shown and 'final thought' in shown and 'thought through' in shown, shown
                assert 'tok/s' in shown
                saved = json.loads(sorted((work / '.local/share/agent/sessions').glob('*.json'))[-1].read_text())
                kinds = [row['kind'] for row in saved['messages']]
                assert 'thinking' in kinds
                plain = ''.join(row['value'] for row in saved['messages'] if row['kind'] in ('user', 'tool'))
                assert 'final thought' not in plain
                assistant = ''.join(row['value'] for row in saved['messages'] if row['kind'] == 'assistant')
                if api == 'chat':
                    # chat answers carry reasoning_content back (thinking
                    # models need it for multi-turn tool use)
                    assert '"reasoning_content"' in assistant and 'final thought' in assistant
                else:
                    # Responses replays encrypted items, never the summary text
                    assert 'final thought' not in assistant
            assert '/effort none, or /api responses' in run(['-m', 'reasoner', '-e', 'high', '-u', url, 'hi'], 4)
            assert 'prints a greeting' in run(['-a', 'responses', '-e', 'high', '-m', 'reasoner', '-u', url, '-y', 'go'])
            assert 'prints a greeting' in run(['-r', '-y', 'again'])
            config = work / '.config/agent/config'
            config.parent.mkdir(parents=True)
            config.write_text('url ' + url + '\nmodel effort-high\neffort high\napi responses\n')
            assert 'effort checked' in run(['-y', 'hi'])
            assert 'effort checked' in run(['-a', 'chat', '-e', 'low', '-m', 'effort-low', '-y', 'hi'])
            config.write_text('api invalid\n')
            run(['-y', 'hi'], 2)
            config.unlink()
            for prefix, ctx in (('big', '3000'), ('small', '32768')):
                output = run(['-a', 'responses', '-c', ctx, '-u', url.replace('/v1', '/' + prefix + '/v1'), '-y', 'go'])
                assert 'older output dropped' in output and 'prints a greeting' in output, (prefix, ctx, output)
            run(['-a', 'bad', 'hi'], 2)
            run(['-e', 'bad', 'hi'], 2)
            run(['-r', '../bad', '-y', 'hi'], 2)
            env['OPENAI_API_KEY'] = 'quoted"\\token'
            run(['-m', 'session', '-u', url, '-y', env['OPENAI_API_KEY']])
            saved = json.loads(sorted((work / '.local/share/agent/sessions').glob('*.json'))[-1].read_text())
            user = json.loads(saved['messages'][1]['value'])
            assert user['content'] == '[redacted]', user
            print('ok   agent-protocol (effort values, Responses reasoning/tools/context, session save/resume/privacy)')
        finally:
            server.terminate()
            try:
                server.wait(timeout=5)
            except subprocess.TimeoutExpired:
                server.kill()
                server.wait(timeout=5)


if __name__ == '__main__':
    check()
