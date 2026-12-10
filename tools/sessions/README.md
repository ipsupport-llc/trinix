# tools/sessions: recording agent sessions for training

The host side of recording agent(1) sessions for training a model:
record many sessions of agent(1) doing tasks inside trinix, keep only
the ones whose check passes (the MultiPL-T filter), as training data in
the OpenAI messages format the proxy logged.

- `proxy.py` — the logging endpoint. Listens on 127.0.0.1; the guest
  calls `http://10.0.2.2:PORT/s/<session>/v1/...`. It replaces the
  Authorization header with the real key (OPENAI_API_KEY or a 0600
  --keyfile; never logged, never printed), forwards to --upstream over
  HTTPS, streams the answer back, and appends every request and answer
  to sessions/<session>.jsonl. Bounded: 8 MiB a request, 300 s an
  answer, 16 in flight.
- `runner.py` — one emulator over ssh (dropbear), one jail (`mkjail -n
  sess`, `pkg install agent` once), per task a clean /w/<id> with the
  task's files, `timeout` around `agent -y --log`, then check.sh in the
  same directory. results.txt gets one line per session; the proxy logs
  of passing sessions are copied to kept/<task>/.
- `tasks/` — a directory per task: task.txt (the instruction), files/
  (the starting tree, optional), check.sh (exit 0 when the work is
  right). Three examples: fix and build a C program (c-hello), write a
  Tryton program (tryton-squares), fix a Makefile (makefile-fix).
- `test_proxy.py` — the proxy against a fake upstream, no network:
  `python3 tools/sessions/test_proxy.py`.

A run:

    make toolchain buildkernel buildworld pkgmirror   # needs out/mirror
    OPENAI_API_KEY=... python3 tools/sessions/proxy.py --port 8321 &
    python3 tools/sessions/runner.py --proxy 8321 --out out/session-run \
        --model test

For a dry run without a real endpoint, point --upstream of proxy.py at
tests/agent/server.py's port (it speaks plain HTTP and needs no key,
but the proxy insists on one: any string works as OPENAI_API_KEY).
