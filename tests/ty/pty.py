"""Drive the terminal example in trinix on either machine; no external endpoint."""
import os
import subprocess
import sys

sys.path.insert(0, os.path.abspath('tests/lib'))
from tuipty import Guest, put

m = sys.argv[1] if len(sys.argv) > 1 else 'trivm'
image = f'out/test-term-{m}-{os.getpid()}.img'
env = dict(os.environ, MACHINE=m, TRINIX_NO_TRILM='1')
g = None
try:
    subprocess.run(['sh', 'os/mkdisk.sh', image], env=env, check=True, stdout=subprocess.DEVNULL)
    put(image, 'tests/lib/autologin', '/etc/autologin')
    put(image, 'tests/ty/term.ty', '/tmp/term.ty')
    g = Guest(m, image, f'out/test-term-{m}.log')
    g.step('', "Type 'help'")
    g.step('ty -c /tmp/term.ty -o /tmp/term; echo compiled=$?\r', '\ncompiled=0')
    g.step('before=$(stty -g); /tmp/term; test "$(stty -g)" = "$before"; echo restored=$?\r', 'term example')
    g.step('aяb\x1b[D\x7fX\r', 'You: aXb')
    g.step('\x1b[A', 'aXb')
    g.step('\x15', 'term example')
    g.step('?', r'Allow\? \[y/n/a\]')
    g.step('a', 'answer a')
    g.step('\x1b[5~', 'Example row 0')
    g.step('\x1b[6~', 'You: aXb')
    g.resize(30, 100)
    g.step('', '100 columns')
    g.step('\x03', 'cancelled')
    g.step('\x04', '\nrestored=0')
    g.step('before=$(stty -g); /tmp/term; test "$(stty -g)" = "$before"; echo signal-restored=$?\r', 'term example')
    g.step('\x1c', '\nsignal-restored=0')
    assert b'\x1b[?1049h' in g.buf and b'\x1b[?1049l' in g.buf
    assert b'\x1b[?25h' in g.buf
    g.step('shutdown 0\r', 'trinix: shutdown')
    print(f'ok   term-pty {m} (UTF-8 editing, history, prompt, scrolling, resize, Ctrl-C, exit and signal restore)')
finally:
    if g: g.close()
    if os.path.exists(image): os.unlink(image)
