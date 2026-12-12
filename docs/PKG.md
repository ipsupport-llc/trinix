# Packages: pkg, recipes, mirrors, releases

How software outside the base is built, published, installed and
updated, and how the base itself is updated within its release line
(the base set and sysupdate, below). pkg is pkg/pkg.ty (the command
line) and its modules pkg/pkg_*.py (.py, so that the host's python3
finds them too); it is also sysupdate. This is the system as built.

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
- os/release is the release line (0.1); the base's own version is a
  release of that line, X.Y.Z or X.Y.Z-rc.N, which release/build.py
  gives install.sh as $TRINIX_VERSION; a development build is
  X.Y-dev.N (N: git's commit count, as the kernel's build id). It is
  `TRINIX_VERSION` in /usr/lib/os-release, and VERSION and PRETTY_NAME
  name it (`VERSION="0.1.1 (Setun)"`); VERSION_ID stays the line, which
  is what pkg serves.

## A mirror

A static tree, served as files (mirror.trinixos.com; any web server or
bucket will do):

    releases/0.1/trivm/index        the index of release 0.1 for trivm
    releases/0.1/trivm/index.sig    its Ed25519 signature
    releases/0.1/riscv64/index      (and x86_64/index: the same for each machine)
    releases/0.1/riscv64/index.sig
    releases/0.1/trivm/base         the index of the base set of 0.1 for trivm
    releases/0.1/trivm/base.sig     (and riscv64's, x86_64's): sysupdate's, below
    files/<hash>.tpk                a package file, named by its hash
    files/<hash>.tbase              a base set, named by its hash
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
| /pkg/store/NAME/VERSION-HHHHHHHH | a package's files, as the archive's root/ holds them (HHHHHHHH: the first 8 symbols of the file's hash; names short enough for the store's directory names, a choice kept from when TFS names had at most 23 characters) |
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
- **File modes** are 644 for data and 755 for programs. A signed
  manifest may also mark a direct `bin/NAME` file 4755. pkg applies
  the mode to a verified file owned by root before publishing the store
  directory. The image builder supplies root ownership for files
  copied from a host staging tree.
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
    sysupdate check             is there a newer base of this line? (pkg update runs it too)
    sysupdate                   install it into the idle tree and slot (root)
    sysupdate status            the running base, the idle tree, the last check

## Building packages and their updates

- **Recipes** are in pkg/recipes, one `NAME.recipe` each: `key = value`
  lines (name, version, revision, summary, license, machines, depends)
  and `file` lines saying which built file goes where in the package.
  `setuid = bin/NAME` selects mode 4755 for a file under bin/, with
  optional machine names as on a `file` line.
  The programs themselves are built by the Makefile like the base's
  (ports/NAME or pkg/src/NAME), for each machine. A Tryton package is
  pkg/src/NAME/NAME.ty and the modules it imports beside it; its build
  depends on every .ty and .py file there. In pkg/src/games each game
  the recipe names (`file = bin/NAME`) is a program, and the other .ty
  files are modules the games share. The base installer uses recipe
  source paths to omit packaged port executables and manual pages from
  the base image. A base command and its manual can share a name with
  a different program in a package.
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
  recipe for both machines (one the index already has, unchanged
  file for file, is kept rather than packed again), writes out/mirror
  (the tree above) and signs each index with out/pkg-key (made on the
  first run; the public half goes into the image's
  /usr/share/pkg/keys). It only adds files, and it raises an index's
  serial only when the index changes.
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

## The base set (sysupdate)

The base of a line (os/release, X.Y) is updated in place, as its
packages are, by a newer release of the same line: one signed **base set** per line and machine,
written by `sysupdate` into the idle base tree and kernel slot
(docs/OS.md "The base: trees A and B"). A line follows itself only:
X.Y.Z-rc.N < X.Y.Z < X.Y.Z+1, and a development build X.Y-dev.N comes
before all of them; never another line.

