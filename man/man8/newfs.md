# NEWFS(8)

## NAME

newfs - make an empty TFS on a disk or partition

## SYNOPSIS

    newfs [-i INODES] [-n] DEVICE

## DESCRIPTION

**newfs** makes the binary TFS (the file system of trinix on byte
machines, docs/OS.md "Disk layout") over the whole of DEVICE, a disk
or partition (`/dev/nvme0n1p3`, `/dev/sda1`): a boot block with two
empty kernel slots, the superblock, the inodes, the block bitmap and an
empty root directory, marked clean. Only those blocks are written; the
kernel zeroes a data block when a file first takes it, so a large
partition is made in seconds. Whatever the device held is lost.

Mount the result with mount(8); fsck(8) checks it.

## OPTIONS

- **-i** *INODES*: the number of inodes (files and directories); the
  default is one for every 16 blocks (64 KiB).
- **-n**: print the layout and write nothing.

## EXIT STATUS

0 on success, 1 on failure (with a message). On trivm, which has no
block devices, it fails at once.

## EXAMPLES

    fdisk /dev/sda add tfs
    newfs /dev/sda1
    mount /dev/sda1 /mnt

## STANDARDS

Not in POSIX. Named after the BSDs' newfs.

## SEE ALSO

fdisk(8), mount(8), fsck(8), fstab(5)
