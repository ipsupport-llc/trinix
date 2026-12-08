# agent terminal checks

`sh tests/agent/run.sh` and `sh tests/rv64/agent/run.sh` run the existing
plain interface checks and then pty.py against server.py. Build both
worlds and package mirrors first. Each run creates its own test image;
none uses a working disk. The pty check verifies cancellation while the
endpoint waits for the connection to close, tool confirmations, history,
scrolling, resize and terminal restoration. All waits have deadlines.

For a host sandbox that prohibits listening sockets, run:

    python3 -I tests/agent/pty.py trivm --guest
    python3 -I tests/agent/pty.py riscv64 --guest

This builds fixture.c inside the guest and serves the same tool calls
and closing answer from server.py over loopback. The first connection
waits for cancellation; five subsequent replies exercise the complete
write/read/edit/compile workflow. It is an extra offline check, not a
replacement for the host endpoint and mirror suite.
