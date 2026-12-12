# Tryton (draft)

Tryton is a Python-like language for trinix. This is a draft: part 1
says what v1 does, part 2 lists open questions. The syntax,
the typing and the name itself are open (part 2).

This program is tests/ty/demo.ty; the output below is what trinix
prints, and CPython prints the same.

```python
def fib(n: int) -> int:
    a, b = 0, 1
    for i in range(n):
        a, b = b, a + b
    return a

words: list[str] = []
for w in "the quick brown fox".split():
    words.append(w.upper())
print(fib(30), words, sep=" | ")
print(f"-7 // 2 = {-7 // 2}, -7 % 2 = {-7 % 2}")
print(tdot(13, -13), tsum(40))
```

```
$ ty demo.ty
832040 | ['THE', 'QUICK', 'BROWN', 'FOX']
-7 // 2 = -4, -7 % 2 = 1
-3 4
```

## Part 1: what v1 does

### The rule: a Tryton program is a Python 3 program

Every v1 program is valid Python 3 and prints exactly what CPython
prints. A construct that v1 cannot compile with Python's meaning is a
compile-time error, never a silent difference. This bounds the scope,
and the host's `python3` is the test oracle (tests/ty/run.sh).

The ternary builtins (`tsum`, `tdot`, ...) are not Python builtins. For
the host side of the tests, tests/ty/tryton.py computes them digit by
digit in balanced ternary and tests/ty/pyrun.py injects them before
running the program. `tryton` is also a module (`from tryton import *`,
`import tryton`) with base-27 names and the byte view of files
(docs/TRYTON-LIB.md); tests/ty/tryton.py is it for CPython.

### Using it

```
ty FILE.ty [args]        compile and run
ty -c FILE.ty [-o prog]  build an executable (default: FILE without .ty)
ty -C FILE.ty            print the generated C
```

`ty` is /bin/ty. It writes C to /tmp, then runs `cc` (trc, tas, tld,
linked with libc.a, which contains the Tryton runtime).

### How it works (a change from the first plan)

The first plan said "a compiler to tas". v1 compiles to C instead, and
trc compiles that C. This reuses trc's register allocation, its
inlined bit operators and its ternary builtins, and keeps `ty` small.
A later version can emit tas directly if trc's output turns out to be
the bottleneck.

- The compiler (os/bin/ty/) is written in the C subset trc compiles,
  so it builds and runs inside trinix, and on the host with the system
  `cc` for the tests.
- The runtime is os/include/tryton.h and os/lib/ty*.c, part of libc:
  tyrt.c (ints, strs, printing), tylist.c, tystr.c, tybytes.c, tyexc.c
  (exceptions, sys), tylib.c (open().read(), tnn), tynet.c (socket,
  select), tyio.c (makefile, files), tyhttp.c (urlopen), tygc.c (the
  collector), tydict.c (dict, set), tyfile.c (open), tyos.c (os,
  shutil), typroc.c (subprocess), tyjson.c (json); hashlib is
  ports/tls/tyhash.c, sqlite3 ports/sqlite/tysql.c (in libsqlite3.a with
  SQLite, linked when a program imports sqlite3).
  On the host it builds with `cc -idirafter os/include`; there the
  ternary builtins are computed trit by trit in C.
- Python evaluates operands and arguments left to right, but trc
  pushes call arguments right to left. When a later operand may have
  a side effect (it calls a function), ty first stores the operands in
  temporaries with the comma operator: `(_t1 = a, _t2 = f(), g(_t1, _t2))`.
- Memory is collected: see "Memory" below.

### Types

Typing is static. The types are:

| Tryton    | C          | notes |
|-----------|------------|-------|
| `int`     | `long`     | one 27-trit word: ±(3^27−1)/2 = ±3 812 798 742 493 |
| `bool`    | `long`     | `True`/`False`; prints as Python does; `True + 1` is an int |
| `str`     | `char *`   | immutable, one code point per tryte on trivm, UTF-8 on riscv64 |
| `list[T]` | `TyList *` | T is any of these types, nested lists too |
| `bytes`   | `TyBytes *`| immutable, one byte (0..255) per element, NULs too |
| `tuple[A, B, ...]` | `TyList *` | a fixed shape: `tuple[str, int]`; a TyList of that length |
| `dict[K, V]` | `TyDict *` | insertion order, as CPython's; see "dict and set" |
| `set[T]`  | `TyDict *` | a dict without values; its order is never shown |
| exceptions | `TyExc *` | `ValueError`, `OSError`, a program's own `class E(Exception)` ... |
| `None`    |            | only as the result of a function that returns nothing |
| `Model`   | `TyModel *`| a tnn network (`struct tnn_model`), see docs/TRYTON-TNN.md |
| `socket.socket` | `TySock *` | see "Networking" |
| (a response) | `TyResp *` | what `urllib.request.urlopen` returns |
| `typing.BinaryIO`, `typing.TextIO` | `TyFile *` | a socket's `makefile()` in bytes or str |
| `ssl.SSLContext` | `TyCtx *` | `ssl.SSLSocket` is a `socket.socket` (docs/TRYTON-NET.md) |
| `sqlite3.Connection`, `sqlite3.Cursor` | `TyQCon *`, `TyQCur *` | see docs/TRYTON-LIB.md "sqlite3" |

