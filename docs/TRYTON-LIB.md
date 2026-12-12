# Tryton's library: files, os, subprocess, hashlib, json, sqlite3, zlib, term, time, random

Part of the Tryton contract (docs/TRYTON.md), split out by topic: the
modules a program like pkg (docs/PKG.md) needs. As everywhere in
Tryton, a program prints what CPython prints; what cannot be held to
that is a compile-time error or stops the program. The tests are
tests/ty/files.ty, osfs.ty, procs.ty, hashes.ty, jsons.ty, sqlites.ty and zlib.ty (run by tests/ty/run.sh against the
host's python3).

## str methods beyond the core

In addition to the core methods of docs/TRYTON.md, a str has:

- `ljust(width[, fillchar])`, `rjust(width[, fillchar])`,
  `center(width[, fillchar])` and `zfill(width)`. Widths count code
  points on every machine. A fill character is one code point; the
  default is a space. `center` puts the extra character on CPython's
  side (right for an even width, left for an odd one).
- `title()`, `capitalize()`, `swapcase()`, `isupper()`, `islower()`
  and `isalnum()`. Like `upper()` and `isalpha()`, these know ASCII
  only; text beyond ASCII stops with NotImplementedError rather than
  answering differently from Python.
- `partition(sep)` and `rpartition(sep)`, giving a
  `tuple[str, str, str]`; an empty separator raises ValueError.
- `splitlines()` and `splitlines(keepends)`, with Python's line
  boundaries (`\n`, `\r`, `\r\n`, `\v`, `\f`, U+001C..U+001E,
  U+0085, U+2028 and U+2029), decoded as code points on riscv64 too.
- `removeprefix(prefix)` and `removesuffix(suffix)`, and repetition
  `s * n`/`n * s` (also in the core).

## Files: open()

```python
with open("notes.txt", "w") as f:
    f.write("one\ntwo\n")
    print("three", 3, file=f)
with open("notes.txt") as f:
    for line in f:
        print(repr(line))
```

```
'one\n'
'two\n'
'three 3\n'
```

- `open(file, mode="r", encoding=None)`: the mode is a string literal
  (the result's type depends on it): `"r"`, `"w"`, `"a"` (text, also
  with `t`) give a `typing.TextIO`, `"rb"`, `"wb"`, `"ab"` a
  `typing.BinaryIO`. `+` and `x` are not in v1. `encoding` may be
  `"utf-8"` only (and not with `b`), by keyword: the third positional is
  `buffering`, which is not in v1.
- Methods: `read()`, `read(n)` (n characters or bytes), `readline()`,
  `readlines()`, `for line in f`, `write(x)` (returns the length),
  `flush()`, `close()` (again is harmless), and `with`; `print(...,
  file=f)` for a text file, `sys.stdout` and `sys.stderr` too
  (`sys.stdout.write(s)`, `sys.stderr.write(s)`, `flush()`).
- Text files read with universal newlines (`"\r\n"` and `"\r"` become
  `"\n"`) and write `"\n"` as it is, as CPython does on Unix.
- Errors are CPython's: FileNotFoundError, IsADirectoryError (also for
  reading a directory), PermissionError, NotADirectoryError with
  `[Errno N] text: 'path'`; `e.errno`, `e.strerror`, `e.filename`.
  Reading a file opened for writing raises UnsupportedOperation (`not
  readable`; `read` for bytes), using a closed file ValueError (`I/O
  operation on closed file.`; `read of closed file` for bytes).
- A file that is dropped without `close()` is closed (and flushed) when
  the collector frees it, and every open file is flushed at exit. CPython
  closes it at once, when its last reference goes: close files (or use
  `with`) before reading them again.
- `open(path).read()` alone reads the file at once and closes it.

### Text files and byte files

On riscv64, text files are UTF-8 and binary files expose the stored
bytes. Text reads count code points, including when a UTF-8 sequence
crosses a buffer boundary. Text writes return the code point count.
Invalid UTF-8 raises UnicodeDecodeError in text mode.

On trivm, a file holds trytes (docs/OS.md). The mode selects their
interpretation:

- **Text** (`"r"`, `"w"`, `"a"`): one code point per tryte, as every
  trinix tool writes text (`tfs put` turns the host's UTF-8 into
  that). A str is the same thing, so text round-trips exactly. Reading a
  file with a NUL or a negative tryte (a program) as text stops the
  program: a str cannot hold those.
