# Berkeley Yacc on trinix

Thomas Dickey's Berkeley Yacc, release 20260126, from
https://invisible-island.net/byacc/. The source archive is
https://invisible-island.net/archives/byacc/byacc.tar.gz
(SHA-256 b618c5fb44c2f5f048843db90f7d1b24f78f47b07913c8c7ba8c942d3eb24b00).
The imported files are public domain (LICENSE). The package installs
yacc in /pkg/bin.

- Makefile.trinix builds the standard LALR(1) skeleton, yaccpar.c,
  and sets the patch level from VERSION. yacc.c includes upstream's
  main.c for the port build's program naming rule.
- config.h enables getopt, mkstemp and vsnprintf from trinix libc.
  The build uses the shipped skeleton and a hand-written configuration.
- defs.h uses the 32 binary value bits of unsigned int for parse-table
  bit sets under `__trivm__`. The word size must be a power of two for
  the shift-index mask.
- libc supplies fgetpos and fsetpos for the grammar reader.

The build leaves out the optional backtracking skeleton and its
extensions. The check generates a calculator parser, inspects the
token header and parser report, then compiles and runs the generated
C with trinix cc. It checks precedence, parentheses, unary minus and
the syntax error. It checks the non-ASCII comment in the generated
source, since trivm's guest compiler can misread accented characters
in C string literals.
