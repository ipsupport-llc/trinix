# Ports

Third-party C programs, compiled by trc unchanged wherever possible.
Each port keeps its upstream license. `Makefile.trinix` sets
`NAME_PROGS` (each built from `PROG.c`) and `NAME_LIBSRC` (shared
sources, linked from the archive `libport.a`) and, when upstream ships
troff manual pages, `NAME_MAN` (the pages, converted to trinix's form
at build time by man/troff2md.py, with trinix's part of each in
PAGE.trinix.md beside it: CONTRIBUTING.md "Layout rules"). The results are
installed in /bin, except the ports that are packages (pkg/recipes:
kilo, screen, lua, awk, patch; docs/PKG.md), which pkg installs
into /pkg. sbase provides the standard Unix userland; trinix's
own programs remain only where they are system-specific (sh, ps, top,
su, passwd, adduser, id, cc, uptime, shutdown, login, init).

| port  | upstream                              | version / commit | license |
|-------|---------------------------------------|------------------|---------|
| kilo  | https://github.com/antirez/kilo       | 323d93b (2025-01-04) | BSD-2-Clause |
| sbase | https://git.suckless.org/sbase        | c546c3a (2026-05-25) | MIT (see ports/sbase/TRINIX.md) |
| neatvi | https://github.com/aligrudi/neatvi   | dd42d81 (2026-11-14) | ISC (see ports/neatvi/TRINIX.md) |
| deco  | https://github.com/sergev/deco        | 0792ba3 (2023-11-09) | MIT (see ports/deco/TRINIX.md) |
| pdpmake | https://github.com/rmyorston/pdpmake | 02f03e2 (2026-08-28) | public domain (see ports/pdpmake/TRINIX.md) |
| gzip  | https://zlib.net (zlib) + own front end | zlib 1.3.1 | zlib (see ports/gzip/TRINIX.md) |
| bzip2 | https://sourceware.org/bzip2          | 1.0.8 | BSD-style (see ports/bzip2/TRINIX.md) |
| dropbear | https://matt.ucc.asn.au/dropbear | 2026.94 | MIT-style (see ports/dropbear/TRINIX.md) |
| crypto | https://matt.ucc.asn.au/dropbear (libtomcrypt, libtommath) | dropbear 2026.94: libtomcrypt 1.18.2, libtommath 1.2.0 | libtomcrypt public domain or WTFPL, libtommath Unlicense, dropbear files MIT-style (see ports/crypto/TRINIX.md) |
| screen | https://ftp.gnu.org/gnu/screen  | 4.9.1 | GPL-3.0-or-later (see ports/screen/TRINIX.md) |
| lua | https://www.lua.org | 5.4.7 | MIT (see ports/lua/TRINIX.md; a package) |
| awk | https://github.com/onetrueawk/awk | 20261106 (72e9b56) | MIT-style, Lucent (see ports/awk/TRINIX.md; a package) |
| patch | https://github.com/openbsd/src (usr.bin/patch) | 206955f (2026-12-01) | BSD 1- and 3-clause, ISC (see ports/patch/TRINIX.md; a package) |
| tls | trinix's own TLS 1.3 client on the crypto port; CA bundle from https://curl.se/ca/cacert.pem (Mozilla's roots) | bundle of 2026-11-05 | own code; the bundle MPL-2.0 (see ports/tls/TRINIX.md) |
