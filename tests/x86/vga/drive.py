#!/usr/bin/env python3
# drive.py QMPPORT SCREENFILE - the VGA session of tests/x86/vga:
# type on the PS/2 keyboard through QEMU's QMP send-key (what
# noVNC sends a Proxmox VM) and read the VGA text screen back
# with pmemsave of 0xB8000. Every wait is for the screen's text,
# bounded; nothing sleeps toward a guess except the small pause
# between keys, at a human pace the i8042 keeps up with.
import json
import socket
import sys
import time

port = int(sys.argv[1])
screenfile = sys.argv[2]

s = None
for _ in range(240):
    try:
        s = socket.create_connection(("127.0.0.1", port), timeout=5)
        break
    except OSError:
        time.sleep(1)
if s is None:
    print("FAIL no QMP connection")
    sys.exit(1)
f = s.makefile("rwb", buffering=0)


def cmd(obj):
    f.write((json.dumps(obj) + "\n").encode())
    for _ in range(200):
        line = f.readline()
        if not line:
            return {}
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if "return" in r or "error" in r:
            return r
    return {}


cmd({"execute": "qmp_capabilities"})


def screen():
    cmd({"execute": "pmemsave",
         "arguments": {"val": 0xB8000, "size": 80 * 25 * 2, "filename": screenfile}})
    try:
        b = open(screenfile, "rb").read()
    except OSError:
        return ""
    rows = []
    for y in range(25):
        row = "".join(chr(b[y * 160 + x * 2]) if 32 <= b[y * 160 + x * 2] < 127 else " "
                      for x in range(80))
        rows.append(row.rstrip())
    return "\n".join(rows)


def wait_screen(text, what, tries=300):
    for _ in range(tries):
        if text in screen():
            print("ok  ", what, flush=True)
            return True
        time.sleep(1)
    print("FAIL missing on the VGA screen:", text, "(", what, ")", flush=True)
    print(screen())
    return False


KEYS = {}
for c in "abcdefghijklmnopqrstuvwxyz0123456789":
    KEYS[c] = [c]
for c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ":
    KEYS[c] = ["shift", c.lower()]
KEYS.update({" ": ["spc"], "-": ["minus"], "/": ["slash"], ".": ["dot"],
             "_": ["shift", "minus"]})


def sendkey(qcodes):
    cmd({"execute": "send-key",
         "arguments": {"keys": [{"type": "qcode", "data": q} for q in qcodes],
                       "hold-time": 30}})


def type_line(text):
    for ch in text:
        sendkey(KEYS[ch])
        time.sleep(0.12)
    sendkey(["ret"])
    time.sleep(0.5)


fail = 0
if not wait_screen("vga: text console 80x25", "the kernel's log reaches the VGA screen"):
    fail = 1
if not wait_screen("login:", "a login on ttyv0", tries=600):
    fail = 1
    print("x86vga drive: FAILED")
    sys.exit(1)
# login on the screen terminal; a password prompt takes an empty line
for _ in range(6):
    if "login:" in screen():
        type_line("root")
    elif "assword" in screen():
        sendkey(["ret"])
        time.sleep(0.5)
    if wait_screen("#", "a root shell on the VGA console", tries=30):
        break
else:
    fail = 1
if not fail:
    type_line("echo vga-keyboard-ok")
    if not wait_screen("vga-keyboard-ok", "the typed command runs and its output lands on the screen"):
        fail = 1
if not fail:
    type_line("echo Shift-ABC-42")
    if not wait_screen("Shift-ABC-42", "Shift and the digits arrive as xterm bytes"):
        fail = 1
type_line("poweroff")
print("x86vga drive:", "passed" if not fail else "FAILED")
sys.exit(fail)
