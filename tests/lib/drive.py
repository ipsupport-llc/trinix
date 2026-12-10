#!/usr/bin/env python3
"""tests/lib/drive.py - type into a program when its output says so.

    python3 -I tests/lib/drive.py [-t SECONDS] -- COMMAND ARGS... <<'EOS'
    spin X 100000
    ?^X 1$
    ^C
    echo after
    shutdown 0
    EOS

The script comes on stdin; COMMAND gets a pipe for its stdin, and all
its output is copied to our stdout as it comes. Script lines:

    TEXT        typed, with a newline
    ?REGEX      wait until an output line matches (re.search) - lines
                since the last wait, with ANSI codes and a shell prompt
                ("...# " or "...$ ") taken off; the line being written
                counts too
    ^C          types Ctrl-C (any ^X: that control character)
    ^XTEXT      that control character, then TEXT, with no newline (^Ac
                takes QEMU's mux back to the serial line and types
                nothing into the guest)
    !kill       kills COMMAND at once (a power loss)
    !term       sends SIGTERM to COMMAND
    !close      ends COMMAND's input
    \\TEXT       TEXT typed as is (for lines that start with ? ! ^ \\)

Nothing depends on how fast the machine is: a wait lasts as long as it
takes, up to -t seconds (default 300, or $DRIVE_WAIT) per wait. A wait
that runs out prints "drive: gave up waiting for /REGEX/" and kills
COMMAND; so does a COMMAND that has not exited -t seconds after the
script's end ("drive: COMMAND did not exit ..."). The exit status is
then 124, else COMMAND's own. Before such a kill a trivm is sent
SIGUSR1 twice, 3 s apart, so the log shows where each hart was.
"""
import os, re, signal, subprocess, sys, threading, time

ANSI = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]|\x1b[78=>]|\r")
PROMPT = re.compile(r"^.*[$#] ")

def dump(p, args):
    """a trivm that hangs: where every hart is, into the log, twice 3 s
    apart (the same place with more steps is a loop, not a snapshot)"""
    if os.path.basename(args[0]) != "trivm" or not hasattr(signal, "SIGUSR1"):
        return
    for _ in range(2):
        p.send_signal(signal.SIGUSR1)
        time.sleep(3)


def main():
    args = sys.argv[1:]
    limit = float(os.environ.get("DRIVE_WAIT", "300"))
    if args[:1] == ["-t"]:
        limit = float(args[1])
        args = args[2:]
    if args[:1] == ["--"]:
        args = args[1:]
    script = sys.stdin.read().split("\n")
    if script and script[-1] == "":
        script.pop()
    p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    lines = [""]                               # output so far, by line; the last one is open
    lock = threading.Condition()
    done = [False]

    def reader():
        out = sys.stdout.buffer
        while True:
            b = p.stdout.read1(65536) if hasattr(p.stdout, "read1") else os.read(p.stdout.fileno(), 65536)
            if not b:
                break
            out.write(b)
            out.flush()
            with lock:
                parts = b.decode("utf-8", "replace").split("\n")
                lines[-1] += parts[0]
                lines.extend(parts[1:])
                lock.notify_all()
        with lock:
            done[0] = True
            lock.notify_all()

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    seen = 0                                   # lines before this one were matched past

    def clean(s):
        return PROMPT.sub("", ANSI.sub("", s))

    def wait(rx):
        nonlocal seen
        r = re.compile(rx)
        end = time.time() + limit
        with lock:
            while True:
                for i in range(seen, len(lines)):
                    if r.search(clean(lines[i])):
                        seen = i + 1
                        return True
                if done[0] or time.time() >= end:
                    return False
                lock.wait(min(1.0, max(0.01, end - time.time())))

    def send(b):
        try:
            p.stdin.write(b)
            p.stdin.flush()
        except (BrokenPipeError, OSError):
            pass

    for line in script:
        if line.startswith("?"):
            if not wait(line[1:]):
                sys.stdout.write("\ndrive: gave up waiting for /%s/\n" % line[1:])
                sys.stdout.flush()
                dump(p, args)
                p.kill()
                p.wait()
                t.join(5)
                sys.exit(124)
        elif line == "!kill":
            p.kill()
        elif line == "!term":
            p.send_signal(signal.SIGTERM)
        elif line == "!close":
            p.stdin.close()
        elif len(line) >= 2 and line[0] == "^" and "@" <= line[1].upper() <= "_":
            send(bytes([ord(line[1].upper()) - 64]) + line[2:].encode())
        else:
            if line.startswith("\\"):
                line = line[1:]
            send(line.encode() + b"\n")
    try:
        p.stdin.close()
    except OSError:
        pass
    try:
        rc = p.wait(timeout=limit)            # the script is done: the machine powers off
    except subprocess.TimeoutExpired:
        sys.stdout.write("\ndrive: COMMAND did not exit within %d s of the script's end\n" % limit)
        sys.stdout.flush()
        dump(p, args)
        p.kill()
        p.wait()
        t.join(5)
        sys.exit(124)
    t.join(5)
    sys.exit(rc if rc >= 0 else 128 - rc)

main()
