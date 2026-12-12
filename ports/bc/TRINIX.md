# bc and dc on trinix

Gavin D. Howard's bc 7.0.3 includes a decimal arithmetic language and
the dc reverse Polish notation calculator. The package installs
`/pkg/bin/bc` and `/pkg/bin/dc` on trivm, riscv64 and x86_64.
The default PATH finds the base system's sbase `/bin/dc` first.
Use `/pkg/bin/dc` and `MANPATH=/pkg/share/man man dc` for Howard's dc.

Upstream: https://github.com/gavinhoward/bc/releases/tag/7.0.3
Archive SHA-256:
`6e59d1154d167f8073a56de58a5476cc6213a7672abdf4197b5cc9599d56cd43`.

The calculators are BSD-2-Clause. The random-number code also carries
the MIT license of Melissa O'Neill and the PCG contributors. Upstream's
LICENSE.md and NOTICE.md are retained and shipped together in the package.

## Build

On the host, run `./configure.sh -HNGT` followed by `make` in an
unpacked upstream release. Take the four generated C files from
`gen/`. The configured `manuals/bc.1` and `manuals/dc.1` are copies of
the upstream `manuals/bc/HN.1` and `manuals/dc/HN.1`. The port keeps
the troff pages at those upstream paths. The release already supplies
the headers. The trinix build uses these saved outputs directly.

- Makefile.trinix uses two program targets with the same entry point and
  shared objects. Upstream's entry point selects the calculator from
  the invocation name. Both use upstream's 32-bit arithmetic
  configuration with four decimal digits per limb.
- include/status.h drops the pointer qualifier `restrict` under
  `__TRC__`: trc rejected the valid declaration
  `struct S { char *restrict p; };` at `restrict` (fixed since in trc,
  tests/cc/restrict.c; the define is harmless and stays until a new
  upstream version). Under `__trinix__`,
  it also skips the unavailable `<stdnoreturn.h>`. Upstream uses the
  `_Noreturn` keyword directly and needs no macro from that header.
- src/num.c and src/file.c use the signed-aware index check in
  include/status.h for backward loops. On trivm `size_t` is signed,
  so decrementing zero does not wrap to a large positive index.
- include/bc.h selects expression-table bytes and bits by quotient
  and remainder on trivm. Casting a negative binary mask to a tryte
  does not produce the intended octet mask.
- src/vector.c and src/program.c store bytecode indices in base 256 on
  trivm. A tryte's `UCHAR_MAX` cannot be used as a binary mask, and
  the 27-trit `size_t` can take six octets.
- src/rand.c packs random-device bytes into a seed word of the
  configured width. On trivm a read yields one octet per tryte. The
  fallback also uses that width. include/rand.h uses the PCG state's
  binary bit width on trivm when converting a state to a decimal seed.
- The configuration includes the `bc -l` library. NLS and history are off.
  Upstream's editor uses `pselect` in addition to termios. The terminal
  supplies normal line input.

The base installer matches package payloads by source path so it
keeps the sbase dc program and manual in the base. The troff converter
preserves the separate language SYNTAX section in each upstream page.

## Check

The guest check covers integer exponentiation, scaled division, the
sine and exponential library functions, a user-defined function in a
script file that prints non-ASCII text, seed restoration, dc's `p` and
`f` stack commands, and the divide-by-zero diagnostic and exit status.