**The set** (pkg/mkbase.py, `make baseset`, part of `make mirror`) is
the base tree and the kernel exactly as os/install.sh puts them on a
disk, one source of truth: mkbase makes a new image with os/mkdisk.sh
(or takes one, `--image`: release/build.py gives it the release's own
image) and takes out of it, with `tfs export`, the active tree (/usr)
and /boot's kernel and kernel.map. It is a gzip'd ustar archive in the
machine's own units, the form trinix's tar reads and writes: on trivm a
member's size counts trytes and the archive is in its byte view
(<tbytes.h>), so `tar -xzf` inside trinix writes every file back
exactly, setuid modes and links too; on a binary machine (riscv64,
x86_64) a plain tar.gz. It is
too big (some 15 MB, 37 million trytes unpacked) for pkg's way of
unpacking a package in memory, which is why it is not a .tpk. Members:

    +base/MANIFEST    trinix-base 1, release, machine, version, codename, commit,
                      kernel (build id), then `dir MODE PATH`, `file MODE HASH SIZE PATH`
                      (SIZE in units, HASH of the byte view) and `link PATH TARGET` lines
    +base/kernel      the kernel (/boot/kernel, or kernel.elf on riscv64 and x86_64)
    +base/kernel.map  its symbols
    +base/visionfive2.map  the SD-boot Image's symbols (riscv64 releases)
    bin/ ... share/   the tree, sorted; owner 0; one time (SOURCE_DATE_EPOCH
                      or the commit's), so a second build gives the same file

On a VisionFive 2 SD root, `sysupdate` puts the board map in the new
tree under `lib/visionfive2.map`. U-Boot loads the matching release's
`Image` from FAT, and the kernel matches its build ID to the installed
slot to mount the corresponding tree. See the [board guide](BOARDS.md#first-login-and-updates).

**Its index**, `releases/X.Y/MACHINE/base`, is `key value` lines:
`trinix-base 1`, `release`, `machine`, `serial` (it grows only when the
index changes, as a package index's does), `version`, `codename`,
`commit`, `kernel` (the build id), `file HASH SIZE` (the set) and `size`
(the room the tree takes, in units: whole blocks per file, a block per
directory and link). `base.sig` signs it with the pkg key, like the
package index; the first line of each keeps one from passing for the
other. mkbase signs with out/pkg-key; a release signs it again with the
release's package key (release/build.py).

**sysupdate** is pkg under another name (/usr/bin/sysupdate is a link
to pkg; pkg.ty looks at its argv[0]), sharing the mirrors of
/etc/pkg.conf, the keys and the index checks:

- `sysupdate check` fetches the base index of the running line
  (VERSION_ID) and machine from every mirror, takes the highest good
  serial, refuses one lower than the last taken or the same serial
  with other contents (/var/db/sysupdate/base keeps it), and says
  `trinix VERSION (CODENAME) is available: sysupdate` when it is newer
  than the running TRINIX_VERSION. `pkg update` runs the same check,
  silently but for that line.
- /var/db/sysupdate/notice holds that line, or "... is installed:
  reboot to start it" after an install; the login shell prints it after
  /etc/motd. `pkg boot` (init, every boot, no network) clears the
  pending install and makes the notice match the running base again.
- `sysupdate` (root) checks, then refuses when nothing is newer, when
  an install waits for a reboot (/var/db/sysupdate/pending), when the
  slot that runs is not the boot block's active one (`kinstall -l`:
  /proc/bootinfo is only what the firmware saw), on a disk without the
  trees, or when free space and the idle tree's room together are less
  than the set's `size` plus the download (it says how many blocks;
  what an interrupted update left in /var/cache/sysupdate is removed
  first). Then it streams the set into /var/cache/sysupdate, hashing it as it
  comes (it never holds it in memory), empties the idle tree, unpacks
  the set into it (`tar -xzf ... -C /system/IDLE`), checks the
  manifest's line, machine and version against the index, and runs
  `kinstall -t IDLE` with the set's kernel and map: the kernel into the
  idle slot bound to the idle tree, on trial, one write of the boot
  block switching both. The kernel and map go to /boot/kernel and
  /boot/kernel.map, as install.sh has them; /etc, /home, /var, /pkg
  stay. Packages need nothing: the line, and so their release, is the
  same.
- `sysupdate status`: the running version, slot and tree, the idle
  tree's version, the boot block, the pending install and the last
  check.

The suites sysupdate and rv64sysupdate run all of it against a mock
mirror: an update, the reboot into it, what stays, the tree written
equal to the image's, refused indexes, and a set whose kernel never
starts, from which the firmware falls back.

## The mock mirror

There is no mirror.trinixos.com yet. Development images resolve it to
the host (`10.0.2.2 mirror.trinixos.com` in /etc/hosts) and use
`mirror http://mirror.trinixos.com:8180/` in /etc/pkg.conf;
`./trinix.sh` serves out/mirror on the host's 127.0.0.1:8180 while
trinix runs. A release image keeps the real URL,
`https://mirror.trinixos.com/`. After `make mirror` (which builds the
base set too) and a commit, `sysupdate` inside a running development
trinix installs the new base from it (X.Y-dev.N grows with each commit).

## Default packages

The disk comes with some packages installed (pkg/default lists them,
per machine). install.sh installs them with the same pkg.ty under the
host's python3 into a staging tree (`pkg --root`), then copies that
into the image, so the image holds exactly what `pkg install` would
have made inside trinix, database included.
