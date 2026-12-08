# PKG(8)

## NAME

pkg - install, upgrade and remove packages

## SYNOPSIS

    pkg [--root DIR] [--release R] [--machine M] [--mirror URL] COMMAND
    pkg update
    pkg search [WORD]
    pkg info NAME
    pkg install NAME...
    pkg remove NAME...
    pkg upgrade
    pkg list
    pkg autoremove
    pkg gc
    pkg boot

## DESCRIPTION

The base system (the kernel, the libraries and the commands in /bin
and /sbin) is one release, updated as a whole. Everything else comes
as packages, which **pkg** fetches from a mirror and installs under
/pkg, never into /bin. The programs of the installed packages are in
/pkg/bin, which is on PATH after the base's directories, and their
manual pages in /pkg/share/man.

Packages belong to a release of the base: each release has its own
index of packages, built for it, on each mirror. pkg works with the
running release (VERSION\_ID in /usr/lib/os-release) and machine
(trivm or riscv64), and keeps what it knows in an SQLite database,
/pkg/db/pkg.sqlite: the index last fetched and the installed packages.
The database is the record; the links in /pkg/bin and /pkg/share are
made to match it.

A package's files go into a store directory of their own,
/pkg/store/NAME/VERSION-HASH, which is never changed once made; the
release's profile, /pkg/profiles/RELEASE, holds links to the programs
and data of the installed packages, and /pkg/bin and /pkg/share are
links to the running release's profile.

Installing and removing need root. Only one pkg that changes something
runs at a time: it holds /pkg/db/lock while it works. A lock left by a
pkg that died is taken over by the next one.

### Trust

Every index a mirror serves is signed with Ed25519, and pkg checks the
signature against the keys in /usr/share/pkg/keys before it uses the
index; its first line (`trinix-index 1`) must say it is a package
index, so the base set's index, signed with the same key, never passes
for one. Each index has a serial number: an index older than the one pkg
already has, or one with the same serial and other contents, is
refused, so a mirror cannot bring back an old list. Each package file
is checked against the size and SHA-256 hash in the index, and each
file in it against the hash in the package's manifest. A package may
not put files outside its own directory, may only link into bin/ and
share/, may not take another package's links, and its files are mode
644 or 755: no setuid or setgid bits.

## COMMANDS

- **update**: fetch the index of this release and machine from each
  mirror in /etc/pkg.conf, check it, and keep the newest good one.
  Then it checks the base set's index as `sysupdate check` does and
  says `trinix VERSION (CODENAME) is available: sysupdate` when the
  mirrors have a newer base of this release line (sysupdate(8));
  nothing else of that check is said, and its failures do not fail
  the update.
- **search** [*WORD*]: list the packages of the index whose name or
  summary holds WORD (every package without WORD), with the version
  and summary; a `*` marks those installed.
- **info** *NAME*: one package from the index: its version, summary,
  license, dependencies, size and installed size, and the version
  installed, if any.
- **install** *NAME...*: install the packages and what they depend on,
  dependencies first. A package already installed at the index's
  version is left alone. A package installed only as a dependency
  becomes one you asked for when you name it.
- **remove** *NAME...*: remove the packages, all of them or none. It
  refuses to remove a package another installed package depends on,
  unless that one is removed with it.
- **upgrade**: install the index's newer versions of what is
  installed. After the base has moved to a new release, it also
  installs, from the new release's index, the packages you asked for
  under the release that ran before; it names those the new release
  does not have and leaves them out.
- **list**: the installed packages and their versions, marked
  `(dependency)` when they came only as one.
- **autoremove**: remove the packages that were installed only as
  dependencies and that nothing installed needs any more.
- **gc**: remove the store directories no installed package uses
  (left by a crash or a power loss), and empty the download cache.
- **boot**: point /pkg/bin and /pkg/share at the running release's
  profile and make its links match the database. init(8) runs it at
  every boot, so after a fall back to the other base tree its
  release's packages are the ones on PATH, and a crash between a
  change and its links is repaired. It also makes the login notice of
  sysupdate(8) match the base that now runs.

search, info, install and upgrade need an index: run `pkg update`
first.

pkg is also sysupdate(8): /usr/bin/sysupdate is a link to it, and run
under that name it updates the base.

## OPTIONS

These come before the command. They are for building a disk on
another machine more than for use inside trinix.

- **--root** *DIR*: work on the system under DIR instead of /.
- **--release** *R*: the release, instead of the one in
  /usr/lib/os-release.
- **--machine** *M*: the machine, instead of the one in
  /usr/lib/os-release.
- **--mirror** *URL*: use this mirror instead of those in
  /etc/pkg.conf; may be given more than once. A URL that begins with
  `file:` names a directory.

## EXIT STATUS

0 on success, 1 on an error (no good index, a package that does not
check, a lock held by another pkg, a file that cannot be written), 2
for a wrong command line.

## FILES

- `/etc/pkg.conf`: the mirrors, one `mirror URL` line each, tried in
  order (pkg.conf(5)).
- `/usr/share/pkg/keys/*.pub`: the keys indexes must be signed with.
- `/usr/lib/os-release`: the running release and machine.
- `/pkg/bin`, `/pkg/share`: links to the running release's profile.
- `/pkg/profiles/RELEASE`: each release's links.
- `/pkg/store/NAME/VERSION-HASH`: the packages' files.
- `/pkg/db/pkg.sqlite`: the database; sqlite3(1) can read it.
- `/pkg/db/lock`: held while a pkg changes something.
- `/var/cache/pkg`: downloads, safe to delete.

## EXAMPLES

    pkg update
    pkg search game
    pkg info lua
    pkg install lua
    pkg list
    pkg remove lua
    pkg autoremove
    pkg update && pkg upgrade

## STANDARDS

Not in POSIX; trinix's own. pkg is a Tryton program (ty(1)). Its
index and package formats (a signed index of `key value` lines; a
package is a gzip'd ustar archive with a `+MANIFEST`) are its own.
There are no install scripts: a package is files and links, nothing
runs when it is installed. The handbook's 11-packages.md, in
/usr/share/doc/handbook, explains packages for users.

## SEE ALSO

sysupdate(8), pkg.conf(5), init(8), sqlite3(1), ty(1), wget(1), man(1)
