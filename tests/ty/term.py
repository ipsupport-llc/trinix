"""CPython twin of Tryton's term runtime (docs/TRYTON-LIB.md)."""
import atexit
import os
import select
import signal
import sys
import termios
import tty

_saved = None
_handlers = {}
_events = []
_line = _draft = ''
_pos = _histpos = 0
_history = []


def _event(sig, frame):
    if sig == signal.SIGWINCH:
        _events.append('RESIZE')
    elif sig == signal.SIGINT:
        _events.append('CTRL-C')
    else:
        stop()
        os.kill(os.getpid(), sig)


def interrupts():
    pass


def start():
    global _saved
    if _saved is not None:
        return True
    if not os.isatty(0) or not os.isatty(1):
        return False
    _saved = termios.tcgetattr(0)
    tty.setraw(0, termios.TCSANOW)
    raw = termios.tcgetattr(0)
    raw[3] |= termios.ISIG
    raw[6][termios.VSUSP] = b'\0'
    termios.tcsetattr(0, termios.TCSANOW, raw)
    for sig in (signal.SIGINT, signal.SIGWINCH, signal.SIGHUP,
                signal.SIGTERM, signal.SIGQUIT, signal.SIGTSTP):
        _handlers[sig] = signal.signal(sig, _event)
    _events.clear()
    frame(alternate(True) + cursor(False) + clear() + '\x1b[?2004h')
    return True


def stop():
    global _saved
    if _saved is None:
        return
    termios.tcsetattr(0, termios.TCSANOW, _saved)
    _saved = None
    frame('\x1b[?2004l\x1b[0m' + cursor(True) + alternate(False))
    for sig, handler in _handlers.items():
        signal.signal(sig, handler)


atexit.register(stop)


def size():
    try:
        cols, rows = os.get_terminal_size(1)
        return [rows or 24, cols or 80]
    except OSError:
        return [24, 80]


def frame(s):
    b = s.encode()
    n = os.write(1, b)
    while n < len(b):
        n += os.write(1, b[n:])


def move(row, col):
    return f'\x1b[{max(0, row)+1};{max(0, col)+1}H'


def clear(): return '\x1b[2J'
def cursor(on): return '\x1b[?25h' if on else '\x1b[?25l'
def alternate(on): return '\x1b[?1049h' if on else '\x1b[?1049l'
def columns(s): return len(s)
def cut(s, start, count): return s[max(0, start):max(0, start)+max(0, count)]


def style(fg, bg, bold):
    return f'\x1b[0;{1 if bold else 22};{30+fg if 0 <= fg <= 7 else 39};{40+bg if 0 <= bg <= 7 else 49}m'


_sequences = {}
for prefix in ('\x1b[', '\x1bO'):
    for suffix, name in zip('ABCDHF', ('UP', 'DOWN', 'RIGHT', 'LEFT', 'HOME', 'END')):
        _sequences[prefix+suffix] = name
for num, name in ((1, 'HOME'), (4, 'END'), (7, 'HOME'), (8, 'END'),
                  (5, 'PGUP'), (6, 'PGDN'), (3, 'DELETE')):
    _sequences[f'\x1b[{num}~'] = name
for ch, name in zip('heurldpn', ('HOME', 'END', 'UP', 'RIGHT', 'LEFT', 'DOWN', 'PGUP', 'PGDN')):
    _sequences['\x1b'+ch] = name
_sequences.update({'\r': 'ENTER', '\n': 'ENTER', '\b': 'BACKSPACE',
                   '\x7f': 'BACKSPACE', '\t': 'TAB', '\x1b': 'ESCAPE',
                   '\x1b\r': 'ALT-ENTER', '\x1b\n': 'ALT-ENTER',
                   '\x1b[200~': 'PASTE', '\x1b[201~': 'PASTE-END'})


def decode(s):
    if s in _sequences:
        return _sequences[s]
    if len(s) == 1 and 0 < ord(s) < 27:
        return 'CTRL-' + chr(64 + ord(s))
    return 'UNKNOWN' if s.startswith('\x1b') else s


_keypush = bytearray()


def _read(ms):
    import time
    if _keypush:
        return bytes([_keypush.pop(0)])
    end = None if ms < 0 else time.monotonic() + ms / 1000
    while True:
        wait = .1 if end is None else max(0, min(.1, end - time.monotonic()))
        if select.select([0], [], [], wait)[0]:
            return os.read(0, 1)
        if _events or (end is not None and time.monotonic() >= end):
            return None


def key(ms):
    if _events:
        return _events.pop(0)
    try:
        b = _read(ms)
        if b is None: return _events.pop(0) if _events else ''
        if b == b'': return 'EOF'
        if b == b'\x1b':
            for _ in range(62):
                ch = _read(60)
                if not ch: break
                b += ch
                if len(b) == 2 and ch not in (b'[', b'O'): break
                if len(b) >= 3 and (b'A' <= ch <= b'Z' or ch == b'~'): break
        else:
            n = 2 if 194 <= b[0] < 224 else 3 if 224 <= b[0] < 240 else 4 if 240 <= b[0] < 245 else 1
            for _ in range(n - 1):
                ch = _read(60)
                if not ch: break
                b += ch
        decoded = decode(b.decode('utf-8', 'replace'))
        if decoded == 'UNKNOWN' and b.startswith(b'\x1b') and len(b) == 2 and b[1:] not in (b'\r', b'\n'):
            _keypush.extend(b[1:])
            return 'ESCAPE'
        return decoded
    except KeyboardInterrupt:
        if _events and _events[-1] == 'CTRL-C': _events.pop()
        return 'CTRL-C'


