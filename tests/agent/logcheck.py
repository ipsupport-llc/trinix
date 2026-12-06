import json
import sys

raw = open(sys.argv[1]).read()
assert 'AGENT-SECRET-42' not in raw
rows = [json.loads(line) for line in raw.splitlines()]
assert rows
sessions = set()
outcomes = set()
for row in rows:
    assert set(row) == {'session', 'timestamp', 'event', 'data', 'status'}, row
    assert len(row['session']) == 32
    assert isinstance(row['timestamp'], int) and row['timestamp'] > 0
    sessions.add(row['session'])
    kind = row['event']
    assert kind in ('request', 'answer', 'tool', 'outcome', 'speed'), row
    if kind == 'request' and row['data']:
        request = json.loads(row['data'])
        assert 'model' in request and ('messages' in request or ('input' in request and 'instructions' in request))
        assert 'key' not in request and 'Authorization' not in request
    if kind == 'tool':
        tool = json.loads(row['data'])
        assert set(tool) == {'id', 'name', 'arguments', 'result'}
        assert isinstance(row['status'], int)
        if tool['name'] == 'sh':
            assert f"[exit status {row['status']}]" in tool['result']
    if kind == 'speed':
        data = json.loads(row['data'])
        assert data and isinstance(data['tokens'], int) and data['tokens'] >= 0, row
        assert isinstance(data['milliseconds'], int) and data['milliseconds'] > 0, row
        assert isinstance(data['estimated'], bool), row
        assert isinstance(data['tokens_per_second'], int) and data['tokens_per_second'] >= 0, row
    if kind == 'outcome':
        assert row['data'] in ('finished', 'rounds_limit', 'endpoint_failed', 'cancelled')
        outcomes.add(row['status'])
assert set(map(int, sys.argv[2:])) <= outcomes, outcomes
assert any(r['event'] == 'request' for r in rows)
assert any(r['event'] == 'answer' for r in rows)
assert any(r['event'] == 'tool' for r in rows)
print(f'ok   agent log: {len(rows)} JSON lines, {len(sessions)} sessions, outcomes {sorted(outcomes)}')
