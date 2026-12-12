# TY(1)

## NAME

ty - the Tryton compiler

## SYNOPSIS

    ty FILE.ty [ARG...]
    ty -c FILE.ty [-o PROGRAM]
    ty -C FILE.ty

## DESCRIPTION

**ty** compiles Tryton, trinix's own language: a statically typed
subset of Python 3. Every Tryton program is a valid Python 3 program
and prints what CPython prints, so the same file runs with `python3`
elsewhere. What Tryton cannot do with Python's meaning is a
compile-time error that names the construct; it is never a silent
difference.

ty translates the program into C and has cc(1) build it, linked with
libc, which holds Tryton's runtime (and with `/usr/lib/libtls.a` when
the program uses ssl, urllib with HTTPS or hashlib, with
`/usr/lib/libsqlite3.a` when it imports sqlite3).

- `ty FILE.ty [ARG...]` compiles FILE.ty into a temporary program in
  /tmp, runs it with the ARGs and removes it. In the program,
  `sys.argv[0]` is FILE.ty, as under Python.
- `ty -c FILE.ty` builds a program and keeps it: FILE without `.ty`
  (FILE.out when the name does not end in `.ty`), or the name given to
  -o.
- `ty -C FILE.ty` prints the C on standard output and builds nothing.

Compile errors are printed as `FILE:LINE: error: message`.

### The language, in short

- Functions need annotations: `def f(n: int, s: str) -> int:`, and
  `-> None` for one that returns nothing. A local variable takes the
  type of its first assignment; an empty list, dict or set needs its
  type written (`xs: list[int] = []`).
- Types: `int` (a C `long`: on trivm one 27-trit word, about
  ±3.8·10^12; it wraps instead of growing), `bool`, `str` (one code point per character, up
  to 9841 on trivm), `bytes`, `list[T]`, `tuple[A, B]`, `dict[K, V]`,
  `set[T]`, exceptions and classes derived from Exception, files,
  sockets.
- Python's semantics where C differs: `//` and `%` floor, `**`,
  `and` and `or` return an operand, comparisons chain, operands are
  evaluated left to right, negative indices and clamped slices,
  exceptions with Python's classes and messages. An uncaught exception
  prints its last traceback line on standard error and exits with
  status 1.
- Statements: `def` (with default and keyword arguments, and nested
  functions with `nonlocal`), `if`, `while` and `for` (with `else`),
  `break`, `continue`, `pass`, assignment in all its forms, `global`,
  `assert`, `try`, `raise`, `with`, `del` of an item, `import`,
  `class E(Exception): pass`.
- List, dict and set comprehensions; a generator expression as the sole
  argument of `sum`, `any`, `all`, `min`, `max`, `sorted`, `list`, `set`
  or `str.join`.
- The program's own modules: `import name`, `import name as alias`,
  `from name import ...` find `name.ty` or `name.py` beside the
  importing file (docs/TRYTON.md "Modules").
- The library: `print`, `len`, `sorted` and the common builtins; the
  methods of str, bytes, list and dict; `open`, `sys`, `os`, `os.path`,
  `shutil`, `subprocess`, `json`, `hashlib`, `sqlite3`, `zlib`,
  `socket`, `select`, `ssl`, `urllib.request`, `urllib.error`, `time`,
  `random` (CPython's Mersenne Twister), `term`, `gc`, `typing`, the
  neural network module `tnn`, and the module `tryton`.
- The ternary builtins `tsum`, `tdot`, `tmul`, `tmin`, `tmax` and
  `tshl`, one machine instruction each on trivm (they are not
  Python's; the reference shows how to run them under CPython).

Not in this version: floats (`/` is an error that suggests `//`),
classes other than exceptions, lambdas and function values, generators
(`yield`; a generator expression only as above), `del` of a name,
`bytearray`, and numeric format specs (text ones work: fill, `<` `>`
`^`, width, precision). Values are freed by a garbage collector.

## OPTIONS

- **-c**: build a program instead of running it.
- **-o** *PROGRAM*: with -c, the program's name.
- **-C**: print the generated C.

The options come before FILE.ty, except -o, which may also follow it
under -c. Everything after FILE.ty is passed to the program.

## EXIT STATUS

When running a program, its own status, or 128 + N when signal N
killed it. Otherwise 0 on success; 1 for an error in the program; 2
for a wrong command line, a file that cannot be read, or C that cc
could not build (a bug in ty).

## ENVIRONMENT

Read by the runtime of every Tryton program:

- **TY\_GCSTRESS**: `1` collects garbage before every allocation and
  poisons what it frees, to find bugs.
- **TY\_GCSTATS**: `1` prints the collector's counts on standard error
  at exit.
- **PATH**: where cc is found.

## FILES

- `/tmp/tyPID.c`, `/tmp/tyPID`: the C and the program of a run,
  removed after it.
- `/usr/lib/libc.a`, `/usr/lib/libtls.a`, `/usr/lib/libsqlite3.a`: the
  runtime and the libraries ty links.
- `/usr/share/doc/examples/*.ty`: examples to read and run.
- `/usr/share/doc/reference/TRYTON.md`: the language;
  `TRYTON-LIB.md`, `TRYTON-NET.md`, `TRYTON-TNN.md` and
  `TRYTON-MEMORY.md` in the same directory: the library, networking,
  neural networks and the collector.

## EXAMPLES

    ty hello.ty
    ty wc.ty /etc/passwd
    ty -c server.ty -o server && ./server
    ty -C fib.ty | less

A whole program:

    def fib(n: int) -> int:
        a, b = 0, 1
        for i in range(n):
            a, b = b, a + b
        return a

    print(fib(30), tsum(40))

## STANDARDS

Not in POSIX. Tryton is defined by its reference,
/usr/share/doc/reference/TRYTON.md, as a subset of Python 3 with
CPython as the test oracle; Python 3.15's messages are the ones it
copies. Where a `str` cannot hold what Python's would (a code point
above 9841 on trivm, or NUL), the program stops with an error instead
of answering differently. `int` is the exception: it has no bignums
and wraps as the machine does, so only programs whose numbers stay
within a word print what CPython prints. The same program runs on
trivm and riscv64.

## SEE ALSO

cc(1), tnn(1), trilm(1), sqlite3(1)
