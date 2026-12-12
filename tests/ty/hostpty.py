"""Check the CPython twin through a pty using the same example source."""
import os
import sys
sys.path.insert(0, os.path.abspath('tests/lib'))
from tuipty import Guest

g = Guest('host', '', 'out/test-term-host.log', command=[sys.executable, '-I', 'tests/ty/pyrun.py', 'tests/ty/term.ty'])
try:
    g.step('', 'term example')
    g.step('aяb\x1b[D\x7fX\r', 'You: aXb')
    g.step('\x1b[A', 'aXb')
    g.step('\x15?', r'Allow\? \[y/n/a\]')
    g.step('n', 'answer n')
    g.step('\x03', 'cancelled')
    g.resize(28, 95)
    g.step('', '95 columns')
    g.step('\x04', 'term example done')
    print('ok   term-pty CPython (UTF-8 editor, history, prompt, Ctrl-C, resize, exit)')
finally:
    g.close()
