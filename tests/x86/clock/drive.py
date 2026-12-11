#!/usr/bin/env python3
"""drive.py PORT NOW: the x86 clock across reboots, over QEMU's telnet
serial port (QEMU runs without -no-reboot and keeps its RTC between the
guest's boots; its RTC starts at UTC-7 local time). NOW is the host's
UTC time at the start, seconds since 1970.
Boot 1: the clock reads 7 hours behind; rc.conf gets rtc_offset=-0700.
Boot 2: the clock service set kernel.rtc_offset, the time is UTC again;
        date -u sets 2031-06-01 12:00.
Boot 3: the set time lasted the reboot (the kernel wrote the RTC);
        rtc_offset goes from rc.conf.
Boot 4: the RTC holds local time: 05:xx without the offset."""
import re, socket, sys, time
port, now = int(sys.argv[1]), int(sys.argv[2])
fail = 0
s = None
for _ in range(120):
    try:
        s = socket.create_connection(("127.0.0.1", port), timeout=5); break
    except OSError: time.sleep(1)
s.settimeout(1)
buf = b""
def clean(b):
    out = bytearray(); i = 0
    while i < len(b):
        if b[i] == 255 and i + 1 < len(b): i += 3 if b[i+1] in (251,252,253,254) else 2; continue
        out.append(b[i]); i += 1
    return bytes(out)
def pump():
    global buf
    try:
        d = s.recv(4096)
    except (socket.timeout, OSError): return False
    if not d: return False
    buf += clean(d); return True
def wait(pat, mark, timeout=300):
    end = time.time() + timeout
    while time.time() < end:
        m = re.search(pat, buf[mark:])
        if m: return m
        pump()
    print("TIMEOUT", pat, buf[-1500:].decode('utf8','replace')); sys.exit(1)
def typ(line):
    while pump(): pass
    for ch in line.encode():
        s.sendall(bytes([ch])); time.sleep(0.08)
    s.sendall(b"\n")
def login(mark):
    wait(rb"login:", mark)
    time.sleep(2)
    m = len(buf); typ("root"); wait(rb"# ", m)
def run(cmd, tag):
    m = len(buf); typ(cmd + "; echo " + tag + "-$?")
    r = wait(tag.encode() + rb"-(\d+)", m + len(cmd) + 10)
    return buf[m:].decode('utf8', 'replace')
def date():
    out = run("date -u +D%s; cat /proc/sys/kernel/rtc_offset", "dt")
    d = re.findall(r"\nD(\d+)", out); o = re.findall(r"\n(-?\d+)\r?\n", out)
    return int(d[-1]) if d else 0, o[-1] if o else "?"
def check(what, good, detail):
    global fail
    print(("ok   " if good else "FAIL ") + what + ("" if good else " (" + detail + ")"), flush=True)
    if not good: fail = 1
T2031 = 1938081600                      # 2031-06-01 12:00 UTC
mark = 0
for boot in range(1, 5):
    login(mark)
    t, off = date()
    if boot == 1:
        check("the RTC in local time reads 7 hours behind UTC", abs(t - (now - 25200)) < 600, f"{t} vs {now}")
        run("echo 'rtc_offset=\"-0700\"' >> /etc/rc.conf", "a")
    elif boot == 2:
        check("rtc_offset=-0700: kernel.rtc_offset -25200", off == "-25200", off)
        check("rtc_offset=-0700: the time is UTC", abs(t - now) < 600, f"{t} vs {now}")
        run("date -u 060112002031", "b")
    elif boot == 3:
        check("a time set with date lasts a reboot", 0 <= t - T2031 < 600, str(t))
        run("grep -v rtc_offset /etc/rc.conf > /tmp/rc && cp /tmp/rc /etc/rc.conf", "c")
    else:
        check("the RTC was written in local time (UTC-7)", 0 <= t - (T2031 - 25200) < 600, str(t))
        break
    mark = len(buf)
    typ("reboot")
sys.exit(fail)