- **Bytes** (`"rb"`, `"wb"`, `"ab"`): one byte (0..255) per tryte, as
  gzip, tar, sockets and `tfs putb` have them. All 256 byte values
  round-trip; a .tgz fetched with urlopen and written `"wb"` is what
  gzip reads.
- **"rb" of a text or program file.** For ASCII text both views agree
  and so do Tryton and CPython. A text file with characters 128..255
  reads as one byte each (Latin-1), where CPython would give their UTF-8
  (two bytes): this is the one place where the two differ, and it
  cannot be seen from the file. A tryte outside 0..255 (text beyond
  Latin-1, a program) stops the program with a ValueError that names
  the way out:
- `bytes.decode()` on trivm raises `ValueError` for a code point
  above 9841, which a tryte cannot hold.
- **The byte view**, `tryton.tbytes_read(path)` and
  `tryton.tbytes_write(path, data)`: the file as `<tbytes.h>` maps it,
  UTF-8 for each code point and four bytes for a negative tryte, as
  gzip and `tbytes` see it. For text it is exactly what CPython reads
  with `"rb"` from the same text on the host, and any tryte file,
  programs too, comes back exactly from it. This is the canonical byte
  form for hashing files (docs/PKG.md); under CPython the two
  functions read and write the file's bytes (tests/ty/tryton.py).
- `os.stat(p).st_size` counts trytes: the size in bytes for a byte
  file, the length in characters for a text file.

## sys

