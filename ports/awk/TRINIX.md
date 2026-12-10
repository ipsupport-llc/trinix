# The One True Awk on trinix

The One True Awk, the second edition (UTF-8), from
https://github.com/onetrueawk/awk, tag 20261106 (commit
72e9b56caddb4a6f8d1405315a5183c26b8650a4), Lucent's MIT-style license
(LICENSE). The sources, awk.1, README.md and FIXES as upstream has them;
not the test directory. It is a package (pkg/recipes/awk.recipe), in the
default set (pkg/default), not part of the base: `/pkg/bin/awk`.

## Built files

Upstream builds the grammar with bison and then runs maketab on the
result. trinix has no yacc, so the three generated files are kept in
the port, made on the host once:

- `awkgram.tab.c`, `awkgram.tab.h`: `yacc -d -b awkgram awkgram.y` with
  Berkeley yacc (OpenBSD's usr.bin/yacc, whose skeleton is BSD-licensed,
  not bison's GPL one). It reports the same 44 shift/reduce and 85
  reduce/reduce conflicts as bison.
- `proctab.c`: maketab.c built with the host's cc, run on awkgram.tab.h.

Remake all three when awkgram.y changes. The program is main.c, so
Makefile.trinix links `awk` explicitly.

## What trinix lacks (`__trinix__`)

trinix's libc has no wide characters and no floating-point exception
flags. The port brings what awk needs, in files of its own:

- compat.h (included by awk.h): `MB_CUR_MAX`, `FOPEN_MAX`, the
  declaration of `srandom` (libc has it, `<stdlib.h>` does not say
  so), and `towupper`/`towlower` (compat.c: ASCII, Latin-1, Greek and
  Cyrillic; other code points keep their case).
- run.c: `toupper()` and `tolower()` use awk's own UTF-8 functions
  (`u8_rune`, `runetochar`) instead of `mbtowc` and `wctomb`; a byte
  that starts no UTF-8 sequence is copied unchanged.
- fenv.h: `feclearexcept` and `fetestexcept` do nothing, and libm does
  not set `errno` either; math.c's `exp`, `log`, `pow` and `sqrt` read
  the error from the result instead (`trinix_errno`): a NaN from
  numbers is out of domain, an infinity (or a 0 from `exp` or from
  `pow` of a nonzero base) from finite numbers out of range, and awk
  warns and gives 1, as upstream does where libm reports them.
- b.c: the POSIX classes (`[[:alpha:]]` and the others) are ASCII on
  both machines. libc's ctype calls every char from 128 up a letter
  (os/lib/ctype.c), which made `[[:alpha:]]` take every code point to
  U+4CE2 on trivm (`€` too) and the bytes 128..255 on riscv64; libc
  has no `iswalpha`. A range (`[а-я]`) takes other scripts.
- stdnoreturn.h: for compilers that say they are C11 (trc does not,
  and awk.h then defines `noreturn` empty).

## trivm (`__trivm__`)

A char is a whole code point on trivm (docs/TOOLCHAIN.md), so awk's
"UTF-8" is one char per character there, as sbase's libutf does it:

- `MB_CUR_MAX` is 1: `u8_rune` returns the char itself, so `length`,
  `substr`, `index`, `match`, the regular expressions and `printf %c`
  count and take characters.
- `runetochar` (`\u` escapes) and `wide_char_to_byte_str` (`printf %c`
  of a number) write the code point as one char; one beyond a tryte
  (above U+2671) becomes `?`.

On riscv64 text is UTF-8, as upstream has it (`MB_CUR_MAX` 4).

## Tests

tests/utils runs awk programs (fields, printf, regular expressions,
arrays, functions, getline, split, sub and gsub, Cyrillic text) in
trinix on both machines and compares every line with the same sources
built by the host's cc.
