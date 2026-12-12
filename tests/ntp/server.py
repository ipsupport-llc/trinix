"""Serve a known clock, an invalid reply and a silent endpoint on loopback."""
from contextlib import ExitStack
import selectors
import socket
import struct
import subprocess
import sys
from threading import Event, Thread
import time

# 2040-01-02 00:00:10 UTC, past the NTP era 0 rollover.
STAMP = struct.pack("!II", (2209075210 + 2208988800) % (1 << 32), 0)


def serve(selector, stop):
    deadline = time.monotonic() + 170
    while not stop.is_set() and time.monotonic() < deadline:
        for key, _ in selector.select(timeout=0.2):
            request, peer = key.fileobj.recvfrom(512)
            if len(request) != 48 or request[0] != 0x23 or key.data == "silent":
                continue
            reply = bytearray(48)
            reply[0] = 0x24
            reply[1] = 1
            reply[24:32] = request[40:48]
            reply[32:40] = reply[40:48] = STAMP
            if key.data == "bad":
                reply[24] ^= 1
            key.fileobj.sendto(reply, peer)


def main():
    with ExitStack() as stack:
        selector = stack.enter_context(selectors.DefaultSelector())
        ports = {}
        for name in ("ok", "bad", "silent"):
            sock = stack.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
            sock.bind(("127.0.0.1", 0))
            selector.register(sock, selectors.EVENT_READ, name)
            ports[name] = sock.getsockname()[1]
        stop = Event()
        worker = Thread(target=serve, args=(selector, stop), daemon=True)
        worker.start()
        ok, bad, silent = (ports[k] for k in ("ok", "bad", "silent"))
        script = f"""date 010100001970
su user -c 'ntpdate -q -p {ok} host'; echo "QUERY-$?"
?^host: offset [+][0-9]+[.][0-9]+ s$
?^QUERY-0$
date '+UNSET-%F'
?^UNSET-1970-01-01$
su user -c 'ntpdate -p {ok} host'; echo "USER-STEP-$?"
?^USER-STEP-1$
ntpdate -p {ok} host
?^host: offset .*clock stepped
date '+NETWORK-%F'
?^NETWORK-2040-01-02$
/bin/time ntpdate -q -p {bad} host; echo "BAD-REPLY-$?"
?^ntpdate: host: no usable reply:
?^real [1-9][.][0-9]+$
?^BAD-REPLY-1$
/bin/time ntpdate -q -p {silent} host; echo "SILENT-$?"
?^ntpdate: host: no usable reply:
?^real [1-9][.][0-9]+$
?^SILENT-1$
date 010100001970
echo 'ntpdate_servers="host"' >> /etc/rc.conf
echo 'ntpdate_flags="-p {ok}"' >> /etc/rc.conf
service ntpdate onestart
date '+SERVICE-%F'
?^SERVICE-2040-01-02$
dmesg | grep 'ntpdate: host: offset'
?ntpdate: host: offset .*clock stepped
shutdown 0
"""
        try:
            return subprocess.run(
                [sys.executable, "-I", "tests/lib/drive.py", "-t", "45", "--", *sys.argv[1:]],
                input=script, text=True, check=False
            ).returncode
        finally:
            stop.set()
            worker.join(timeout=1)


if __name__ == "__main__":
    sys.exit(main())
