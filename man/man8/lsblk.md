# LSBLK(8)

## NAME

lsblk - list the disks and their partitions as a tree

## SYNOPSIS

    lsblk [-f] [-n]

## DESCRIPTION

**lsblk** prints the block devices /proc/partitions lists, each disk
with its partitions indented under it (a partition's name is its
disk's name plus the number: `nvme0n1p1` under `nvme0n1`, `sda1`
under `sda`):

- **NAME**: the device's name in /dev.
- **SIZE**: the size (K, M, G or T).
- **TYPE**: `disk` or `part`.
- **MOUNTPOINT**: where it is mounted, from /proc/mounts.

## OPTIONS

- **-f**: add the FSTYPE and LABEL columns: `tfs` where the TFS
  superblock's magic is there, `vfat` for a FAT boot sector (its
  volume label under LABEL), empty otherwise. The first sectors of a
  device are root's to read: another user sees what /proc tells, with
  FSTYPE and LABEL empty.
- **-n**: no header line.

## EXIT STATUS

0 on success, 1 when /proc/partitions cannot be read, 2 for a wrong
command line.

## EXAMPLES

    # lsblk -f
    NAME               SIZE TYPE FSTYPE LABEL       MOUNTPOINT
    nvme0n1           1024M disk
      nvme0n1p1        64M part vfat   BOOT
      nvme0n1p2       400M part tfs
      nvme0n1p3       557M part tfs                 /data
    sda                 16G disk
      sda1            1000M part vfat   STICK
      sda2             15G part tfs                 /stick

## STANDARDS

Not in POSIX. Named after util-linux's lsblk(8), of which it has the
table only: no columns for major:minor, model or UUIDs, no list or
pairs output.

## SEE ALSO

fdisk(8), mount(8), df(1), devfs(4)
