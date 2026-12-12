# dropbear on trinix

Dropbear 2026.94 (https://matt.ucc.asn.au/dropbear, MIT-style license in
LICENSE; dropbear-2026.94.tar.bz2, sha256
e098034a843699200c8c977a991fff73159735bf795d5f72ef672c41a6b1ae81 as
listed in the release's SHA256SUM.asc): the SSH server, the client
(dbclient), dropbearkey and scp. The cryptography is the crypto port
(ports/crypto, TRINIX.md there).

## Using it

The server is a service, off until you enable it (docs/OS.md
"Services"), as root:

    service dropbear enable         # dropbear_enable="YES" in /etc/rc.conf
    service dropbear start          # and at every boot from now on

The first start makes an ed25519 host key, /etc/dropbear/ed25519_key
(a tenth of a second; RSA keys take minutes here). From the host:

    ./trinix.sh -N 2222:22
    ssh -p 2222 root@127.0.0.1

Log in with a key in ~/.ssh/authorized_keys (mode 600, ~/.ssh 700) or
with a password set by `passwd`; dropbear refuses empty passwords, and
the image's accounts have none. /etc/rc.d/dropbear runs it in the
foreground (-F); its log goes to the kernel log (`dmesg`). It takes up
to a few seconds to stop: its SIGTERM handler waits for poll() to
return, and trinix restarts poll() after a handled signal (no EINTR).
Dropbear runs /usr/libexec/sftp-server for the SFTP subsystem, including
copies initiated by modern OpenSSH scp.

From trinix outwards, the client is dbclient, installed as /bin/ssh
too (scp runs /bin/ssh): `ssh user@host`, `scp file user@host:`. It
reads ~/.ssh/id_dropbear (`dropbearkey -t ed25519 -f
~/.ssh/id_dropbear`; `dropbearkey -y -f ...` prints the public key for
the other side's authorized_keys) and keeps ~/.ssh/known_hosts;
`-y` accepts a new host key without asking.

## What works

- The client and server support the hybrid key exchanges
  `mlkem768x25519-sha256` (preferred) and `sntrup761x25519-sha512`,
  including the latter's `@openssh.com` alias. Older peers can still
  use `curve25519-sha256`.
- An interactive shell on a pty: line editing, ^C,
  window size and resizing (SIGWINCH), top, vi, UTF-8 both ways.
- Password login: SHA-512-crypt, two seconds of the five thousand
  rounds.
- scp both ways; exit status; stdin to a command.

## Limits

- Data on a session without a pty (`ssh host cmd`, scp) is bytes: a
  program's characters go out modulo 256, so non-ASCII text and files
  of trytes (programs) do not survive that way; on a pty (`ssh -t`)
  characters cross as UTF-8 (docs/OS.md, "Pseudo-terminals"). Use the
  byte view to copy a program: `ssh host 'tbytes /bin/x' | ...`.
- The build omits agent forwarding, compression (no zlib in libc),
  utmp/wtmp/lastlog, PAM and dropbearconvert.
- Login records: a session with a pty writes its utmpx record through
  libc's `<utmpx.h>` (loginrec.c, turned on in
  ports/crypto/dropbear/config.h), so `who` shows it, with the
  client's host, and marks it dead when it ends (docs/OS.md "Login
  records").
- Privilege dropping (DROPBEAR_SVR_DROP_PRIVS) is off: the connection's
  process stays root until the shell, which runs as the user.
- Eight ptys (/dev/pty0-7), so eight sessions with a terminal at once.
- If the client sends end of input on a pty session (`ssh -tt host cmd
  < /dev/null`), dropbear closes the pty and the command gets SIGHUP,
  as on Linux.

## The port

The sources are in src/, with the shared option headers in
ports/crypto/dropbear. Trinix puts ML-KEM first in common-algo.c to
match OpenSSH 10's preference.

- libcrux_mlkem768_sha3.h uses explicit little-endian loads and stores
  and signed 16-bit reduction on trivm. It calls the byte popcount in
  mlkem768_trinix.h because trc has no popcount builtin.
- sntrup761.c uses constant-size scratch arrays for trc in place of
  variable-length arrays. Byte casts, signed coefficient conversion
  and the trivm sort and reduction preserve binary arithmetic. The
  ternary reciprocal loops use arithmetic conditional swaps to avoid
  emulating binary bit operations on every coefficient.
- config.h says what trinix has (configure does not run here).
- localoptions.h enables both hybrid key exchanges and disables agent
  forwarding, privilege dropping and motd (the login shell prints it).
  It also sets the host key names within trinix's 23-character limit
  with Dropbear's `.tmpPID` suffix, and sets the default PATH.
- scp.c closes both pipes and checks dbclient's status after each remote
  download. For local copies it passes `--` to cp before the paths.
- rsa.c (under `#ifdef __trinix__`, upstream in the `#else`) signs by
  CRT: upstream's base blinding, then two half-size exponentiations
  with per-prime exponent blinding and Garner recombination, and the
  signature is verified (s^e == em) before it can leave - a fault in
  one CRT half would factor n. About three times faster than
  upstream's one full-size exponentiation (ports/crypto/TRINIX.md
  "Speed"); the key file format is unchanged.

Makefile.trinix builds each program from its upstream main file and
links it against this port's archive, then the crypto port's (so
dropbear's dbrandom.c is the genrandom() used). Both server and client
are compiled into every object (-DDROPBEAR_SERVER -DDROPBEAR_CLIENT), as
dropbear's Makefile does when it builds both.

What trinix gained for it: pseudo-terminals, sessions and controlling
terminals, fcntl flags (FD_CLOEXEC, O_NONBLOCK), saved ids and
setresuid, select(), openpty and friends (docs/OS.md); the ENTROPY
register behind /dev/urandom (docs/ISA.md); SHA-512-crypt in libc;
trc's `#if` expansion, 64-to-32-bit conversions, pasted literals and
constant-`if` folding, `__func__`, and support for copying nested
struct values in aggregate initializers (docs/TOOLCHAIN.md).

## Tests

Run `sh tests/ssh/pqkat.sh trivm` and `sh tests/ssh/pqkat.sh riscv64`
after building the corresponding worlds. These compare both KEMs'
keys, ciphertext, shared secrets and invalid-ciphertext outputs with
deterministic vectors generated by the host compiler.

The `ssh` and `rv64ssh` suites (tests/ssh/run.sh) use OpenSSH 10 with
an isolated configuration. They time a key login and command with
each hybrid KEX, check default ML-KEM negotiation, force sntrup761,
and require that OpenSSH emits no post-quantum warning. The suites also exercise
password login, terminal sessions, and SSH and SCP via dbclient
inside trinix. The guest's SCP client also uploads a binary file to a
test sshd listening on the host's loopback interface and downloads it
back. The suite compares the copies on both systems.
