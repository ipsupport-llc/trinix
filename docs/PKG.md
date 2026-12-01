# Packages: pkg, recipes, mirrors, releases

How software outside the base is built, published, installed and
updated. pkg/pkg.ty is one file past the usual size because Tryton v1
cannot import modules of its own. This is the system as built.

## The idea in one paragraph

The base (kernel, libc, toolchain, the userland) is one release with
one version, `os/release`, updated as a whole (A/B trees, docs/OS.md).
Packages are separate, but each set of packages belongs to a release,
as in Ubuntu: the packages for release 0.1 are built against the 0.1
base and listed in 0.1's index; a package update is a new version in
that index; a new base release gets its own set, rebuilt. `pkg`, a
Tryton program in the base, installs packages into /pkg and keeps what
it did in an SQLite database there. Mirrors are static file trees: the
package files are named by their hash and only ever added; the only
files that change are the small signed indexes.

## Releases

- `os/release` holds the base's version (`0.1`), the only place it is
  written: the kernel's banner, `uname -r`, sh's `\v` and /etc/motd
  take it from there, and the base carries it in /usr/lib/os-release
  (`VERSION_ID=0.1`, and the line's code name from os/codename,
  `VERSION_CODENAME=setun`), so it follows the base tree:
  booting the other A/B tree is booting its release.
- A release tag in git (`v0.1.0`) marks the base that the 0.1 packages
  are built against. The packages of a release are built by the
  toolchain of that release, for each machine.

## A mirror

A static tree, served as files (mirror.trinixos.com; any web server or
bucket will do):

    releases/0.1/trivm/index        the index of release 0.1 for trivm
    releases/0.1/trivm/index.sig    its Ed25519 signature
    releases/0.1/riscv64/index
    releases/0.1/riscv64/index.sig
    files/<hash>.tpk                a package file, named by its hash
    index.html                      the front page: every release, machine and package
                                    (pkg/mirrorpage.py, in the look of trinixos.com)

- `<hash>` is the SHA-256 of the file in base 27 (54 symbols of
  `0123456789bcdfghjkmnprtvwxy`, tryton.b27encode). A file is never
  changed or renamed: a new build is a new name. Two releases may share
  a file.
- **The index** is `key value` lines (Tryton v1 cannot type JSON objects of mixed values): the release, the machine, a serial number
  (it only grows; a client refuses an index older than the one it
  has, and one with the same serial but other contents, so an old
  index replayed by a mirror changes nothing) and, for
  each package, its version, summary, license, dependencies, the hash
  and size of its file and its installed size.
- **The signature** covers the index's bytes: 64 bytes of Ed25519 in
  hex. The base trusts the public keys in /usr/share/pkg/keys.
- Publishing order: the new package files first, the index and its
  signature last, so a mirror never names a file it lacks. Copying the
  files that are missing is the whole sync between mirrors.

## A package file (.tpk)

A gzip'd tar (ustar) with:

- `+MANIFEST`: `key value` lines with the name, version, machine, release, summary,
  license, dependencies, and every file: its path in the package, its
  mode, and the hash of its contents;
- the files under `root/`, in their byte view: on a binary machine a
  file's bytes; on trivm the file as `<tbytes.h>` maps it (UTF-8 for a
  character, four bytes for a negative tryte), so a trivm program
  travels as bytes and pkg writes it back as trytes
  (tryton.tbytes_write).

The archive is deterministic (sorted members, owner 0, time 0, gzip
without a name or a time), so building it again gives the same file
and the same hash.

## On a machine