`sys.argv`, `sys.exit()`, `sys.exit(n)`, `sys.exit("message")` (they
raise SystemExit; finally blocks run), `sys.stdin.read()` (the rest of
standard input; `\r` kept, as CPython's sys.stdin does),
`sys.stdin.isatty()`, and `sys.stdout`, `sys.stderr` as text files.
The builtin `input(prompt="")` prints the prompt on stdout and reads one
line of stdin without its newline; at the end of the input it raises
EOFError, as CPython does.

## os and os.path

```python
import os

os.makedirs("a/b", exist_ok=True)
for name in sorted(os.listdir("a")):
    p = os.path.join("a", name)
    print(name, os.path.isdir(p), os.stat(p).st_mode // 4096)
```

- `os.listdir(path=".")` (in the directory's order: sort it, as the
  order differs between systems), `mkdir(path, mode=0o777)`,
  `makedirs(name, mode=0o777, exist_ok=False)` (CPython's algorithm),
  `remove`, `unlink`, `rmdir`, `rename`, `replace`, `symlink(src, dst)`,
  `readlink`, `chmod(path, mode)`, `getcwd()`, `chdir`, `getpid()`,
  `urandom(n)`, `sep`.
- `os.stat(path)`, `os.lstat(path)` give an `os.stat_result` with
  `st_mode`, `st_size`, `st_uid`, `st_gid`, `st_nlink`, `st_ino`.
  `st_mtime` is a float in CPython: write `int(st.st_mtime)` (whole
  seconds, as CPython's int() of it). A stat_result cannot be printed.
- `os.environ`: `os.environ[k]` (KeyError), `os.environ.get(k,
  default)`, `k in os.environ`, iteration, `keys()`/`values()`/
  `items()`, `copy()` (a plain dict), `os.environ[k] = v` and `del
  os.environ[k]`, which change the environment that subprocess passes
  on, as in CPython. `os.getenv(k, default)`. The forms that can give
  None (`get(k)`, `getenv(k)`) are compile-time errors, and printing
  os.environ is one (CPython shows `environ({...})`).
- `os.path`: `exists`, `isdir`, `isfile`, `islink`, `getsize`, `join`
  (1 to 8 parts), `basename`, `dirname`, `split`, `splitext`, with
  posixpath's rules (`os.path.split("a//b//")` is `('a//b', '')`).
  `import os` also gives os.path, as in CPython.
- Errors raise the OSError subclass for the errno with CPython's text:
  `[Errno 2] No such file or directory: 'x'`, and `'a' -> 'b'` for the
  two paths of rename and symlink. The numbers are trinix's, which are
  Linux's: some differ from macOS's (ENOTEMPTY is 39, there 66), so a
  test prints `type(e).__name__` and `e.strerror` for those.

## shutil

`shutil.rmtree(path)` (an OSError for a symbolic link, as CPython 3.12+)
and `shutil.copyfile(src, dst)` (the trytes as they are; returns dst),
`shutil.disk_usage(path)`: `(total, used, free)` of the file system that
holds path, in trytes (CPython counts bytes), as a tuple to unpack or
index (no `.free` in Tryton v1).

## subprocess

```python
import subprocess

r = subprocess.run(["sh", "-c", "echo out; echo err >&2; exit 3"], capture_output=True, text=True)
print(r.returncode, repr(r.stdout), repr(r.stderr))
```

```
3 'out\n' 'err\n'
```

- `subprocess.run(args, *, capture_output=False, text=False,
  check=False, cwd=None, input=None, stdout=None, stderr=None)` (args
  positionally, the rest by keyword: CPython gives further positionals
  to Popen) returns a
  `subprocess.CompletedProcess` with `returncode` (negative: the
  signal), `args`, `stdout`, `stderr`, and `check_returncode()`. args is
  a list[str]; the program is found on PATH (execvp); no shell.
- `capture_output`, `text`, `stdout=` and `stderr=` decide the type of
  `r.stdout` and `r.stderr` (str, bytes, or None when not captured), so
  they must be literals: `True`/`False`, `subprocess.PIPE`,
  `subprocess.DEVNULL`, and `subprocess.STDOUT` for stderr. Reading a
  stream that is not captured (None in CPython) is a compile-time
  error. `check` may be any bool.
- `input` is a str with `text=True`, else bytes. Input and output are
  moved together (poll), so a child that writes a lot while reading does
  not block.
- Pipes carry trytes, as files do: with `text=True` one code point per
  tryte, with universal newlines (`"\r\n"` becomes `"\n"`, as CPython's
  text mode does); without it one byte per tryte, and a tryte outside
  0..255 stops the program (use `text=True`). A child that prints text
  with characters 128..255 gives one byte each without `text=True`
  (`b'\xe9'` for é, where CPython has its UTF-8), as `"rb"` does.
- `check=True` and `check_returncode()` raise
  `subprocess.CalledProcessError` (a `SubprocessError`) with CPython's
  text (`Command ['sh', '-c', 'exit 2'] returned non-zero exit status
  2.`, `... died with <Signals.SIGKILL: 9>.`) and `e.returncode`. A
  program that is not found, or a cwd that is not there, raises
  FileNotFoundError in the parent (`[Errno 2] No such file or
  directory: 'name'`): the child reports the error of chdir or exec
  through a close-on-exec pipe.
- A child that is not captured writes straight to the inherited stdout,
  while the program's own print() output may still sit in its buffer:
  as in CPython, the order of the two in a file or pipe is not the
  order of the calls (flush with `sys.stdout.flush()` first).
- Not in v1: `shell=True`, `env=`, `timeout=`, `Popen`.

## hashlib

`hashlib.sha256(data=b"")`, `hashlib.sha512`, `hashlib.sha1`, with
`update(b)`, `digest()`, `hexdigest()`, `copy()`, `name`,
`digest_size`, `block_size`; the digests are CPython's (tests/ty/
hashes.ty). They come from the crypto port's libtomcrypt, which keeps
SHA's 32- and 64-bit words as trits (ports/crypto/TRINIX.md); it is in
/usr/lib/libtls.a, which ty links into a program that imports hashlib.
A hash cannot be printed (CPython shows its address), and its type has
no name for annotations in v1, so it cannot be a parameter.

## The tryton module: base 27 and the byte view

Our own module, `from tryton import ...` or `import tryton`: the
ternary builtins (also builtins without the import), and

| function | result |
|---|---|
| `b27encode(b: bytes) -> str` | b as one big-endian number written in base 27, at a fixed width: the fewest digits that hold any value of len(b) bytes (54 for 32 bytes, so a SHA-256 is 54 symbols instead of 64 hex digits) |
| `b27decode(s: str) -> bytes` | the inverse; ValueError for a length b27encode does not give, a symbol outside the alphabet, or a value too big for the length; upper case is taken as lower case |
| `tbytes_read(path) -> bytes` | the file's byte view (above) |
| `tbytes_write(path, data)` | the file from its byte view |
| `monotonic_ms() -> int` | milliseconds of monotonic time (the epoch is unspecified) |
| `sleep_ms(ms)` | sleep ms milliseconds; ValueError when negative |

tests/ty/tryton.py is the same module for CPython, so pkg.ty runs
unchanged on the host.

**The alphabet** (a proposal for the store's names) is
`0123456789bcdfghjkmnprtvwxy`: the ten digits, then seventeen lower-case
consonants. Why these 27:

- one base-27 symbol is three trits (a tryte is three symbols);
- letters and digits only: safe in file names, URLs and shells, no
  quoting anywhere;
- one case only, so two names never differ by case alone
  (case-insensitive file systems, and humans);
- few look-alikes: no vowels (also: no words in names), and none of l
  (1), q (9, g), s (5), z (2); o and i are vowels. b (8) and g (9)
  remain: 27 symbols need 17 letters, and these two are the least
  confusing of the rest;
- in ASCII order, so for one width sorting names sorts their numbers.

Store names as first planned were `/pkg/<b27encode(sha256)>-name-version`,
e.g. `fxynbkpx425c8gb14p0hxxc13hppwkyhjdm84n428v2y65vcf6p91b-hello-1.0`. docs/PKG.md has
the names as built.

## json

```python
import json

deps = {"run": ["libc", "zlib"], "build": []}
text = json.dumps(deps, indent=2, sort_keys=True)
back: dict[str, list[str]] = json.loads(text)
print(json.dumps(deps), back == deps)
```

```
{"run": ["libc", "zlib"], "build": []} True
```

- `json.dumps(obj, indent=None, sort_keys=False, ensure_ascii=True,
  separators=None)` and `json.dump(obj, fp, ...)` format exactly as
  CPython: `", "` and `": "` (`","` with an indent), `\uXXXX` for
  non-ASCII with ensure_ascii, empty `[]` and `{}`. obj is int, bool,
  str, a list or tuple of them, or a dict with str (or int) keys,
  nested; anything else is a compile-time error (CPython's TypeError).
- `json.loads(s)` and `json.load(fp)` need the type of their result
  from the context: `d: dict[str, list[str]] = json.loads(s)`, a return
  value, an argument. Python's result is dynamic; Tryton builds the
  value the type asks for: an object becomes a dict[str, V] (keys
  in the document's order; a repeated key keeps its first place and its
  last value, as CPython), an array a list[T].
- A malformed document raises `json.JSONDecodeError` (a ValueError)
  with CPython's text and position (`Expecting ',' delimiter: line 1
  column 4 (char 3)`, `Illegal trailing comma before end of array`,
  ...). Positions and columns count code points. The whole document is
  checked first, so that error comes as in
  CPython even when the shape would not have fit.
- A document that does not fit the type (an object where a list is
  wanted, true for an int), null, a number with a fraction or exponent,
  an int beyond a word, or a string a str cannot hold (NUL, an unpaired
  surrogate, or a code point above 9841 on trivm)
  is valid for CPython, so it stops the program (TypeError, ValueError,
  OverflowError), which `except` cannot hide.
- Not in v1: tuples or dicts with non-str keys as loads() targets
  (CPython gives lists and str keys back), `cls=`, `default=`, floats.
  Documents of mixed value types (`{"name": "x", "deps": [...]}`) need
  one type for all values: an `object` type is open question 1 in
  TRYTON.md.

## sqlite3

```python
import sqlite3

con = sqlite3.connect("pkgs.db")
con.execute("CREATE TABLE IF NOT EXISTS pkg (name TEXT UNIQUE, size INTEGER)")
con.executemany("INSERT INTO pkg VALUES (?, ?)", [("libc", 120), ("zlib", 40)])
con.commit()
rows: list[tuple[str, int]] = con.execute("SELECT * FROM pkg WHERE size > ?", (50,)).fetchall()
print(rows)
```

```
[('libc', 120)]
```

A program to run in trinix: /usr/share/doc/examples/sqlite.ty
(os/share/doc/examples/sqlite.ty), `cd && ty /usr/share/doc/examples/sqlite.ty`.

The SQLite port (ports/sqlite, the same version as the host's python3
in the tests) with CPython's API and its default transaction rules.
The runtime is ports/sqlite/tysql.c, in /usr/lib/libsqlite3.a with
SQLite; ty links it when a program imports sqlite3.

- `sqlite3.connect(path)` (`":memory:"` too) gives a
  `sqlite3.Connection`: `cursor()`, `execute(sql, params)`,
  `executemany(sql, seq)`, `executescript(sql)` (these three give a
  `sqlite3.Cursor`), `commit()`, `rollback()`, `close()`,
  `total_changes`, `in_transaction`, and `with con:`, which commits when
  the body ends and rolls back when it raises (it does not close, as in
  CPython).
- A `sqlite3.Cursor` has `execute`, `executemany`, `executescript`,
  `fetchone()`, `fetchall()`, `fetchmany(n=1)`, `close()`, `rowcount`
  (the changes of an INSERT, UPDATE, DELETE or REPLACE, summed over
  executemany; -1 for others) and `lastrowid`.
- Transactions as CPython's default: an INSERT, UPDATE, DELETE or
  REPLACE outside a transaction opens one (`BEGIN`), so its rows are
  only kept after `commit()`; `close()` does not commit;
  `executescript()` commits first.
- Parameters (`?`) are a tuple or list of int, bool, str and bytes;
  executemany takes a list of them.
- Rows take their type from the context, as `json.loads`'s result does:
  `row: tuple[int, str] = cur.fetchone()`, `rows: list[tuple[int,
  str]] = cur.fetchall()`, a return value, an argument. A column is int
  (INTEGER), str (TEXT) or bytes (BLOB); bool is refused at compile
  time, since CPython gives an int back. Without a type in sight,
  `cur.fetchone()[0]` is a compile-time error, and so is `for row in
  cur` (fetch the rows into a typed list, then loop over it).
- Errors are CPython's classes with SQLite's messages:
  `sqlite3.Error` and under it `InterfaceError` and `DatabaseError`
  (`OperationalError`, `IntegrityError`, `ProgrammingError`,
  `DataError`, `InternalError`, `NotSupportedError`), chosen by SQLite's
  result code as CPython does; `Incorrect number of bindings supplied`,
  `You can only execute one statement at a time.`, `Cannot operate on a
  closed database.` as in CPython. The class names are global in
  Tryton: a program that imports sqlite3 cannot define its own `Error`
  (or another of these names); that is a compile-time error.
- What CPython would give but Tryton v1 cannot hold stops the program
  (which `except` cannot hide): a NULL column (None), a REAL column
  (float), an INTEGER beyond a Tryton int (3^27), a column of another
  type or a row of another width than the program's tuple, `fetchone()`
  with no row left (None), and `lastrowid` before any execute (None).
  They wait for open questions 1 (an `object` type, or Optional) and 6
  (floats) in TRYTON.md.
- SQLite uses UTF-8 for SQL, bound text, column text and messages.
  Tryton converts between UTF-8 and native trytes on trivm, and keeps
  the UTF-8 on riscv64. The database file uses SQLite's portable byte
  format (ports/sqlite/TRINIX.md). Paths use the OS representation:
  code points on trivm and UTF-8 on riscv64.
- Not in v1: named parameters (`:name` with a dict), `Row` and
  `row_factory`, `description`, `isolation_level` and `autocommit`,
  `create_function`, `iterdump`, `backup`, `sqlite3.Warning`.

## zlib

`zlib.compress(data, level)` and `zlib.decompress(data)`: the zlib
stream (RFC 1950) of bytes, and back. `zlib.decompressobj()` is the
streaming inflater for data in pieces and for a stream that ends inside
a longer buffer (a packfile's entries, one after another):
`d.decompress(data)` gives the output this input produces, `d.eof` is
true when the stream's end was reached, `d.unused_data` what followed
it in the input. After eof, `decompress(data)` returns `b''` and appends
its input to `unused_data`. Errors are catchable `zlib.error` with zlib's
messages (`Error -3 while decompressing data: ...`); a level outside
-1..9 raises `zlib.error` ("Bad compression level"). A program importing
zlib cannot define an exception class named `error`: v1's exception
class names are global, as with sqlite3's classes.

The output is CPython's zlib's for the same input and level, the same
zlib 1.3.1 the gzip port builds (ports/gzip). It is in /usr/lib/libz.a,
which ty links into a program that imports zlib. A decompress object
has no name for annotations in v1 (like hashlib's). Not in v1:
compressobj(), crc32(), adler32(), compress(data, level, wbits) beyond
the zlib format (no raw deflate or gzip headers), decompress(data,
wbits, bufsize).

## term: terminal programs

`import term` provides a full-screen terminal session and small widgets.
The CPython twin is tests/ty/term.py; tests/ty/pyrun.py loads it for host
programs. Run the example with `ty tests/ty/term.ty` in the source tree
(or copy term.ty into trinix and run `ty term.ty`). With redirected input
or output it runs deterministic widget checks instead. The same source
is the differential test and the interactive example.

- `start() -> bool`: returns false unless both fd 0 and fd 1 are terminals.
  Saves termios, enters raw mode with signal-generating Ctrl-C, selects
  the alternate screen and hides the cursor. Repeated starts are harmless.
  `stop()` restores the saved modes, attributes, cursor and screen; call
  it in `finally`. Exit and HUP, TERM, QUIT and TSTP also restore them;
  those signals then retain their previous action. A suspended program
  remains in cooked mode on resumption; it may call start again.
- `interrupts()`: opt in to KeyboardInterrupt on SIGINT during plain
  blocking I/O, without changing terminal modes or output. It changes
  only the default SIGINT disposition; an inherited ignored signal stays
  ignored. Interrupted socket I/O and input() raise KeyboardInterrupt;
  subprocess.run reaps its child before raising a pending interrupt.
  CPU-only loops do not check the flag. Full-screen start() overrides
  this with its Ctrl-C key event until stop(). CPython already raises
  KeyboardInterrupt, so its twin is a no-op.
- `size() -> list[int]`: `[rows, columns]`, with 24 by 80 as fallback.
- `key(milliseconds: int) -> str`: waits at most that long (-1 waits
  indefinitely). Empty means timeout; `EOF` means closed input. A printable
  code point is returned as itself. Named keys are `ENTER`, `BACKSPACE`
  (both BS and DEL), `DELETE`, `TAB`, `ESCAPE`, `UP`, `DOWN`, `LEFT`,
  `RIGHT`, `HOME`, `END`, `PGUP`, `PGDN`, `CTRL-A` through `CTRL-Z`
  (Enter, Tab and Backspace take precedence), and `RESIZE` for SIGWINCH.
  Unknown escape sequences return `UNKNOWN`. Escape has a 60 ms
  continuation timeout. CSI and SS3 xterm/screen/console spellings are
  accepted, with termcap key capabilities when available. `decode(str)`
  decodes a complete sequence without reading; it uses the fixed spellings.
  Ctrl-C is an event while reading keys; during blocking I/O it interrupts
  the operation on trinix (InterruptedError); on CPython it queues an event.
  Use a bounded I/O timeout and poll keys between reads for portable cancellation.
- `frame(str)`: submits the composed frame with one write in the normal
  case, completing a short write if necessary. It also works with pipes.
  All the following output helpers return strings without writing:
  `move(row, column)` (zero based), `clear()`, `style(fg, bg, bold)`
  (0..7, -1 default), `inverse()`, `alternate(bool)` and `cursor(bool)`
  (true shows it).
- `columns(str)` counts code points; `cut(str, start, count)` slices in
  code points, clamping negative start/count to zero. On trivm a code
  point is a tryte; on riscv64 the helpers decode UTF-8. Each code point
  occupies one column by this module's contract, including combining and
  East Asian characters; this is not Unicode display-width calculation.
- `view(text, width, height, offset)` wraps physical lines by words
  (a break lands on the last space that fits and drops the spaces at
  it; a word longer than the width is split at the width, so no row
  is ever wider than width and nothing is cut off) and renders
  height rows at row zero. Offset is rows back from the bottom, clamped
  at the first row. `status(text, width)` clips and pads a single line.
  Both replace terminal control characters with spaces, so model/tool
  text cannot inject escapes. Reserve a column to avoid terminal wrapping.
- `paint(lines, styles, width, height, offset)` is view for a
  list[str] of lines, each drawn in its style: `styles[i]`, a string from
  style() or inverse() (empty, or past the end of styles: the default).
  The lines are cleaned as view's text; the styles are the caller's.
- One history line editor belongs to the session: `line(key)` updates it
  and returns `submit`, `eof`, `cancel`, or empty. `text()` gets its text;
  A text may hold newlines: `start()` turns on the terminal's bracketed
  paste, so a pasted block arrives between the keys `PASTE` and
  `PASTE-END`, and within it Enter (and Tab) are text; `ALT-ENTER` adds
  a newline by hand; `pasting()` tells whether a paste is coming in (a
  caller may skip its redraws until it ends). `start()` and `stop()`
  turn bracketed paste on and off.
  `editor(width)` renders a horizontally scrolling line (a newline shows
  as one mark) with an inverse
  cursor. Enter submits; Ctrl-D/EOF exits; Ctrl-C cancels and clears;
  `RESET` clears after submission. Left/Right, Home/End (Ctrl-A/E),
  Backspace/Delete, Ctrl-U/K and Up/Down history work. History retains
  1000 distinct consecutive submitted lines and a draft while browsing;
  lines beginning with a space are not kept. `history()` returns a copy,
  oldest first, and `sethistory(list[str])` replaces it and clears the
  editing line, so a program can load and save it.
- `answer(key)` is a nonblocking yes/no/all widget: returns `y`, `n`, `a`
  or empty for another key. It accepts uppercase; Escape, Ctrl-C, Ctrl-D
  and EOF decline. The caller draws the question and waits for keys.

Compose view, status and editor with move/style, then call frame once.
Use size again after RESIZE, and stop in a finally block. The library
has one terminal session and editor per process; start/stop retain history.

## time: clocks and sleep

`import time` gives whole seconds: Tryton v1 has no floats
(docs/TRYTON.md), so where CPython returns a float these return `int`,
as `settimeout` already takes whole seconds. `strftime`/`gmtime` are
out: a `struct_time`'s named fields have no honest type in v1.

- `time() -> int`: seconds since 1970-01-01 UTC.
- `monotonic() -> int`: seconds on a clock that never goes back; the
  origin is power-on, so only differences mean anything.
- `sleep(seconds: int)`: sleeps; a negative value raises ValueError.
  Under `term.interrupts()` a pending Ctrl-C raises KeyboardInterrupt
  from it, as from `input()`; another caught signal ends the wait early
  and the sleep resumes.

The test is tests/ty/times.ty; the KeyboardInterrupt path is
os/lib/tytime.c through tyexc.c's flag.

## random: CPython's MT19937, integer draws only

`import random` is CPython's generator, not a library lookalike: the
same MT19937 initialization and twisting as `_randommodule.c`. `seed(n)`
takes the absolute value of the int and splits it into 32-bit words,
least significant first, through `init_by_array`; negative seeds and
seeds wider than 32 bits therefore match CPython. Without a seed the
state is initialized from 624 words of `os.urandom`, little endian, as
CPython's module object is.

- `getrandbits(k) -> int` returns the same bits in the same order as
  CPython. `randrange(stop)` and `randrange(start, stop[, step])`,
  `randint(a, b)`, `choice(seq)` for a list or str, `shuffle(list)` and
  `sample(list, k)` use CPython's `_randbelow`: enough bits, retrying
  while the result is out of range. `sample` also uses CPython's two
  algorithms and the same size boundary, so seeded sequences agree even
  where the number of underlying draws matters. Error strings match
  CPython for an empty sequence or range and a sample larger than the
  population.
- A Tryton int is 27 trits. `k` up to 41 always fits. For `k == 42` a
  result above ±3812798742493 raises OverflowError; `k > 42` raises it
  always. `randrange`/`randint` do not have this limit when their bound
  fits the word: rejection compares the high and low 32-bit parts before
  composing a 42-bit candidate, so no out-of-range candidate is formed.
- `random()`, `uniform()` and the float distributions (`triangular`,
  `betavariate`, `expovariate`, `gammavariate`, `gauss`,
  `lognormvariate`, `normalvariate`, `vonmisesvariate`, `paretovariate`,
  `weibullvariate`) are compile-time errors naming the missing float
  type. `getstate`/`setstate` are not in v1.

The runtime is os/lib/tyrandom.c; the compiler table is os/bin/ty/random.c. Its 32-bit arithmetic is exact on both
machines: results are reduced modulo 2^32, multiplication is done in
16-bit halves so no intermediate leaves the 27-trit range. The fixed
seed vectors and both sample algorithms are in tests/ty/randoms.ty;
tests/ty/snake.ty uses seeded `choice` for food.
