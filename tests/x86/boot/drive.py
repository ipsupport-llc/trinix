#!/usr/bin/env python3
# drive.py PORT - the console session of tests/x86/boot: connect to
# QEMU's telnet serial port, wait for events (never for time, beyond
# the timeouts), and run a handful of shell commands. QEMU's telnet
# negotiation bytes are dropped as they arrive.
import re
import socket
import sys
import time

port = int(sys.argv[1])
# The port forwarder accepts a connection before QEMU listens and
# closes it at once; reconnect until bytes actually flow.
s = None
first = b""
for _ in range(240):
    try:
        s = socket.create_connection(("127.0.0.1", port), timeout=5)
        s.settimeout(5)
        first = s.recv(4096)
        if first:
            break
        s.close()
        s = None
    except OSError:
        s = None
    time.sleep(1)
if s is None:
    print("FAIL no serial connection")
    sys.exit(1)
s.settimeout(2)

buf = first


def clean(b):
    # telnet IAC sequences: 255 followed by a command byte (and an
    # option byte for WILL/DO), dropped
    out = bytearray()
    i = 0
    while i < len(b):
        if b[i] == 255 and i + 1 < len(b):
            i += 3 if b[i + 1] in (251, 252, 253, 254) else 2
            continue
        out.append(b[i])
        i += 1
    return bytes(out)


def wait(pat, timeout=600):
    global buf
    end = time.time() + timeout
    while time.time() < end:
        if re.search(pat, buf):
            return True
        try:
            d = s.recv(4096)
            if not d:
                break
            buf += clean(d)
        except socket.timeout:
            pass
        except OSError:
            break
    print("FAIL missing:", pat.decode(), flush=True)
    print(buf[-3000:].decode("utf-8", "replace"))
    return False


def pump():
    # One read of whatever the console sent (the socket's timeout
    # bounds it); True when bytes arrived. Without this the echo
    # check in type_line can never see the echo arrive.
    global buf
    try:
        d = s.recv(4096)
    except (socket.timeout, OSError):
        return False
    if not d:
        return False
    buf += clean(d)
    return True


def quiesce():
    # No new console output for two seconds: the shell is at its
    # prompt and the line about to be typed echoes back whole.
    while pump():
        pass

def type_line(text):
    # The UART's FIFO is 16 bytes and an emulated guest drains it
    # slowly, so a burst loses bytes: type at human pace, and check
    # the echo before the newline (Ctrl-U and retype when it differs).
    global buf
    quiesce()
    body = text.rstrip(b"\n")
    for _try in range(6):
        mark = len(clean(buf))
        for ch in body:
            s.sendall(bytes([ch]))
            time.sleep(0.15)
        end = time.time() + 30
        while time.time() < end and body not in clean(buf)[mark:]:
            if not pump():
                time.sleep(0.2)
        if body in clean(buf)[mark:]:
            break
        s.sendall(b"\x15")
        time.sleep(1)
    s.sendall(b"\n")


fail = 0


def expect(pat, what):
    global fail
    if wait(pat):
        print("ok  ", what, flush=True)
    else:
        fail = 1


expect(rb"trinix [0-9.]+ - a Unix-like OS \(x86_64\)", "the banner")
expect(rb"root fs: .* mounted", "the root file system mounts")
expect(rb"login:", "init reaches login")
# A name typed before the tty is read can be dropped on a slow
# machine: type it until the shell answers.
for _try in range(4):
    type_line(b"root\n")
    end = time.time() + 90
    while time.time() < end and not re.search(rb"# ", buf):
        try:
            d = s.recv(4096)
            if not d:
                break
            buf += clean(d)
            if re.search(rb"[Pp]assword:", buf):
                s.sendall(b"\n")
                buf = b""
        except (socket.timeout, OSError):
            pass
    if re.search(rb"# ", buf):
        break
    buf = b""
expect(rb"# ", "a root shell")
buf = b""
type_line(b"echo hello-x86-64\n")
expect(rb"hello-x86-64", "the shell runs echo")
buf = b""
type_line(b"ls /bin\n")
expect(rb"\bsh\b", "ls lists /bin")
buf = b""
# a burst: a 200-character line sent at once while the shell is busy
# (sleep), past the UART's 16-byte FIFO: the kernel's ring keeps it all
type_line(b"sleep 2\n")
long_arg = b"burst-" + b"0123456789" * 19 + b"-end"
s.sendall(b"echo " + long_arg + b" | wc -c\n")
expect(rb"\b201\b", "a 200-character line sent in one burst arrives whole")
buf = b""
type_line(b"echo x86-shell-done\n")
expect(rb"x86-shell-done", "the session completes")
type_line(b"poweroff\n")
print("x86boot drive:", "passed" if not fail else "FAILED")
sys.exit(fail)
