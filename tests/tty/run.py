#!/usr/bin/env python3
"""tests/tty/run.py - drive trinix through a real pty: status line, raw
mode (top with VTIME refresh, q to quit), back to cooked mode, the
console's ONLCR."""
import os, pty, re, select, subprocess, sys, time

os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
img = "out/test-tty.img"
subprocess.run(["sh", "os/mkdisk.sh", img], check=True, stdout=subprocess.DEVNULL)
subprocess.run(["out/tfs", "put", img, "tests/lib/autologin", "/etc/autologin"], check=True)
pid, fd = pty.fork()
if pid == 0:
    os.execv("out/trivm", ["out/trivm", "-d", img, "out/bios.trx"])
buf = b""
# the emulator's status line is drawn between ESC 7 and ESC 8 (cursor
# saved, restored) and may land in the middle of any line: cut it out
# first, then the other escape codes
ESC = re.compile(rb"\x1b7.*?\x1b8|\x1b\[[0-9;?!]*[A-Za-z~]|\x1b[78=>]|\x1b[()].|\r", re.S)

def pump(t):
    global buf
    end = time.time() + t
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.1)
        if r:
            try:
                buf += os.read(fd, 65536)
            except OSError:
                return

# Every step waits for what the screen should show next, never for a
# fixed time, so a loaded host only makes the test slower. Patterns are
# matched in the output since the keys were sent, escape codes and \r
# taken out (so "\nX" means X at the start of a line).
def step(keys, want, t=300):
    mark = len(buf)
    if keys:
        os.write(fd, keys)
    rx = re.compile(want.encode() if isinstance(want, str) else want)
    end = time.time() + t
    while time.time() < end:
        if rx.search(ESC.sub(b"", buf[mark:])):
            return
        pump(0.1)
    print("FAIL tty: gave up waiting for %r after %r (screen: out/test-tty.log)" % (want, keys))
    open("out/test-tty.log", "wb").write(buf)
    os.kill(pid, 9)
    sys.exit(1)

def typed(s, gap=0.02):                    # keys one by one, as a person types
    for ch in s:
        os.write(fd, bytes([ch]))
        pump(gap)

PROMPT = r"root@trinix[^\n]*# "
step(b"", "Type 'help'")
step(b"spin A 300 > /dev/null &\r", r"\[\d+\]")
step(b"top\r", "Load average:")
step(b"q", PROMPT)
step(b"echo cooked-again\r", "\ncooked-again")
# kilo (a ported editor): write a C file, save, quit, compile, run
step(b"kilo /tmp/k.c\r", "HELP: Ctrl-S")
typed(b"int main() {\r    return 42;\r}\r")
step(b"\x13", "bytes written")
step(b"\x11", PROMPT)
step(b"cc -o /tmp/k /tmp/k.c; /tmp/k; echo kilo-rc=$?\r", "\nkilo-rc=")
# vi (the neatvi port): insert two lines, delete one, undo, write
step(b"vi /tmp/v.txt\r", r"(~[^~]*){15}")
typed("iпервая строка\rsecond line\x1bggddugg".encode())
# cursor keys arrive whole, as a terminal sends them: Down, End
os.write(fd, b"\x1b[B"); pump(0.2)
os.write(fd, b"\x1b[F"); pump(0.2)
step(b"a!\x1b:wq\r", PROMPT)
step(b"cat /tmp/v.txt; echo vi-rc=$?\r", "\nvi-rc=")
# the console's ONLCR reaches the host terminal (CON_MODE): off, a newline
# only moves down, as screen's cursor motion needs (with the host pty's
# own CR it drew deco in screen garbled); on again, it is CR LF
step(b"stty -onlcr; printf 'nl1\\nnl2\\n'; stty onlcr; printf 'nl3\\nnl4\\n'\r", "\nnl4")
# line editing: Tab completes commands, paths and $variables, Tab Tab
# lists, Up recalls history, ^C drops the line, Left moves the cursor
os.write(fd, b"ech\t")
step(b"tab-cmd-ok\r", "\ntab-cmd-ok")
step(b"cat /etc/hostn\t\r", "\ntrinix\n")
os.write(fd, b"ls /etc/p\t")
step(b"\t", "passwd    pkg.conf  profile")
step(b"\x15echo $HO\t\r", "\n/root\n")
step(b"echo hist-one\r", "\nhist-one\n")
step(b"\x1b[A\x1b[A\r", PROMPT)
step(b"echo dropped\x03", r"\^C")
# the prompt after the output first: typed earlier, shutdown was lost once under load
step(b"echo edit\x1b[D\x1b[DXY\r", r"\nedXYit\s+root@trinix[^\n]*# ")
# screen erases with the current background, as xterm does (defbce on,
# ports/screen/TRINIX.md): deco paints its panels by a clear in their
# colour. With upstream's defbce off it cleared in the default colours.
step(b"screen\r", "Return to end")
step(b"\r", PROMPT)
bce_mark = len(buf)
step(b"printf '\\033[44m\\033[2J\\033[m'; echo bce-done\r", "\nbce-done")
def bg_at_clear(out):                      # the background in force at screen's clear
    bg = None
    for m in re.finditer(rb"\x1b\[([0-9;]*)([mJ])", out):
        if m.group(2) == b"J":
            if m.group(1) == b"2":
                return bg
            continue
        for p in (m.group(1) or b"0").split(b";"):
            if p in (b"0", b"", b"49") or (len(p) == 2 and p[:1] == b"4"):
                bg = None if p in (b"0", b"", b"49") else p
    return bg
