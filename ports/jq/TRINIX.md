# jq 1.8.2 on trinix

jq 1.8.2 (https://jqlang.org, https://github.com/jqlang/jq), from
https://github.com/jqlang/jq/releases/download/jq-1.8.2/jq-1.8.2.tar.gz,
sha256 71b8d6e8f5fe81f6c6d0d110e3892251f6ce76ed095abd315e26e6e1193af3af.
MIT for jq; decNumber under the ICU license; David M. Gay's dtoa.c and
g_fmt.c (src/jv_dtoa.c) under Lucent's notice; jv_thread.h and parts of
jv.c from Heimdal and strptime in util.c from NetBSD, both BSD
2-clause; all in COPYING. licenses/jq.txt is COPYING plus decNumber's
header notice and the Bison skeleton's in the generated parser. It is a
package (pkg/recipes/jq.recipe), not part of the base: `pkg install jq`.

Taken from the archive, unmodified at first (the list is
.upstream-files): src/*.c and src/*.h but inject_errors.c, the
generated parser and lexer (src/parser.c, src/lexer.c and their
headers; parser.y and lexer.l are not needed), src/builtin.jq,
src/version.h, vendor/decNumber, COPYING and jq.1.prebuilt (the troff
manual, `jq_MAN`). The program is `jq`; the rest is libport.a.

## The build

configure does not run. config.h is written by hand from what trinix
has, and Makefile.trinix turns each of its `#define NAME 1` lines into
a `-D NAME`, as configure's DEFS would; jq's sources do not include it.
IEEE_8087 (configure's endianness test) is added on riscv64 and
x86_64. src/builtin.inc (builtin.jq as a char array) is made at build
time with upstream's od and sed recipe from Makefile.am, and
src/config_opts.inc (`--build-configuration`) with a fixed line.

What configure would not find on trinix, so it is off:

- oniguruma: not ported. test, match, capture, scan, splits, split/2,
  sub and gsub stop with jq's own "jq was compiled without ONIGURUMA
  regex library. match/test/sub and related functions are not
  available." and exit status 5 (the check shows it).
- memmem (jq's _jq_memmem is used), arc4random and getentropy (the hash
  seed comes from /dev/urandom), alloca (only used on Windows),
  `__thread` (jq keeps its per-thread state in pthread keys).
- In libm: drem, erf, erfc, exp10, gamma, lgamma, lgamma_r, tgamma, j0,
  j1, jn, y0, y1, yn, logb, ilogb, nextafter, nexttoward, scalb,
  scalbln and significand. Each is a jq builtin only where the libm
  has it; these stop with "NAME/0 not found at build time" (jq makes
  significand from frexp only on macOS).

decNumber is in (USE_DECNUM): number literals keep their digits, as
jq 1.8's manual says.

## Changes

Each under a macro; on riscv64 and x86_64 only the first applies.

- src/util.h, `__TRC__`: MIN and MAX as plain conditional expressions.
  Upstream's are GNU statement expressions with `__typeof__`, which trc
  does not have; no caller passes an argument with side effects.
- src/jv_dtoa.c, `__trivm__`: dtoa knows IEEE, VAX and IBM doubles,
  and trivm's are ternary (45 trits). There jvp_strtod is libc's
  strtod (correctly rounded) and jvp_dtoa returns the fewest digits
  that libc's strtod reads back as the same double, from `%.*e`;
  upstream's jvp_dtoa_fmt formats them, so numbers print in jq's
  style. Gay's code is in the `#else`.
- src/util.h, src/jv_print.c (output), src/util.c (input, file
  names), src/jv_file.c (--rawfile, --slurpfile, -f), src/main.c
  (arguments), `__trivm__`, with compat.c and compat.h (trinix's own):
  jq keeps strings as UTF-8 bytes, and on trivm files, the terminal,
  arguments and file names carry one code point a tryte. Arguments are
  turned into UTF-8 at the start, as jq's wmain does for Windows; input
  is read through the byte view (tb_encode) without cutting a
  character; output, and every fprintf of a message, goes back through
  tb_write; a UTF-8 file name is turned back into text before it is
  opened, as jq's Windows fopen does.
- src/jv.c, `__trivm__`: the string hash (MurmurHash3) read 4-byte
  blocks as `uint32_t *`, which on trivm is a misaligned word; it
  builds each block from its 4 bytes, low first, as a binary machine
  reads them. The hash seed was read from /dev/urandom straight into a
  `uint32_t`; it is made from 4 bytes.

Fixes to trinix that jq needed (not in this directory):

- trc: a macro takes up to 127 parameters and arguments (C11's
  minimum); it kept 16 and dropped the rest without a word
  (tools/trc/cpp.c, trc.h; tests/cc/pp.c).
- trc: a backslash before CR LF splices the line, as before LF:
  decNumber's files have DOS line ends (tools/trc/lex.c;
  tests/cc/crlf.c).
- man/troff2md.py: a section the trinix part adds as DESCRIPTION goes
  before the page's other sections, as its docstring says. jq's page
  has its overview under SYNOPSIS and no DESCRIPTION; the trinix part
  adds one. The other ports' pages come out the same.

## What differs or does not work

- No regular expressions (above).
- On trivm numbers are ternary doubles: integers are exact to about
  1.4e21 rather than 2^53, so `9007199254740993 + 0` stays
  9007199254740993, and `0.1 + 0.2` prints 0.3; the check has
  check.trivm.out for those two lines. A decimal fraction that is not
  exact in ternary can print with up to 21 digits (`2.5 | sqrt` is
  1.581138830084189666, `pow(2.5; 2)` 6.25000000000000000001), and
  the largest number, which infinity prints as, is about 1.12e+4695.
  Literals kept by decNumber print the same on every machine.
- On trivm a string with a code point no tryte holds (above U+2671,
  except U+10001..U+12671), such as an emoji, cannot be printed as
  itself; `-a` escapes it. jq still counts and handles it (length,
  utf8bytelength, @base64).
- On trivm the values of `$ENV` and `env` are taken byte for byte from
  the environment: right for ASCII, not for other text. Module search
  paths (-L, import) with non-ASCII names are not converted either.
- `--run-tests` is built but its test files are not shipped.

## The check

ports/jq/check.sh with the files of check.d: a document with Cyrillic
strings and \u escapes pretty-printed and with -c, -r, -a and -S;
select, map, keys, length, sort, add and join on arrays and objects;
an emoji given as a surrogate pair (length and utf8bytelength); stdin;
number literals kept by decNumber (9007199254740993,
100000000000000000001, 1.5E+300, 3.0, -0) and the same through
arithmetic, 0.1 + 0.2; --arg and --argjson with $ARGS; @base64 of
Cyrillic and back; -s over two files; and four errors with their
messages and exit statuses: a document with a trailing comma (5), a
string plus a number (5), a missing file (2), a regex builtin (5). The
expected output was written from jq's manual and its code (jv_parse.c,
main.c, jv_dtoa.c's formatting), the trivm numbers from a model of the
ternary double (round to nearest of 45 trits, then the shortest
decimal that reads back); the host's jq 1.7.1 agrees but where 1.8
changed a message and where it has oniguruma.
