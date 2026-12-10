# SYSUPDATE(8)

## NAME

sysupdate - update the base system from a signed mirror

## SYNOPSIS

    sysupdate [--mirror URL] check
    sysupdate [--mirror URL]
    sysupdate status

## DESCRIPTION

The base system (the kernel, the libraries, the commands in /bin and
/sbin, the headers, the sources and the manual) is one release, which
lives twice on the disk: in the base trees /system/A and /system/B,
each bound to a kernel slot, A or B. One pair runs; the other is the
spare. **sysupdate** updates the base within its release line (0.1
goes to 0.1.1, 0.1.2 and so on, never to 0.2) by writing a newer
release into the spare pair, from the mirrors pkg(8) uses.

Each mirror holds, for each release line and machine, one base set:
the base tree and the kernel exactly as a new disk of that release
has them, packed in one file named by its SHA-256 hash, and its index,
`releases/X.Y/MACHINE/base`, which names the version, the code name,
the commit it was built from, the kernel's build id, the set's hash
and size and the room the base takes, signed with the key pkg trusts.

Versions are ordered within a line: a candidate X.Y.Z-rc.N comes before
X.Y.Z, which comes before X.Y.Z+1. A development build (X.Y-dev.N in
its /usr/lib/os-release) comes before every release of its line.

sysupdate is pkg under another name: /usr/bin/sysupdate is a link to
pkg, and they share the mirrors, the keys and the checks.

## COMMANDS

- **check**: fetch the base index of this release line and machine
  from each mirror in /etc/pkg.conf, check its signature against the
  keys in /usr/share/pkg/keys, and keep the one with the highest
  serial in /var/db/sysupdate. An index with a lower serial than the
  last one taken, or the same serial and other contents, is refused,
  so a mirror cannot bring back an old base. It says
  `trinix VERSION (CODENAME) is available: sysupdate` when the index
  names a newer release than the running one, and leaves the same line
  in /var/db/sysupdate/notice, which a login shell prints after
  /etc/motd. `pkg update` runs this check too, and says the line only
  when there is something newer. Nothing checks at boot or on its own.
- (no command): check, then, if the mirrors have a newer release,
  install it, as root:
  1. fetch the set into /var/cache/sysupdate, checking its size and
     hash as it comes; a download that fails or breaks off is started
     again, three times a mirror, before the next mirror is tried;
  2. empty the idle base tree (the one not running) and unpack the set
     into it, every file with its mode and links as a new disk has
     them;
  3. put its kernel into the idle kernel slot with kinstall(8), bound
     to that tree, on trial: one write of the boot block switches the
     kernel and the base together. The kernel and its symbols also go
     to /boot/kernel and /boot/kernel.map, as on a new disk.

  Reboot to start the new release. Once it is up, init confirms it and
  it stays. If its kernel never starts well (three boots, or a bad
  checksum), the firmware goes back to the old slot, and the old base
  comes back with it.

  On a VisionFive 2 with an SD root, sysupdate also writes the new
  kernel to the SD card's boot partition with bootfat(8): first a file
  `TRIALn` naming the new kernel slot, then the kernel as `Image` (the
  previous one stays as `Image.old`). U-Boot tries the new kernel once
  and falls back to `Image.old` if that boot does not settle the
  trial; the bootfat service settles it at boot (the marker goes once
init sees the system up), and after a fallback
  puts the running kernel back and makes its slot active again
  (docs/BOARDS.md). The Image's build ID selects the matching installed
  base and kernel map. A base set without the board's Image, or a boot
  partition that cannot be written, makes sysupdate say so: copy
  `Image` from the release's VisionFive 2 archive by hand then.

  /etc, /home, /var, /pkg and your files are outside the trees and stay
  as they are; packages are bound to the release line, which does not
  change, and keep working. sysupdate refuses when the mirrors have
  nothing newer, when an update already waits for a reboot, when the
  slot that runs is not the one the boot block names (the boot menu
  picked it), on a disk without the trees and slots, and when the disk
  has too little room (it says how many blocks it needs).
- **status**: the running release, slot and tree; what the idle tree
  holds; the slots as the boot block has them now (as root); an update
  waiting for a reboot; and the last check and what it found.

## OPTIONS

- **--mirror** *URL*: use this mirror instead of those in
  /etc/pkg.conf; may be given more than once. A URL that begins with
  `file:` names a directory.

## EXIT STATUS

0 when the check or the update went well, or there was nothing newer;
1 on an error (no good index, a refused one, a set that does not
check, too little room, not root, a lock held by another sysupdate); 2
for a wrong command line.

## FILES

- `/etc/pkg.conf`: the mirrors (pkg.conf(5)).
- `/usr/share/pkg/keys/*.pub`: the keys a base index must be signed with.
- `/usr/lib/os-release`: the running line (VERSION\_ID), version
  (TRINIX\_VERSION) and machine.
- `/var/db/sysupdate/base`: the last base index taken.
- `/var/db/sysupdate/checked`: when.
- `/var/db/sysupdate/notice`: the line login shells print, when there
  is one.
- `/var/db/sysupdate/pending`: the release written and waiting for a
  reboot.
- `/var/db/sysupdate/lock`: held while sysupdate installs.
- `/var/cache/sysupdate`: the set while it is installed.
- `/system/A`, `/system/B`: the base trees; `/usr` is the running one.

## EXAMPLES

    sysupdate check
    sysupdate
    reboot
    sysupdate status
    sysctl kernel.bootslot kernel.basetree

## STANDARDS

Not in POSIX; trinix's own. The trees and slots are described in
/usr/share/doc/reference/OS.md ("The base: trees A and B", "Kernel
slots A and B"), and the handbook's 09-boot-and-updates.md says how to
update. On the host, `trinix update` updates the emulator and its
launcher, not the base inside a disk.

## SEE ALSO

pkg(8), kinstall(8), pkg.conf(5), init(8), sysctl(8), sh(1)