- Parameters and results of `def` need annotations:
  `def f(a: int, s: str) -> int:`, and `-> None` for a function that
  returns nothing. Trailing parameters may have defaults
  (`def f(a: int, b: int = 3) -> int`). A default is evaluated once
  each time the `def` statement runs, in the scope that encloses it, as
  in CPython. A mutable default (a list, dict or set, also inside a
  tuple) is a compile-time error: CPython would share that one object
  between calls. `*args` and `**kwargs` are compile-time errors.
  Calls take positional and keyword arguments in either order by name
  (`f(1, b=4)`, `f(b=4, a=1)`); argument expressions are evaluated
  left to right in the source. A missing argument, a repeated or
  doubly-bound one, an unknown keyword or too many positional arguments
  is a compile-time error with CPython's message.
- A local variable takes the type of its first assignment (in the
  order of the source text). Assigning a value of another type later is
  an error.
- An empty list has no element type of its own: write
  `xs: list[int] = []`, or use `[]` where the type is known (an
  argument, a `return`, an assignment to a typed variable or item).
  The same holds for `{}`, `set()` and `dict()`.
- Module-level variables are globals. As in Python, a function that
  assigns one needs `global x`; without it the name is a local. A local
  that is read before its first assignment in the source text is a
  compile-time error. One that is assigned first in the text but read
  first at run time (a branch not taken) reads as 0, `""` or an empty
  list where Python raises UnboundLocalError.
- A function with a result type that ends without `return` stops the
  program with a TypeError (Python would return None, which v1 cannot
  represent).
- `int` has no bignums. Arithmetic wraps modulo 3^27, as the machine
  does; Python would grow the number instead. Programs that stay within
  ±3.8e12 print the same as Python.
- Bit operators `& | ^ ~ << >>` have Python's two's-complement meaning
  for values within ±2^40 (trc's window, docs/TOOLCHAIN.md).
- No floats in v1: a ternary double would not print like Python's repr.
  `/` is a compile-time error that suggests `//`.

### Python semantics where C differs

- `//` and `%` floor (`-7 // 2 == -4`, `-7 % 2 == 1`); C truncates.
- `**` is integer power; a negative exponent is a runtime error.
- `and` / `or` return one of their operands (`0 or 5` is 5,
  `"" or "x"` is `"x"`). Both operands must have the same type unless
  the result is only used as a condition.
- Comparisons chain: `a < b < c` evaluates `b` once.
- Operands and arguments are evaluated left to right (trc pushes C
  arguments right to left; ty uses temporaries when it matters).
- Negative indices count from the end; slices `s[a:b:c]` clamp like
  Python's.
- `xs += ys` and `xs *= n` change the list in place, so other names
  for it see the change.
- `for x in xs` sees elements appended during the loop; the loop
  variable keeps its last value after the loop; `range(...)` is
  evaluated once.
- Truth: 0, `""` and `[]` are false.
- `print` evaluates all its arguments before it writes anything.
- Errors that Python raises (index out of range, division by zero,
  `int("x")`, `pop` from an empty list, a failed `assert`) are
  exceptions with Python's class and message (Python 3.15's texts:
  `division by zero`, `list.index(x): x not in list`, ...). Uncaught,
  they print the last line of a traceback (`IndexError: ...`) to stderr
  and exit with status 1; the output written before stays.
- Operands that can raise (indexing, `//`, `%`, calls) are evaluated
  left to right like those with side effects, so `[xs[9], 1 // 0]`
  raises IndexError, as in Python.

### Statements

`def`, `return`, `if`/`elif`/`else`, `while` (with `else`), `for x in range(...)`,
`for x in list`, `for c in str`, `for b in bytes`, `for k, v in pairs`,
`for ... in ... else` (the `else` runs when `break` did not leave the
loop), `break`, `continue`, `pass`, assignment, annotated assignment
(`x: int = 0`), augmented assignment (`+= -= *= //= %= **= &= |= ^= <<=
>>=`), parallel assignment of names and items (`a, b = b, a + b`),
unpacking (`q, r = divmod2(a, b)`, `(a, b), c = ...`), `global`,
`assert`, `try`/`except`/`else`/`finally`, `raise`, `with`, `del d[k]`
and `del xs[i]`,
`class E(Exception): pass`, `import`, expression statements, and
`if __name__ == "__main__":`.

### Modules and imports

A program can split over files. Imports still come first in each file
(after its docstring); an import anywhere else, including inside a
function, is a compile-time error.

```python
import board as b
from board import WIDTH, Piece as PieceT, make
from board import *
```

