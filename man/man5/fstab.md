# FSTAB(5)

## NAME

fstab - the file systems to mount at boot

## SYNOPSIS

    /etc/fstab

## DESCRIPTION

Each line names a file system, in six fields separated by spaces or
tabs; `#` starts a comment, and blank lines are ignored:

    DEVICE     DIR     TYPE  OPTIONS  DUMP  PASS
    /dev/nvme0n1p3  /data  tfs  rw  0  2

- *DEVICE*: a disk or partition, `/dev/nvme0n1p3`, `/dev/sda1`.
- *DIR*: the directory it is mounted on, an absolute path that exists.
- *TYPE*: `tfs`, the file system trinix makes (newfs(8)). Lines of
  other types (`proc`, `devfs`) are passed over: those are always
  there.
- *OPTIONS*: comma separated: `rw` (the default), `ro`, `noauto` (not
  by `mount -a`, only by name).
- *DUMP*: kept for the format; not used.
- *PASS*: 0 mounts it unchecked; any other number has `fsck -p` check
  it first, and a file system fsck cannot repair is left unmounted.

The last three fields may be left out (`rw 0 0`). The root is not
listed: the kernel takes it from `root=` (docs/BOARDS.md) and init(8)
checks and remounts it. At boot, after `/` is writable, init runs
`mount -a`, which mounts the entries in the order of the file; the
kernel marks each clean at shutdown.

## EXAMPLES

    # a data partition on the NVMe drive, checked at boot
    /dev/nvme0n1p3  /data      tfs  rw         0  2
    # a USB stick, mounted by hand: mount /mnt/stick
    /dev/sda1       /mnt/stick tfs  rw,noauto  0  0

## STANDARDS

The BSD and Linux format; trinix mounts only TFS.

## SEE ALSO

mount(8), newfs(8), fdisk(8), fsck(8), init(8)
