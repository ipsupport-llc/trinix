# OpenSSH portable sftp-server on trinix

From OpenSSH portable 10.6p2. The maintainer checked the release
archive against the SHA-256 in the OpenSSH release notes. The archive
in this import also hashes to
`9ae44872090cf2f06b3cf9ff147e7f16f309671340763ed2f99248398ae29d5b`.
The detached signature was not checked because GnuPG was unavailable
on the host.

Dropbear starts /usr/libexec/sftp-server when a client requests the
SFTP subsystem. OpenSSH 9 and newer use this subsystem by default for
scp. Both builds use trc, with trinix libc. The upstream LICENCE and
the extra copyright notices are installed together as
/usr/share/licenses/sftp-server.

## Changes from upstream

- `includes.h` supplies the build configuration and declarations for
  the small set of OpenBSD compatibility files. `compat.c` supplies
  explicit_bzero. The port uses trinix's signal and syslog functions.
- `misc.c` takes passwd copying, tilde and percent expansion, standard
  descriptor setup and the 32-bit wire integer helpers from upstream
  misc.c, and the program name helper from openbsd-compat/bsd-misc.c.
  The local misc.h declares the retained functions.
- `match.c` keeps the request-list and log pattern matchers.
  `sshbuf-misc.c` keeps sshbuf_dup_string, and
  `sshbuf-getput-basic.c` drops the unused NUL-terminated string
  reader and its search dependency.
- `sftp-common.c` gets the BSD listing helpers through includes.h.
  `sftp-server.c` drops the unused uidswap include and skips the
  platform tracing and pledge hooks. It uses futimens for handle
  timestamps, uses a four-octet wire handle on both machines, checks
  that wire offsets and sizes fit off_t, and leaves
  out fstatvfs and lsetstat, which need descriptor-based filesystem
  statistics and link metadata operations that trinix lacks. Handle
  ownership changes report unsupported through libc fchown.
- `sftp-server.8` describes subsystem startup by Dropbear and points
  to the trinix commands. Its trinix notes cover the file byte view
  and the omitted extensions.

## File contents

On riscv64, every file byte is an SFTP octet. The trivm build sends the
low eight bits of each tryte, as legacy SCP does through Dropbear's
byte channel. Each incoming octet is stored in one tryte. Reads,
writes, offsets, sizes and resumes therefore use the same units in
both protocols. Use tbytes(1) before transfer to preserve arbitrary
trytes. Its variable-width encoding would change file sizes and
offsets if applied within SFTP.