- `import name` first looks for one of Tryton's built-in modules (they
  keep their names, so a file cannot shadow `sys`, `json` or `term`).
  Otherwise it looks for `name.ty`, then `name.py`, in each of: the
  importing file's directory, the main program's directory, each
  colon-separated directory of `TRYTONPATH` (like Python's
  `PYTHONPATH`), and the system directory `/usr/share/tryton`, where
  the base install puts the shared modules (`fcgi`, `web`; see
  docs/TRYTON-WEB.md). The first hit wins, so a module of your own
  shadows a system one. A missing module is a compile-time error
  beginning with CPython's `No module named 'name'` and listing the
  paths searched. Dotted
  module names and packages (directories with `__init__.ty` or
  `__init__.py`) are not in v1; importing one is a compile-time error
  naming it.
- `import name as alias` works for the program's modules and the
  built-in ones. `from name import a, b as c` imports functions,
  globals, exception classes and constants. `from name import *`
  imports the public names (those not starting with `_`), or the names
  of `__all__` when it is a module-level list of string literals. A
  missing name is a compile-time error with CPython's `cannot import
  name ...` wording.
- A module is compiled once into the same binary. Its top-level code
  runs once, at its first import, in CPython's order (a diamond import
  does not run it again). In that code `__name__` is the module's name;
  in the main program it is `"__main__"`, so the usual
  `if __name__ == "__main__":` works.
- A circular import is a compile-time error naming the cycle. CPython
  allows some cycles by exposing a partially initialized module; the
  static compiler does not.
- `from m import x` copies the binding when the import runs, as in
  CPython: if `m.x` is rebound later, `x` still refers to the old
  object or value. Mutating an object referred to by either name is of
  course visible through both. `m.x` reads the module's current global;
  `m.x = ...` (and `m.x += ...`) assigns that global, with the static
  type it already has. Tryton cannot add a new attribute to a module or
  rebind a function or class through one.
- Exception classes can be raised in one module and caught in another,
  directly or under an alias. As elsewhere in v1, their names form one
  program-wide namespace: two modules cannot define unrelated classes
  of the same name.

`ty main.ty` and `ty -c main.ty` both put every module in the one
generated program; there is no module loading at run time.

### Expressions

- Literals: integers (decimal, `0x`, `0o`, `0b`, `_` separators),
  `True`, `False`, strings in single, double or triple quotes with the
  usual escapes, adjacent literals concatenated, and f-strings with
  `{expr}` fields (`{{` and `}}` for braces, `!s` and `!r` for conversions,
  and literal text format specs).
- Lists: `[a, b, c]`, `xs[i]`, `xs[a:b:c]`, `xs + ys`, `xs * n`,
  `x in xs`, `==`/`!=` (element-wise).
- bytes: `b"..."` (also `rb`, adjacent literals, `\x`, octal and the
  other escapes; ASCII characters only, as in Python), `b[i]` (an int),
  slices, `+`, `* n`, comparisons, `in` (a byte value or a subsequence).
- Tuples: `(a, b)`, `(a,)`, `t[0]` and `t[-1]` (constant indices),
  `len(t)`, `==` and ordering element by element.
- Strings: `s[i]`, slices, `+`, `* n`, comparisons, `in`.
- Dicts and sets: `{k: v, ...}`, `{a, b}`, `d[k]`, `in`, `==`; sets
  also `| & - ^` (see "dict and set").
- Operators: `+ - * // % **`, unary `- + ~`, `& | ^ << >>`,
  `== != < <= > >=` (chained), `in`, `not in`, `and`, `or`, `not`,
  `x if c else y`.

### Builtins

- `print(*args, sep=" ", end="\n")`
- `len`, `str`, `int` (of a str, int or bool), `bool`, `repr`, `abs`,
  `min`, `max` (two or more arguments, or one iterable), `sum`, `sorted`,
  `any` and `all` (of a generator expression),
  `ord`, `chr`, `list` (of a str, bytes, list or iterator), `bytes` (`bytes()`,
  `bytes(n)`, `bytes(list[int])`, `bytes(s, "utf-8")`), `isinstance` and
  `type(e).__name__` (for exceptions).
- `enumerate(xs)`, `enumerate(xs, start)`, `zip(a, b)`, `zip(a, b, c)`
  and `reversed(seq)` return one-shot iterators, as CPython does; `start`
  may also be the keyword `start=`. Their inputs are lists, strings,
  bytes, `range(...)` and these iterators themselves (`zip` stops at the
  shortest input; `reversed` takes a list, str, bytes or range). A `for`
  loop consumes them one element at a time, without building a list;
  `list`, `sorted`, `sum`, `min` and `max` consume the rest of one.
  They have no `len()`.
- List methods: `append`, `extend`, `pop()`, `pop(i)`, `insert`,
  `index`, `reverse`, `sort`, `copy`.
- Str methods: `join`, `split()`, `split(sep)`, `split(sep, maxsplit)`, `strip`, `lstrip`,
  `rstrip`, `upper`, `lower`, `startswith`, `endswith`, `find`,
  `replace`, `isdigit`, `isalpha`, `isspace`, `index`, `count`, `encode`
  and `format`. `find`, `index` and `count` accept optional positional
  start and end bounds in code points.
  `upper`, `lower`,
  `isdigit` and `isalpha` know only ASCII; given other letters they stop
  with NotImplementedError instead of answering differently from
  Python. White space is Python's (`split()`, `strip()`, `isspace`).
