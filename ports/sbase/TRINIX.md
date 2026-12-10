# sbase on trinix

Upstream: https://git.suckless.org/sbase, commit c546c3a (2026-05-25),
MIT license (LICENSE). Built by trc with os/include and the trinix libc.

Changes to upstream files, marked `__trivm__` (the ternary machine: a
char is a code point, tryte files) or `__trinix__` (the OS: rev.c's
test, tar.c's pipe reads and compressor wait, cron.c's month):

- libutf/rune.c: a trinix char is a whole codepoint, so UTF-8 encoding
  and decoding is the identity (one char = one rune).

- cron.c: the month field (1-12) is compared with `tm_mon + 1`;
  upstream compares it with `tm_mon` (0-11), so a job ran a month late
  and 12 never matched.

- rev.c: upstream's UTF-8 start test is inverted, so plain ASCII
  lines came out unreversed; the trinix build uses the corrected test.

- tar.c: eread() reads until a block is whole; from a pipe
  (`tar xzf` runs `gzip -cd` into one) a block can arrive in pieces.
  `tar czf`/`cjf` waits for the compressor before it exits, so the
  archive is complete when tar returns.

- od.c: a size after a -t type (`-tx1`, `-tuC`) is consumed with it;
  upstream reads it again as a type of its own and stops with usage.
  Hex and octal values have leading zeros to the width of their size,
  as other ods print them (`od -An -tx1` gives two digits a byte, which
  scripts that rebuild bytes from the dump need).

- dd.c: with seek= the output is truncated only when it is a regular
  file, as POSIX says; upstream truncates whatever it is, and on a disk
  (`dd of=/dev/sda seek=N`) the failing ftruncate stopped dd.

- libutil/crypt.c (md5sum, sha1sum, sha256sum, ...): the sums are over
  the byte view of the file (<tbytes.h>), so a text file sums as its
  UTF-8 does on a binary machine.

- getconf.h: upstream generates it (scripts/getconf.sh) from every name
  a libc might define; trinix's is written by hand and lists what
  trinix's libc answers: the sysconf names os/lib/posix.c handles
  (ARG_MAX, CLK_TCK, OPEN_MAX, PAGESIZE, the processors, ...), PATH for
  confstr, NAME_MAX and PATH_MAX for pathconf, and the constants of
  <limits.h> (ULONG_MAX is left out: it does not fit getconf's `long`
  on a binary machine).

Not built: tftp (no network yet).
