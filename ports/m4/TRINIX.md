# m4 on trinix

OpenBSD's m4, usr.bin/m4 of OpenBSD's source tree at commit
3c04d8eee25a53e9799f866328a11d68012a6adf (2026-10-14, the GitHub
mirror openbsd/src). It is a package (pkg/recipes/m4.recipe), not
part of the base: `/pkg/bin/m4`.

The files taken are exactly those .upstream-files lists. parser.y
and tokenizer.l are not taken: trinix has neither yacc nor lex, so the
port builds the generated parser.c, parser.h and tokenizer.c instead.

## Generated files

parser.c, parser.h and tokenizer.c were made once on the host with the
Mac's /usr/bin/yacc (Bison 2.3) and /usr/bin/lex (flex 2.6.4). To make
them again, in a directory with upstream's parser.y and tokenizer.l:

    /usr/bin/yacc -d parser.y
    mv y.tab.c parser.c
    mv y.tab.h parser.h
    /usr/bin/lex tokenizer.l
    mv lex.yy.c tokenizer.c

Then put back the small trinix changes in parser.c and tokenizer.c below.
parser.h comes out unchanged. The Bison skeleton's copyright and its
special exception are in the generated parser and in licenses/m4.txt;
the exception lets the generated parser keep m4's licenses.

## Licenses

No license file upstream; each source carries its own. eval.c, look.c,
main.c, misc.c, extern.h, mdef.h, pathnames.h, stdd.h and m4.1 are the
University of California's 3-clause BSD license. expr.c, gnum4.c and
the parser's and tokenizer's own parts are under Marc Espie's ISC
license. trace.c is under the OpenBSD Project's 2-clause BSD license.
licenses/m4.txt has all three and the Bison skeleton notice. compat.c
and ohash.h are trinix's own.

## The build

Makefile.trinix builds with -DEXTENDED, as upstream's Makefile does.
The program is upstream's main.c, not m4.c, so the Makefile has an
explicit link rule; the rest and the port's compat.c form libport.a.

ohash is OpenBSD-specific and no other trinix program uses it, so it
stays in the port: compat.c is a small open-addressed implementation
of the calls m4 uses (lookup, insert, create entries and iteration;
m4 never removes hash entries), with ohash.h as its interface.

## Changes

Each under the narrowest macro:

- main.c, `__trinix__`: no pledge(2); trinix has no such sandbox call.
  m4 runs without OpenBSD's pledge restrictions.
- extern.h, `__trinix__`: `__dead` is empty; trinix's compiler and
  headers do not have that OpenBSD spelling.
- parser.c, `__trinix__`: include `<stdlib.h>`. Bison 2.3's skeleton
  decides whether to declare malloc, free and exit from compiler
  macros trc does not define, so trc warned about implicit functions.
- tokenizer.c, `__trivm__`: characters outside ASCII all scan as the
  generated tables' invalid-character class. flex's own uint8_t index
  would wrap a character such as Cyrillic а (U+0430) into ASCII 0 and
  silently make it a digit.
- eval.c, `__trivm__`: translit's map tables cover every value a
  trivm char holds, not only 256 bytes. A table entry means a mapped
  character; anything without one passes through, so deletion and the
  static table's reset still work as upstream's identity table did.
  Range expansion for `m4 -g` uses an int loop variable: an unsigned
  char would wrap at the end of trivm's character range. Cyrillic and
  other non-ASCII characters transliterate as whole characters.
- compat.c and ohash.h are new files of the port, not upstream.

Fixes to trinix that m4 needed (not in this directory):

- libc has err(3) and warn(3) (errc/warnc included), strlcpy,
  strlcat, strsep, reallocarray and strtonum now, in os/lib/bsd.c,
  with pages in man/man3. err(3) prints the basename of argv[0]:
  crt0 of each machine passes argv[0] to os/lib/progname.c's
  __init_progname before main, which sets BSD's `__progname`.
  os/tests/libctest.c has a `bsd` case in the posix suite.
- ports/sftp-server/misc.c no longer defines `__progname` on trinix:
  crt0 provides it now.
- ports/patch/err.h's include guard no longer collides with libc's
  err.h. patch still uses its own compat_* names; only the guard and
  its stale comment changed.

## What differs or does not work

- No pledge(2), above.
- len, index and substr count characters on trivm and bytes on the
  binary machines, because that is what a char is on each. The check
  has check.trivm.out and check.riscv64.out for those three lines.
  translit is character-oriented on trivm; on riscv64 and x86_64 it is
  upstream's byte-oriented operation. The check's Cyrillic mapping
  (пив to ПИВ) is one whose UTF-8 bytes also make the same text, so
  both machines print the same line.
- The generated tokenizer is byte-table flex code. On trivm the
  change above keeps non-ASCII input to eval invalid instead of
  wrapping it into an ASCII token.

## The check

ports/m4/check.sh runs m4 with -D and -U over check.d/input.m4: a
macro with two arguments, ifelse and ifdef, an include of
check.d/included.m4, divert and undivert, eval arithmetic, len,
index, substr and translit on Cyrillic text, and changequote. It then
runs check.d/bad.m4, a division by zero in eval, and prints both exit
statuses. The expected output was written from m4.1 and the source;
the trivm character counts follow docs/OS.md's text model.