- Text format specs support a one-character fill, `<`, `>` or `^`
  alignment, width, precision and optional `s`. Use these with
  `format(s, spec)`, positional string fields in `str.format()` or
  f-strings, including fields converted by `!s` or `!r`. The `%`
  operator supports `%s`, `%r`, `%c` and `%%`, with positional operands,
  widths, and string precisions. Width and precision count code points.

### String representation

A str is a NUL-terminated `char *`. On trivm each character occupies
one tryte (code points 1 through 9841), so length and offsets use the
native representation directly. On riscv64 a str holds UTF-8 and can
represent all nonzero Unicode scalar values. Keeping UTF-8 lets the
runtime pass text directly to libc, the filesystem and SQLite and keeps
ASCII strings one byte per character. Length and search positions count
UTF-8 leading bytes. Iteration and slicing use sequential cursors
with a single-byte path for ASCII. No per-string index or extra
allocation is needed for literals, comparisons or dict keys. A
well-formed UTF-8 byte sequence sorts in code point order and uniquely
identifies the string.

A string cannot contain NUL. `"\0"` is a compile-time error and
`chr(0)` stops with ValueError. On riscv64, malformed UTF-8 from a
text file, stdin or a socket raises UnicodeDecodeError. Buffered files
and sockets report a malformed sequence when the read reaches it, with
offsets relative to that sequence. Use binary mode to work with the original bytes.

### bytes

A bytes holds one byte (0..255) per element, NULs included (a str
cannot hold NUL). Methods: `decode`, `hex`, `find`, `index`, `count`,
`split()` / `split(sep)`, `join`, `strip`, `lstrip`, `rstrip`,
`startswith`, `endswith`, `replace`, `upper`, `lower`, `isdigit`,
`isalpha`, `isspace`, and `bytes.fromhex(s)`. Arguments are bytes
(Python also takes a byte value in some of them; v1 does not).