bce = bg_at_clear(re.sub(rb"\x1b7.*?\x1b8", b"", buf[bce_mark:], flags=re.S)) == b"44"
# deco in screen: screen's termcap says kb=^H, the terminal sends DEL;
# Backspace on deco's command line takes the X off either way
step(b"deco\r", "Modify time")
typed(b"echo deco-abX")
os.write(fd, b"\x7f"); pump(0.3)
step(b"c\r", "\ndeco-abc\n", 120)
step(b"\x1b[21~", "quit the Demos Commander", 120)    # F10, as xterm sends it
step(b"\r", PROMPT, 120)
step(b"exit\r", "screen is terminating")
step(b"shutdown 0\r", "trinix: shutdown")
pump(0.5)
_, status = os.waitpid(pid, 0)
txt = buf.decode("utf-8", "replace")
plain = ESC.sub(b"", buf).decode("utf-8", "replace")
fails = []
for want in ["deco-abc", "Load average:", "Tasks:", "Uptime:", "spin", "cooked-again", "bytes written", "kilo-rc=42", "trinix: shutdown",
             "\ntab-cmd-ok", "\ntrinix\n", "passwd    pkg.conf  profile", "\n/root\n", "^C", "\nedXYit", "\nпервая строка\nsecond line!\nvi-rc=0"]:
    if want not in plain:
        fails.append("missing " + want)
nostatus = re.sub(rb"\x1b7.*?\x1b8", b"", buf, flags=re.S)
if b"nl1\nnl2\n" not in nostatus:
    fails.append("with -onlcr a newline was not a bare LF")
if b"nl3\r\nnl4\r\n" not in nostatus:
    fails.append("with onlcr a newline was not CR LF")
if not re.search(r"cpu +\d+% u *\d+% +[\d.]+Mips \| mem \d+/\d+pg \| \d+ procs", txt):
    fails.append("no status line")
if not bce:
    fails.append("screen did not erase with the background colour (bce)")
if os.WEXITSTATUS(status) != 0:
    fails.append("exit status %d" % os.WEXITSTATUS(status))
if fails:
    print("FAIL tty:", "; ".join(fails))
    sys.exit(1)
print("ok   tty (status line, raw mode top, back to cooked, kilo edit+save+compile, vi, console ONLCR, sh Tab/history/editing, screen bce, deco's Backspace in screen)")
