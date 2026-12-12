names: yacc

## STANDARDS

Berkeley Yacc implements POSIX yacc. The trinix package uses the
standard LALR(1) skeleton. It omits the optional backtracking parser
extensions described above. Compile generated C with cc(1). Supply
the scanner and any application routines used by the grammar.

This is Berkeley Yacc's yacc.1 converted to Markdown. Its public
domain notice is in /pkg/share/licenses/byacc.