`s.encode(encoding, errors)` and `b.decode(encoding, errors)` convert
between str and bytes; both arguments are optional and positional (no
keywords in v1). The encodings are UTF-8 (the default), ASCII and
Latin-1, under CPython's names and the usual aliases in any case
(`utf8`, `us-ascii`, `latin1`, `iso-8859-1`, `l1`, ...); another name
raises LookupError. Errors are `strict` (the default: UnicodeDecodeError
or UnicodeEncodeError, CPython's messages), `ignore` (the bad bytes or
characters left out) or `replace` (U+FFFD for each bad run when
decoding, `?` for each character when encoding); another handler name
raises LookupError when an error needs it, as in CPython. Latin-1 maps
bytes 0..255 to the same code points (the HTTP header's encoding).
On trivm decoding a scalar above 9841 raises ValueError, U+FFFD
included: `replace` decoding works on riscv64 only.
Decoding NUL stops with ValueError on both machines. On riscv64 UTF-8
encoding copies the existing bytes and UTF-8 decoding keeps the
validated bytes. `print(b)`, `str(b)` and f-strings show `b'...'` as
Python does.

### Tuples

Tuples have a fixed shape that is part of the type:
`def divmod2(a: int, b: int) -> tuple[int, int]: return a // b, a % b`.

- `q, r = divmod2(7, 2)`, `for name, n in pairs:`, nested targets
  `(a, b), c = ...`; the counts must match when compiling.
- `t[0]`, `t[-1]`: the index must be a constant, since the elements'
  types differ. No slices, `+`, or `in` on tuples in v1.
- A tuple whose elements are all of one type iterates as a list does:
  `for f in ("a", "b"):`, and in a comprehension. One with mixed types
  is a compile-time error.
- They print as Python's (`('a', 1)`, `(7,)`), compare element by
  element, can be list elements (`list[tuple[str, int]]`, sorted as in
  Python) and contain lists (the list stays mutable).
- An empty tuple `()` and `tuple[int, ...]` are not in v1.

### dict and set

```python
def count(words: list[str]) -> dict[str, int]:
    n: dict[str, int] = {}
    for w in words:
        n[w] = n.get(w, 0) + 1
    return n

d = count("the cat and the dog".split())
del d["cat"]
d["cat"] = 9
print(d, sorted(d), d.keys())
print(sorted({"pear", "fig"} | {"kiwi"}))
```

```
{'the': 2, 'and': 1, 'dog': 1, 'cat': 9} ['and', 'cat', 'dog', 'the'] dict_keys(['the', 'and', 'dog', 'cat'])
['fig', 'kiwi', 'pear']
```

- `dict[K, V]`: K is int, bool, str, bytes or a tuple of them (a list,
  dict or set key is a compile-time error, Python's `unhashable type`);
  V any type. Entries keep insertion order exactly as CPython's: setting
  an existing key keeps its place, a deleted and re-added key goes to
  the end. `d[k]`, `d[k] = v`, `d[k] += v`, `del d[k]`, `k in d`,
  `len`, truth, `==`/`!=`, `str`/`repr`/`print` as CPython's, `for k
  in d`, `for k, v in d.items()`, `list(d)`, `sorted(d)`. Methods:
  `get(k, default)`, `setdefault(k, v)`, `pop(k)`, `pop(k, default)`,
  `popitem()`, `keys()`, `values()`, `items()`, `update(d2)`, `clear()`,
  `copy()`; `dict()` (typed by its context) and `dict(d)`.
- `d.get(k)` and `d.setdefault(k)` (one argument) can give None, which
  v1 cannot hold: they are compile-time errors; give a default.
- `keys()`, `values()` and `items()` are views, as in CPython: they see
  later changes, print as `dict_keys([...])`, and take `len`, `in`,
  `for`, `list()`, `sorted()`, `sum()` (of values); comparing views is
  not in v1.
- A key of type int does not take a bool: CPython would store `True` as
  the key and print it so (compile-time error).
- Errors are CPython's: `KeyError` with the key's repr as its text
  (`KeyError: 'x'`, also for `raise KeyError("x")`), `RuntimeError:
  dictionary changed size during iteration` when a loop's dict grows or
  shrinks, `popitem(): dictionary is empty`.
- `set[T]`: `{a, b}`, `set()`, `set(xs)` (a list, str, set, dict or its
  keys), `add`, `discard`, `remove` (KeyError), `update`, `union`,
  `intersection`, `difference`, `symmetric_difference`, `issubset`,
  `issuperset`, `clear`, `copy`, `in`, `len`, `==`, `| & - ^` and `|=`
  ... (in place), `sorted(s)`. CPython shows a set's elements in hash
  order (random for str), so printing a set, iterating over it,
  `list(s)` and `s.pop()` are compile-time errors: use `sorted(s)`.
- **How it works.** A TyDict (os/lib/tydict.c) is CPython's compact
  dict: an array of entries (live flag, hash, key, value) in insertion
  order and an open-addressed index into it. Keys hash and compare by
  the table's type code (`"Dsi"` is dict[str, int]); views are the same
  TyDict typed as a view. The entry array is scanned by the collector,
  the index (numbers only) is not.

### Comprehensions

```python
empty = [(r, c) for r in range(h) for c in range(w) if grid[r][c] == 0]
squares = {x: x * x for x in range(5)}
parities = {x % 2 for x in nums}
nested = [[0 for _ in range(w)] for _ in range(h)]
total = sum(x * x for x in nums)
```

- List, dict and set comprehensions have CPython's clauses: any number
  of `for` clauses and `if` filters, tuple unpacking in a `for` target
  (`for k, v in d.items()`), and nesting. The element expression gives
  the result its static type (`list[T]`, `dict[K, V]`, `set[T]`).
- As in Python 3, the loop variables are local to the comprehension:
  they shadow an enclosing name but never write it. A comprehension can
  read the enclosing function's locals and the module's globals. The
  outermost iterable is evaluated before the first target is bound, as
  CPython does.
- A generator expression is in v1 only as the sole argument of `sum`,
  `any`, `all`, `min`, `max`, `sorted`, `list`, `set` or `str.join`.
  `any` and `all` compile to a loop that returns at the first decisive
  element. The other calls consume the whole iterator at once, so it
  is lowered to a list comprehension. A generator expression anywhere
  else (including assignment to a name) is a compile-time error naming
  it; `yield` and generators remain out of v1.
- **How it works.** Each comprehension becomes one generated C function
  `tycompN` before the program's functions. A list comprehension's
  function builds `_out` with `ty_lnew`, a dict or set comprehension's
  with `ty_dnew`; the `for` clauses use the same code as a `for`
  statement and the filters are C `if`s. An `any`/`all` generator has
  no `_out`: its helper returns at the first decisive element. Loop
  targets are locals with a per-comprehension `cN_` prefix, so they
  cannot overwrite an enclosing variable. Enclosing locals the
  comprehension reads are passed as parameters; globals are read
  directly. If the enclosing function has a closure environment, the
  helper receives it (and the environment above it) as hidden
  parameters, so a captured variable is read in its cell rather than
  copied. A nested comprehension is a second helper called by the
  first, with the outer target passed the same way. The result and its
  temporaries stay in C locals and arguments while the collector runs,
  including under `TY_GCSTRESS=1`.

### Nested functions and nonlocal

```python
def counter() -> int:
    x = 0
    def inc() -> int:
        nonlocal x
        x += 1
        return x
    inc()
    return inc()
```

A `def` inside a function (including in one of its blocks) introduces a
nested function. It can be called by name in the enclosing function and
inside itself, so recursion works, and nesting may be several levels
deep. It reads enclosing locals as CPython closures do: the value in
the cell at call time, not a copy made at the `def`. `nonlocal x` makes
an assignment write the nearest enclosing binding, with CPython's
compile-time errors for a parameter or global of the same name, a name
with no enclosing binding, a declaration after an assignment, and a
declaration at module level.

Tryton still has no function values: a nested function cannot be passed
as an argument, stored in a variable or list, or returned. Using one as
a value is the same compile-time error as using any other function as a
value. Its lifetime question is therefore simple: the only calls are
made while an enclosing call is active, so the captured frame cannot be
outlived by a closure value.

**How it works.** C has no closures, so a function with nested functions
builds a `TyEnv` (os/lib/tyenv.c): a heap object holding one word cell for each of its
parameters and locals (conservatively, whether or not a nested function
reads them) and a link to the enclosing environment. A nested function
takes the environment of its parent as a hidden first parameter. A use
of a captured variable is a typed lvalue in that chain (`_pe->v[i]` or
`ty_envup(_pe, n)->v[i]`), so reads see the current value and `nonlocal`
writes the same cell. The environment is scanned by the collector, so
captured lists, strings and other references stay alive under
`TY_GCSTRESS=1`. Comprehension helpers receive the same environment
pointers, so comprehensions can read captured variables and call nested
functions too.

### Exceptions

```python
class NetError(Exception):
    pass

def check(n: int) -> int:
    if n < 0:
        raise ValueError(f"negative: {n}")
    return n

try:
    print(check(-1), [1, 2][5])
except (ValueError, IndexError) as e:
    print(type(e).__name__, e, repr(e))
else:
    print("no error")
finally:
    print("cleanup")
```

```
ValueError negative: -1 ValueError('negative: -1')
cleanup
```

- `try` with any number of `except E`, `except E as e`, `except (A, B)
  as e`, a last bare `except:`, `else`, `finally`; `raise E`,
  `raise E("message")`, `raise e`, a bare `raise` inside an except
  block. `return`, `break` and `continue` leave a `try` through its
  `finally` blocks, in Python's order, and a `return` in a `finally`
  replaces the exception.
- The classes and their hierarchy are CPython's: BaseException,
  SystemExit, KeyboardInterrupt, Exception, ArithmeticError,
  ZeroDivisionError, OverflowError, AssertionError, AttributeError,
  LookupError, IndexError, KeyError, NameError, UnboundLocalError,
  RuntimeError, NotImplementedError, RecursionError, TypeError,
  ValueError, UnicodeError and its Decode/Encode errors, MemoryError,
  EOFError, OSError with BlockingIOError, ChildProcessError,
  FileExistsError, FileNotFoundError, InterruptedError,
  IsADirectoryError, NotADirectoryError, PermissionError,
  ProcessLookupError, TimeoutError and ConnectionError
  (BrokenPipeError, ConnectionAbortedError, ConnectionRefusedError,
  ConnectionResetError); and socket.gaierror, socket.herror,
  urllib.error.URLError and HTTPError, ssl.SSLError,
  SSLCertVerificationError (also an SSLError and a ValueError, as in
  CPython; ssl.CertificateError names it), SSLZeroReturnError and
  SSLEOFError from their modules; io's UnsupportedOperation (an
  OSError and a ValueError) is raised but has no name to catch in v1.
- `class E(Base): pass` (or a docstring) at the top level of the module
  is the one form of class in v1; Base is any exception class,
  including a program's own. A module-level statement that uses the
  class before its `class` statement is a compile-time error (Python
  raises NameError there).
- An exception is a value: `e = ValueError("x")`, `errs:
  list[Exception]`, `raise e`. `str(e)`, `repr(e)`, `print(e)`,
  f-strings, `==` (identity, as in Python), `isinstance(e, C)`,
  `type(e).__name__`, `e.errno` (OSError) and `e.code` (HTTPError).
  `E()` takes no argument or one printable value; OSError and its
  subclasses also take `(errno, strerror)`, and `OSError(2, "...")`
  becomes FileNotFoundError, as in Python.
- Uncaught, an exception ends the program with the last line of a
  traceback on stderr and status 1; SystemExit with its status (or its
  message on stderr and status 1).
- Errors where Python would not raise at all are not exceptions: they
  stop the program at once, so that `except Exception` cannot hide a
  difference from CPython. These are the limits of v1: `upper()` of
  non-ASCII letters, `**` with a negative exponent (a float in
  Python), `chr(0)` and code points above 9841, a function with a
  result that ends without `return`, NUL read into a str, running out
  of memory.

**How it works.** The runtime (os/lib/tyexc.c) keeps a stack of
handlers. A `try` in the generated C pushes a `TyTry` (a `jmp_buf` and
a link) and calls `setjmp` in the function itself:

```c
ty_push(&_h1);
if (!setjmp(_h1.jb)) {
    ... the try body ...
    ty_pop(&_h1);
    ... the else body ...
} else {
    _t2 = ty_cur;
    if (ty_isa(_t2, "ValueError") || ty_isa(_t2, "IndexError")) { v_e = _t2; ... }
    else ty_raise(_t2);
}
```

`ty_raise` pops the top handler and `longjmp`s to it. A function that
mentions `setjmp` keeps all its variables in memory under trc
(tools/trc/regs.c), so locals assigned in the body keep their values
after the jump; functions without a `try` are compiled as before and
pay nothing. A `finally` is a second handler around the whole
statement; its body is written out on each way out: at the normal end,
on an exception (then raised again), and before every `return`,
`break` and `continue` that leaves the `try`, which also pop the
handlers between them and their target. A return value is computed
before that. Classes are names: the runtime has the builtin hierarchy
and `main` registers the program's own (`ty_defclass("NetError",
"Exception")`); `ty_isa` walks the bases. Exceptions are collected like other values.

The messages are CPython 3.15's (the host's python3 the tests run
against); older Pythons word a few differently (`integer division or
modulo by zero`), so tests/ty/exceptions.ty expects 3.15.

**Differences from CPython.** `except E as e` leaves `e` set after the
block (Python unbinds it; a later use is a NameError there); `e.args`,
`raise ... from`, exception chaining (`__context__`), tracebacks,
`except*`, and classes with bodies are not in v1. A bare `raise` is
only allowed inside the except block itself.

### The library: files, sys, os, shutil

docs/TRYTON-LIB.md: `open()` in text and byte modes (and what text
and byte files are on a machine of trytes), `sys` (argv, exit, stdin,
stdout, stderr), `os` and `os.path` (files, directories, links, stat,
the environment), `shutil.rmtree`, `copyfile` and `disk_usage`, `input()`, `subprocess.run`,
`hashlib`, `json` (typed by the program), `sqlite3` (rows typed by the program), `random` (CPython's seeded MT19937), and our own module `tryton`
(base-27 names, the byte view). `sys.argv[0]` is the
.ty file under `ty FILE.ty args`, the program under `ty -c`; a test's
input is tests/ty/NAME.stdin (else /dev/null).

### Memory

Values are collected by a mark-and-sweep collector over malloc
(os/lib/tygc.c; docs/TRYTON-MEMORY.md has the design, the options
weighed and why it is sound on trivm), so a program runs in memory
bounded by what it keeps: tests/ty/gc.ty allocates nearly three times
a process's 3^16 trytes, and nn/trilm/serve.ty answers request after
request in flat memory.

- Roots are found conservatively: the C stack up to `argv` (with the
  callee-saved registers, via `setjmp`) and the data and bss. Any word
  pointing into a block, from its header to one past its end, keeps
  it, so the generated C needs no bookkeeping. Text and bytes are
  never scanned; an int that equals an address can keep a block (late,
  never early).
- A collection runs once the blocks allocated since the last one reach
  the live size after it (at least 3^12 trytes), when malloc fails,
  and at `gc.collect()` (`import gc`; a statement only: CPython's
  count is not Tryton's, so using its value is a compile-time error).
- A tnn Model, libtnn's and the TLS library's memory are neither
  collected nor scanned. A socket collected while open has its fd
  closed. Tryton programs are single-threaded; so is the collector.
- `TY_GCSTRESS=1` collects before every allocation and poisons what it
  frees; `TY_GCSTATS=1` prints the counts on stderr at exit.

### Networking: socket, select, urllib.request

docs/TRYTON-NET.md: sockets, `socket.create_connection`, select,
`makefile()` files for line protocols, and `urllib.request.urlopen`
with streamed bodies (HTTP/1.1, chunked).

### Ternary builtins

Each is one machine instruction (trc's builtins, docs/TOOLCHAIN.md).
Arguments are ints taken as 27-trit words.

| Tryton       | trc        | result |
|--------------|------------|--------|
| `tsum(x)`    | `__tsum`   | the sum of x's 27 trits (−27..27) |
| `tdot(a, b)` | `__tdot`   | Σ aᵢ·bᵢ over the 27 trit pairs |
| `tmul(a, b)` | `__tmul`   | tritwise product |
| `tmin(a, b)` | `__tmin`   | tritwise minimum (ternary AND) |
| `tmax(a, b)` | `__tmax`   | tritwise maximum (ternary OR) |
| `tshl(x, n)` | `__tshl`   | shift by n trits; n < 0 shifts right, rounding (balanced); trits above 27 are lost |

### The tnn module (neural networks)

docs/TRYTON-TNN.md: `tnn` binds libtnn (ternary weights, TDOT on trit
planes, exact integers): `load`, `forward`, `dense`, the language-model
calls of nn/trilm/trilm.ty and serve.ty.

### Tests

`tests/ty/run.sh` (the `ty` suite of `make test`):

- Each `tests/ty/*.ty` runs under the host's `python3`
  (tests/ty/pyrun.py loads the ternary builtins from tests/ty/tryton.py
  and makes tests/ty/tnn.py importable) for the reference output and
  exit status. Programs run in tests/ty on the host and in /t in
  trinix, next to the data files they read (tests/ty/*.tnn, *.txt;
  tiny.tnn is a small hand-made model for the edge cases).
- One trinix boot then runs `ty` on every program. The outputs are read
  back from the disk image and must be identical, exit status included,
  and again under `TY_GCSTRESS=1` (except the long gc*.ty, whose heap
  is checked with `TY_GCSTATS=1` instead).
- The same boot checks `ty -c`, and that ty, rebuilt inside trinix with
  `cc /usr/src/bin/ty/*.c`, prints the same C as the host's ty.
- `NAME.args`, when there, holds the program's arguments (sys.argv).
  `TY_TESTS="a b" sh tests/ty/run.sh` runs only those programs.
- `tests/ty/net.sh` (the `tynet` suite) runs tests/ty/net/*.ty the same
  way in a boot with the NIC, against servers on the host
  (docs/TRYTON-NET.md).
- Each `tests/ty/reject/*.ty` is valid Python that v1 cannot compile
  with Python's meaning. `ty` must refuse it with the message named on
  its first line.

### trc limits met on the way

They are worked around in the generated C; trc itself is unchanged.

1. **Large literals.** trc takes integer literals above 3812728930269 for
   64-bit ones. tools/trc/lex.c compares the low 32 bits with
   3092938717, but a word holds 887·2^32 + 3162750941. Such a literal
   used as a `long` wraps: `3812798742493L` becomes 1613775486941.
   ty writes large literals as the sum of two halves.
2. **Code points in sources inside trinix.** trc reads a source
   character from 128 to 247 as the lead byte of a UTF-8 sequence. On
   the host that is right; inside trinix a file holds whole code
   points, so `"é"` (233) turned into a tab. ty on trivm writes
   non-ASCII characters as C escapes (`\351`, `\x436`). On a byte
   machine ty emits UTF-8 for non-ASCII text so trc can translate that
   text to the target's representation.
3. **Argument order.** Arguments are evaluated right to left, which
   C allows but Python does not; see the temporaries above.

### Not in v1

Floats, classes other than exception classes, dotted module names and
packages, `*args` and `**kwargs`, lambdas, generators,
`del` of a name and `bytearray`. Each one is a compile-time
error naming the construct.

## Decided (2026-11-27)

Settled by the defaults; they follow CPython as closely as
the static design allows:
- **Classes** (when they come): fields are declared by annotations in the
  class body (`x: int`), as in dataclasses; `__init__` assigns them.
- **`except E as e`**: the name is unbound after the block, as in
  Python; using it there is a compile-time error.
- **Floats**: no special case for timeouts; they wait for a real float
  type on the ternary FPU.
- **Networking next**: `socket.create_connection`, `makefile`, streaming
  `read(n)` (done, docs/TRYTON-NET.md), HTTPS (TLS client on the crypto
  port).
- **exec arguments**: the kernel takes 256 (ARG_MAX 19683 trytes); the
  `tld @LIST` file stays as it is harmless.

## Part 2: open questions

1. **Dynamic typing?** v1 is statically typed (annotations on `def`,
   inferred locals), which compiles to plain C words. Python itself is
   dynamic. Should Tryton stay static, add an `object`/`any` type for
   mixed lists and dicts, or go dynamic (tagged values, slower, closer
   to Python)?
2. **The name.** "Tryton" came with a question mark. Keep it? The file
   extension is `.ty` and the command is `ty`.
3. **Strict Python subset or not.** v1 promises "valid Python 3 that
   prints what CPython prints". Native ternary types (`trit`, `tryte`,
   balanced literals like `0t+-0`), wrap-around ints and tritwise
   operators would break that. Which matters more: the CPython oracle,
   or ternary-native syntax?
4. **Ternary operators as syntax.** v1 has functions (`tdot(a, b)`).
   Should there be operators for them, and which symbols?
5. **Integers.** Keep wrap-around at 3^27, trap on overflow, or add
   bignums (Python's meaning, slower)?
6. **Floats.** Add `float` on the ternary FPU (printed with the nearest
   decimal, which will not always equal CPython's repr), or wait?
7. **Memory.** Settled: a mark-and-sweep collector with conservative
   roots ("Memory" in part 1, docs/TRYTON-MEMORY.md).
8. **Backend.** Keep C through trc, or emit tas directly later?
9. **Errors for valid Python.** Static typing refuses some valid Python,
   such as reusing a name for a value of another type, or `[]` with no
   type in sight. Are compile-time errors acceptable there, or should
   such programs work?
10. **The shim import.** Should programs say `from tryton import *` so
   they run under plain `python3`, or should the ternary builtins stay
   implicit (v1 accepts both)?
11. **Next features**, in which order: classes, more modules
    (time), Unicode case tables for `upper`/`lower`/`isalpha` (v1
    stops on non-ASCII letters). Bytes, tuples, exceptions, sys,
    networking and dicts are done, and what pkg needs.
12. **The tnn API.** Functions plus read-only `Model` attributes, as
    above. `requant` returns a new list (libtnn works in place). Keep
    this shape, or make the functions methods (`m.forward(x)`) once
    classes exist? Should tnn grow float activations or a batch call
    (several images per `forward`), and should it later be written in
    Tryton itself over `tdot`, with C only for the inner loop?
13. **Classes.** Exception classes are `class E(Base): pass` only.
    General classes (fields, methods, `__init__`) need a decision on
    static typing of attributes: annotated fields (`x: int` in the class
    body, as dataclasses do), or inferred from `__init__`?
14. **`except E as e`.** Python unbinds `e` after the block; v1 keeps
    it. Make a later use a compile-time error (exact), or keep it (simpler)?
15. **Timeouts.** `settimeout` and `select` take whole seconds because
    there are no floats. Accept a float literal there only (`0.5`), or
    wait for floats?
16. **Networking scope.** Next: `socket.create_connection`, `makefile`,
    `http.server`-like serving, HTTPS (needs TLS from the dropbear
    crypto)? `urlopen` reads the whole body into memory; streaming
    `read(n)`?
