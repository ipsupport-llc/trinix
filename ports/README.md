# Ports

Third-party C programs, compiled by trc unchanged wherever possible.
docs/PORTING.md says how to make one: the files, the build, what
trinix lacks, the check in trinix (`check.sh`, tests/ports) and
`make port-check PORT=NAME`.
Each port keeps its upstream license. `Makefile.trinix` sets
`NAME_PROGS` (each built from `PROG.c`) and `NAME_LIBSRC` (shared
sources, linked from the archive `libport.a`) and, when upstream ships
troff manual pages, `NAME_MAN` (the pages, converted to trinix's form
at build time by man/troff2md.py, with trinix's part of each in
PAGE.trinix.md beside it: CONTRIBUTING.md "Layout rules"). The results are
installed in /bin, with sftp-server in /usr/libexec. The ports with
package recipes (bc, kilo, screen, lua, awk, patch, doas, tcpdump,
iperf3, jq, xz and byacc) are installed by pkg into /pkg (docs/PKG.md).
sbase provides the standard Unix userland. trinix's own programs remain only
where they are system-specific (sh, ps, top,
su, passwd, adduser, id, cc, uptime, shutdown, login, init).

## Text on trivm: what a port must know

On riscv64 a port sees the usual C world: a char is a byte, text is
UTF-8. On trivm a `char` is a tryte holding a code point (docs/OS.md;
docs/ARCH-PORT.md, "Bytes and text"), and where the data crosses into a
byte world it is converted. Check each of these when porting:

- **Files and the console** carry characters: a program reads `•` as one
  char. Byte data (archives, images, a program's own binary formats)
  goes through the byte view, `<tbytes.h>` (as gzip and bzip2 do).
- **Sockets** carry bytes: a char goes out modulo 256, so text sent to
  the network must be UTF-8 first (dropbear's TRINIX.md says how it
  handles it).
- **Pseudo-terminals** (pty(4)): the slave is characters; the master
  reads and writes UTF-8 bytes by default, for a program whose other end
  is the network (sshd). A program whose other end is a terminal of
  trinix (a multiplexer such as screen or tmux, script, expect, a
  terminal inside an editor or file manager) must call
  `ioctl(master, TIOCSCHARS, 1)` after it opens the master, or every
  non-ASCII character comes out UTF-8 encoded twice ("â¢" for a bullet
  over ssh; ports/screen/pty.c does it). On binary machines the call
  changes nothing.
- `#ifdef __trivm__` marks what only the ternary machine needs;
  `__trinix__` what any trinix needs. Write down each change in the
  port's TRINIX.md.

| port  | upstream                              | version / commit | license |
|-------|---------------------------------------|------------------|---------|
| kilo  | https://github.com/antirez/kilo       | 323d93b (2025-01-04) | BSD-2-Clause |
| sbase | https://git.suckless.org/sbase        | c546c3a (2026-05-25) | MIT (see ports/sbase/TRINIX.md) |
| neatvi | https://github.com/aligrudi/neatvi   | dd42d81 (2026-11-14) | ISC (see ports/neatvi/TRINIX.md) |
| deco  | https://github.com/sergev/deco        | 0792ba3 (2023-11-09) | MIT (see ports/deco/TRINIX.md) |
| pdpmake | https://github.com/rmyorston/pdpmake | 02f03e2 (2026-08-28) | public domain (see ports/pdpmake/TRINIX.md) |
| gzip  | https://zlib.net (zlib) + own front end | zlib 1.3.1 | zlib (see ports/gzip/TRINIX.md) |
| bzip2 | https://sourceware.org/bzip2          | 1.0.8 | BSD-style (see ports/bzip2/TRINIX.md) |
| sftp-server | https://www.openssh.com/portable.html | 10.6p2 | BSD-style and ISC (see ports/sftp-server/TRINIX.md) |
| dropbear | https://matt.ucc.asn.au/dropbear | 2026.94 | MIT-style (see ports/dropbear/TRINIX.md) |
| crypto | https://matt.ucc.asn.au/dropbear (libtomcrypt, libtommath) | dropbear 2026.94: libtomcrypt 1.18.2, libtommath 1.2.0 | libtomcrypt public domain or WTFPL, libtommath Unlicense, dropbear files MIT-style (see ports/crypto/TRINIX.md) |
| screen | https://ftp.gnu.org/gnu/screen  | 4.9.1 | GPL-3.0-or-later (see ports/screen/TRINIX.md) |
| bc and dc | https://github.com/gavinhoward/bc | 7.0.3 | BSD-2-Clause and MIT (see ports/bc/TRINIX.md; a package) |
| lua | https://www.lua.org | 5.4.7 | MIT (see ports/lua/TRINIX.md; a package) |
| awk | https://github.com/onetrueawk/awk | 20261106 (72e9b56) | MIT-style, Lucent (see ports/awk/TRINIX.md; a package) |
| patch | https://github.com/openbsd/src (usr.bin/patch) | 206955f (2026-12-01) | BSD 1- and 3-clause, ISC (see ports/patch/TRINIX.md; a package) |
| tls | trinix's own TLS 1.3 client on the crypto port; CA bundle from https://curl.se/ca/cacert.pem (Mozilla's roots) | bundle of 2026-11-05 | own code; the bundle MPL-2.0 (see ports/tls/TRINIX.md) |
| doas | https://github.com/Duncaen/OpenDoas | 6.8.2 | ISC and BSD-3-Clause (see ports/doas/TRINIX.md; a package) |
| iperf3 | https://github.com/esnet/iperf | 3.22.1 | BSD-3-Clause with LBNL's terms, MIT and others (see ports/iperf3/TRINIX.md; a package) |
| jq | https://github.com/jqlang/jq | 1.8.2 | MIT, decNumber ICU, dtoa's notice, BSD-2-Clause (see ports/jq/TRINIX.md; a package) |
| xz | https://tukaani.org/xz/ | 5.8.5 | 0BSD (see ports/xz/TRINIX.md; a package) |
| byacc | https://invisible-island.net/byacc/ | 20260126 | public domain (see ports/byacc/TRINIX.md; a package) |
| m4 | https://github.com/openbsd/src (usr.bin/m4) | 3c04d8e (2026-10-14) | BSD 3- and 2-clause, ISC, Bison exception (see ports/m4/TRINIX.md; a package) |
| zstd | https://github.com/facebook/zstd | 1.6.0 | BSD-3-Clause (see ports/zstd/TRINIX.md; a package) |
| file | https://www.darwinsys.com/file/ | 5.48 | BSD 2- and 3-clause (see ports/file/TRINIX.md; a package) |
