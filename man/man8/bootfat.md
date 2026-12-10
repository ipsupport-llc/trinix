# BOOTFAT(8)

## NAME

bootfat - the files on a board's boot partition

## SYNOPSIS

    bootfat [-f dev] ls
    bootfat [-f dev] get name file
    bootfat [-f dev] put [-k] name file
    bootfat [-f dev] rm name
    bootfat [-f dev] touch name

## DESCRIPTION

**bootfat** reads and writes the files in the root directory of a
FAT16 or FAT32 filesystem: on a VisionFive 2, the first partition of
the disk the root is on (the SD card's `/dev/mmcblk1p1`, or
`/dev/nvme0n1p1` when the system runs from the NVMe drive), from which
U-Boot loads the kernel (`Image`). It works on the raw partition, so
it needs root and the board;
the filesystem is never mounted. sysupdate(8) uses it to install a new
kernel, and the bootfat service settles that update at the next boot
(docs/BOARDS.md "First login and updates").

A *name* is an 8.3 name, matched without regard to case; files are
created with upper-case short names, which U-Boot finds in any case.
**get**, **rm** and **touch** also find a file by its long (VFAT) name:
a `vf2.dtb` copied from macOS has the short name `VF2~1.DTB`. **put**
refuses a name that is only a long name, since writing the file anew
would drop the long name U-Boot loads it by.

- **ls** lists the files and their sizes.
- **get** copies a file out to *file*.
- **put** writes *file* as *name*. The new contents go to free
  clusters and are read back and compared before any directory entry
  changes, so the old file stays whole until then. With **-k** the old
  file stays as *name*.OLD (replacing an earlier one); *name* must then
  have no extension. The new entry is made first, after the old one,
  and the old one is then renamed in one sector write: a reader that
  takes the first match, as U-Boot does, finds the old file until that
  write and the new one after it. A power loss at any point leaves one
  of the two whole.
- **rm** removes a file.
- **touch** makes an empty file if there is none.

A **put -k** cut between its two directory writes can leave two
entries of *name*, the old file first. **put** and **rm** first remove
such later entries, which no reader sees, so that renaming or removing
the first never brings a cut one forward.

It refuses, before writing anything, a FAT32 whose copies are not
mirrored, a source that is not a regular file, a full root directory,
a name that is a directory, and a filesystem larger than the device.
Writers are serialized with flock(2) on the device.

The long-name entries of a file that is renamed or removed go with
it. Directories other than the root are not handled.

## OPTIONS

- **-f** *dev*: the device or image file, instead of
  `$BOOTFAT_DEV` or `/dev/mmcblk1p1`.

## EXIT STATUS

0 on success; 1 for an error (the message says what, and a failed
**put** has changed nothing a reader sees); 2 for a usage error.

## ENVIRONMENT

- `BOOTFAT_DEV`: the device or image file when **-f** is not given.

## FILES

- `/dev/mmcblk1p1`: the boot partition (device 10), for root only.
- `/etc/rc.d/bootfat`: the service that settles a kernel update
  (`TRIAL1` to `TRIAL9` on the boot partition).

## EXAMPLES

    bootfat ls
    bootfat put -k Image /tmp/Image
    bootfat put vf2.dtb jh7110-starfive-visionfive-2-v1.2a.dtb

## SEE ALSO

sysupdate(8), sysctl(8)