| path | what |
|---|---|
| /pkg/store/NAME/VERSION-HHHHHHHH | a package's files, as the archive's root/ holds them (HHHHHHHH: the first 8 symbols of the file's hash; TFS names are at most 23 characters) |
| /pkg/profiles/RELEASE/bin | links to the programs of the packages installed for that release |
| /pkg/bin | a link to profiles/RELEASE/bin of the running release (PATH has /pkg/bin) |
| /pkg/db/pkg.sqlite | the database |
| /pkg/db/lock | held by a pkg that changes something (a directory with its pid) |
| /var/cache/pkg | downloaded package files (wipeable, as everything in /var) |
| /etc/pkg.conf | the mirrors, one `mirror URL` line each, tried in order |

- The database (SQLite through Tryton's sqlite3): the indexes last
  fetched (per release and machine: serial, the index's hash and the
  packages), the installed packages (release, name, version, file
  hash, store path, whether it was asked for or came as a dependency,
  what it depends on), the links each owns, the releases in the order
  they ran (`boots`) and those already migrated to. It lives in /pkg,
  beside what it describes, not in /var.
- **The database is the truth; the profile follows it.** A change is
  recorded first, in one transaction, and the profile's links are made
  after to match the records (a new link under a temporary name,
  renamed over the old one; links no record names are removed).
  `pkg boot` does the same at every boot, so a crash between the two
  is repaired. Every command that changes something holds
  /pkg/db/lock for its whole run; a lock whose pid is no running pkg
  (a crash) is taken over, by one rename so that of two pkgs only one
  can. A lock without a pid is being made and is left alone, except by
  `pkg boot`, which init runs before anything else could hold it.
- **Install:** fetch the file into /var/cache/pkg, check its size and
  hash against the index; unpack into a temporary directory in /pkg,
  checking every file's hash against the manifest, refusing paths
  that leave root/, names and versions that are no plain path
  component, and links outside bin/ and share/ or that are, hold or
  sit inside another link of this package or another; rename it into the store; record it; make the links. A
  power loss leaves a store directory no record names at worst, which
  `pkg gc` removes with the temporaries.
- **Dependencies** come from the index and are installed first; what a
  package depends on is recorded with it, so `pkg remove` refuses to
  take what an installed package needs even after a newer index
  dropped the dependency. A package installed only as a dependency
  goes away with `pkg autoremove` once nothing needs it, and stays one
  through upgrades.
- **Releases and A/B:** packages are installed for the running
  release. After the base moves to a new release, `pkg upgrade`
  installs what was asked for under the release that ran before it
  (the `boots` table) from the new release's index into a new
  profile (what the new release lacks is named and left out; what came
  as a dependency there but was asked for before is marked as asked
  for), and tries again at the next upgrade until all of it is in;
  the old release's profile and store stay, so if the base falls back
  to the old tree, init points /pkg/bin back at the old profile (`pkg
  boot`, at every boot) and the old packages are there.

## Commands

    pkg update                  fetch and check the index of this release
    pkg search [WORD]           the packages of the index
    pkg info NAME               one package
    pkg install NAME...         with their dependencies
    pkg remove NAME...
    pkg upgrade                 newer versions; after a base update, this release's set
    pkg list                    what is installed
    pkg autoremove              dependencies nothing needs any more
    pkg gc                      temporaries, unknown store directories, old cache files
    pkg boot                    /pkg/bin for the running release (init runs it)

## Building packages and their updates

- **Recipes** are in pkg/recipes, one `NAME.recipe` each: `key = value`
  lines (name, version, revision, summary, license, machines, depends)
  and `file` lines saying which built file goes where in the package.
  The programs themselves are built by the Makefile like the base's
  (ports/NAME or pkg/src/NAME), for each machine.
- **Licenses:** every package carries its license text as
  `file = share/licenses/NAME TEXT` and `link = share/licenses/NAME`:
  a port's text as licenses/components names it, or LICENSE for a
  package of trinix's own; `license =` is the same SPDX expression as
  the manifest's (licenses/check.py checks both). A GPL package also
  has `source = share/licenses/NAME.SOURCE` (and its link): mkmirror
  writes that file, which says where the package's Corresponding
  Source is. Given $TRINIX_SOURCE_COMMIT and $TRINIX_SOURCE_URL (a
  release's build sets them) it names the commit the package was built
  from and the archive of that source tree, which the mirror keeps
  under src/ for as long as it offers the package (GPL-3.0 section
  6(d)); without them it says the package was built from a development
  tree. When the release's index already lists the same
  version-revision and its package, less that note, is the same as the
  new build, the old package stays (from out/mirror/files or, in a
  release's build, $TRINIX_PREVIOUS_MIRROR, checked against the
  index's hash): its note names the older commit's source, which the
  mirror keeps, and `pkg upgrade` fetches screen only when it changed.
- **Manual pages:** a package carries the pages of its commands (man(7)
  for the form), each as a file and a link of its own:
  `file = share/man/man1/NAME.md man/man1/NAME.md` and
  `link = share/man/man1/NAME.md` (a port's converted troff page is
  `out/man/man1/NAME.md`). They appear in /pkg/share/man, which man
  searches after /usr/share/man; install.sh leaves a page a recipe
  names out of the base. The man suite checks that every program in
  /pkg/bin of a new disk has one.
- `make mirror` (pkg/mkmirror.py) builds the package files of every
  recipe for both machines, writes out/mirror (the tree above) and
  signs each index with out/pkg-key (made on the first run; the public
  half goes into the image's /usr/share/pkg/keys). It only adds files,
  and it raises an index's serial only when the index changes.
- **An update** is a recipe change: a new upstream version, or the same
  version with the revision raised (a fix, a rebuild). `make mirror`
  then adds the new file and rewrites that release's indexes; machines
  get it with `pkg update && pkg upgrade`. mkmirror holds a lock on
  the mirror while it reads, raises and signs a serial, so two runs
  never sign different indexes with one serial; it writes the
  signature, then the index, each renamed into place (a client that
  reads between the two sees a signature that does not check and tries
  again later).
- **A new base release:** bump os/release and tag; the same recipes
  build that release's set under releases/NEW/ (`mkmirror.py --release
  NEW` builds it before os/release moves); the old release's tree
  stays as it is.
- A release is built twice and compared before anything is signed
  (the builds are reproducible: SOURCE_DATE_EPOCH stamps what tfs
  writes); the signing key never is in the tree; mirror.trinixos.com
  gets the files first and the indexes last. Its images carry the
  release's public key (install.sh: TRINIX_PKG_KEY_NAME, the key's
  file name in /usr/share/pkg/keys) and name the real mirror
  (TRINIX_PKG_MIRROR_URL: /etc/pkg.conf says it, and /etc/hosts no
  longer sends the name to the host).

## The mock mirror

There is no mirror.trinixos.com yet. Development images resolve it to
the host (`10.0.2.2 mirror.trinixos.com` in /etc/hosts) and use
`mirror http://mirror.trinixos.com:8180/` in /etc/pkg.conf;
`./trinix.sh` serves out/mirror on the host's 127.0.0.1:8180 while
trinix runs. A release image keeps the real URL,
`https://mirror.trinixos.com/`.

## Default packages

The disk comes with some packages installed (pkg/default lists them,
per machine). install.sh installs them with the same pkg.ty under the
host's python3 into a staging tree (`pkg --root`), then copies that
into the image, so the image holds exactly what `pkg install` would
have made inside trinix, database included.
