# OpenDoas on trinix

OpenDoas 6.8.2, from the v6.8.2 release of Duncaen/OpenDoas.
The release tarball has SHA-256
`28dca29adec5f4336465812d9e2243f599e62a78903de71c24f0cd6fe667edac`.
The port keeps the upstream license. The package also carries the
notices for the OpenBSD compatibility sources.

- `src/conf.c` parses the grammar in `src/parse.y` directly, using its
  lexer. The build needs no yacc. Configuration errors stop parsing.
  The live policy must be a root-owned regular file with group and
  other write bits clear. The checker opens files after dropping
  privilege.
- Authentication uses `shadow.c` and libc's `crypt` (SHA-512-crypt and
  legacy trinix hashes). Trinix libc may resolve the shadow hash
  during a privileged passwd lookup. Locked and empty hashes fail.
  The vendored `readpassphrase` reads through the controlling terminal
  with echo disabled, rejecting incomplete or truncated input.
- Rule matching uses the caller's real UID and GID and the groups
  listed for that account in `/etc/group`. The target gets its real,
  effective and saved IDs through libc. Trinix computes supplementary
  memberships from the effective account in libc and enforces file
  permissions using the effective GID in the kernel, so switching
  supplementary group credentials would require a kernel change.
- The port uses trinix's `closefrom` to discard inherited descriptors
  above standard error. It uses local error reporting, copies passwd
  fields it needs out of libc's static lookup buffer, and uses an
  ordered linked list for the environment. The vendored string,
  allocation, zeroing and PATH-search routines build with trc.
  The safe PATH includes `/pkg/bin`.
- The build omits PAM. Timestamp authentication follows upstream's
  checks: the parent process's session, controlling-terminal index and
  start time come from `/proc/PID/stat`, and expiry is checked against
  `CLOCK_BOOTTIME` as well as wall time. TFS has one file time rather
  than separate atime and mtime, so the root-only timestamp file holds
  both expiry times. `/run/doas` is mode 0700 and root-owned; `/etc/rc`
  clears it at boot because trinix has no tmpfs. Rules using `persist`
  then skip the password for five minutes in the same session; `doas -L`
  removes the timestamp.
- `pkg install doas` installs the root-owned setuid binary and the
  two manual pages, and a default policy, `/pkg/share/doas/doas.conf`
  (`permit persist :wheel`), which doas uses while `/etc/doas.conf` does
  not exist: packages never write to `/etc`, which is the
  administrator's.