def _clean(s):
    return ''.join(' ' if ord(c) < 32 or ord(c) == 127 else c for c in s)


def status(s, width):
    return _clean(s)[:max(0, width)].ljust(max(0, width))


def _rows(text, width, st, rows):
    lines = text.split('\n')
    if text.endswith('\n'): lines.pop()
    for s in lines:
        s = _clean(s)
        if not s:
            rows.append(('', st))
        rest = s
        while len(rest) > width:
            head = rest[:width]
            at = head.rfind(' ', 1)
            if at > 0:
                rows.append((rest[:at], st))
                rest = rest[at+1:].lstrip(' ')
            else:
                rows.append((head, st))
                rest = rest[width:].lstrip(' ') if rest[width:width+1] == ' ' else rest[width:]
        if rest:
            rows.append((rest, st))


def _render(rows, width, height, offset):
    top = max(0, len(rows) - height - max(0, offset))
    out = ''
    for y in range(height):
        s, st = rows[top+y] if top+y < len(rows) else ('', '')
        out += move(y, 0) + st + status(s, width) + ('\x1b[0m' if st else '') + '\x1b[K'
    return out


def view(text, width, height, offset):
    if width < 1 or height < 1: return ''
    rows = []
    _rows(text, width, '', rows)
    return _render(rows, width, height, offset)


def paint(lines, styles, width, height, offset):
    if width < 1 or height < 1: return ''
    rows = []
    for i, s in enumerate(lines):
        _rows(s, width, styles[i] if i < len(styles) else '', rows)
    return _render(rows, width, height, offset)


def inverse(): return '\x1b[0;7m'


def text(): return _line


_pasting = False


def pasting(): return _pasting


def _histadd(s):
    if not s or s.startswith(' '):
        return
    if _history and _history[-1] == s:
        return
    _history.append(s)
    del _history[:-1000]


def history():
    return _history.copy()


def sethistory(lines):
    global _line, _draft, _pos, _histpos
    del _history[:]
    for s in lines:
        _histadd(s)
    _line = _draft = ''
    _pos = 0
    _histpos = len(_history)


def line(key):
    global _line, _draft, _pos, _histpos, _pasting
    n = len(_line)
    if key == 'PASTE':
        _pasting = True
        return ''
    if key == 'PASTE-END':
        _pasting = False
        return ''
    if (_pasting and key in ('ENTER', 'TAB')) or key == 'ALT-ENTER':
        c = '\t' if key == 'TAB' else '\n'
        _line = _line[:_pos] + c + _line[_pos:]
        _pos += 1
        return ''
    if key == 'ENTER':
        _histadd(_line)
        _histpos = len(_history)
        return 'submit'
    if key in ('EOF', 'CTRL-D'): return 'eof'
    if key in ('CTRL-C', 'RESET'):
        _line = _draft = ''
        _pasting = False
        _pos = 0
        _histpos = len(_history)
        return 'cancel' if key == 'CTRL-C' else ''
    if key == 'UP':
        if _histpos == len(_history): _draft = _line
        if _histpos > 0:
            _histpos -= 1
            _line = _history[_histpos]
        _pos = len(_line)
    elif key == 'DOWN':
        _histpos = min(len(_history), _histpos+1)
        _line = _draft if _histpos == len(_history) else _history[_histpos]
        _pos = len(_line)
    elif key == 'LEFT': _pos = max(0, _pos-1)
    elif key == 'RIGHT': _pos = min(n, _pos+1)
    elif key in ('HOME', 'CTRL-A'): _pos = 0
    elif key in ('END', 'CTRL-E'): _pos = n
    elif key == 'CTRL-U': _line, _pos = _line[_pos:], 0
    elif key == 'CTRL-K': _line = _line[:_pos]
    elif key == 'BACKSPACE':
        if _pos:
            _line = _line[:_pos-1] + _line[_pos:]
            _pos -= 1
    elif key == 'DELETE': _line = _line[:_pos] + _line[_pos+1:]
    elif len(key) == 1 and ord(key) >= 32 and key != '\x7f':
        _line = _line[:_pos] + key + _line[_pos:]
        _pos += 1
    return ''


def editor(width):
    if width < 1: return ''
    start = max(0, _pos-width+1)
    s = _clean(_line.replace('\n', '\u21b5'))    # a newline shows as one mark
    return (s[start:_pos] + '\x1b[7m' + (s[_pos:_pos+1] or ' ')
            + '\x1b[0m' + s[_pos+1:_pos+1+max(0, width-(_pos-start)-1)] + '\x1b[K')


def answer(key):
    if key in ('y', 'Y'): return 'y'
    if key in ('a', 'A'): return 'a'
    if key in ('n', 'N', 'ESCAPE', 'CTRL-C', 'CTRL-D', 'EOF'): return 'n'
    return ''
