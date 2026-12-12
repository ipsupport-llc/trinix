# NEWFS_MSDOS(8)

## NAME

newfs_msdos - make an empty FAT32 file system on a device

## SYNOPSIS

    newfs_msdos [-L LABEL] [-n] DEVICE

## DESCRIPTION

**newfs_msdos** makes an empty FAT32 file system over the whole of
DEVICE, a partition (`/dev/nvme0n1p1`, `/dev/sda1`) or an image file:
a boot sector with the BIOS parameter block Microsoft's FAT32
specification gives, the FSInfo sector and its backup, the backup
boot sector at sector 6, the two FATs with their media and
end-of-chain entries, and an empty root directory cluster with the
volume label. Whatever the device held is lost.

Sectors are 512 bytes, the reserved area 32 sectors, and the cluster
size is chosen from the device's size as the specification's table
does (4 KiB from 260 MiB to 8 GiB, up to 32 KiB past 32 GiB). A
device below FAT32's smallest cluster count (65525, about 32 MB) is
refused; a smaller FAT is not made.

U-Boot's `fatload` boots from the result; bootfat(8) reads and writes
its root directory, and other systems mount it.

## OPTIONS

- **-L** *LABEL*: the volume label, up to 11 characters (the default
  is `NO NAME`).
- **-n**: print the layout and write nothing.

## EXIT STATUS

0 on success, 1 on failure (with a message), 2 for a wrong command
line.

## EXAMPLES

    fdisk /dev/sda add 64M fat
    newfs_msdos -L BOOT /dev/sda1
    bootfat -f /dev/sda1 put Image kernel.elf

## STANDARDS

Not in POSIX. Named after FreeBSD's newfs_msdos(8); the file system
is Microsoft's FAT32. No FAT12 or FAT16 is made, and there are no
options for sector sizes, geometry or reserved areas beyond the
specification's defaults.

## SEE ALSO

fdisk(8), newfs(8), bootfat(8), mount(8)
