# MOUNT(8)

## NAME

mount, umount - list, mount and unmount file systems

## SYNOPSIS

    mount
    mount [-r] [-o OPTIONS] DEVICE DIR
    mount [-r] DIR | DEVICE
    mount -a
    mount -o remount,ro DIR
    mount -o remount,rw DIR
    umount [-f] DIR | DEVICE
    umount -a

## DESCRIPTION

Without arguments **mount** lists what is mounted, from /proc/mounts,
as `DEVICE on DIR type TYPE (OPTIONS)`: the root (TFS), proc on /proc,
devfs on /dev, and the TFS file systems mounted besides.

`mount DEVICE DIR` mounts the TFS on a disk or partition (`/dev/sda1`,
`/dev/nvme0n1p3`) on directory DIR (absolute). With one argument the
rest comes from /etc/fstab, by its device or its directory. `-r` or
`-o ro` mounts it read-only. A file system that was not cleanly
unmounted is refused read-write: run `fsck -y DEVICE` first.

`mount -a` mounts every TFS entry of /etc/fstab that is not `noauto`
and not mounted yet, the order of the file; an entry whose pass field
is not 0 is checked first with `fsck -p` and left out when fsck could
not repair it. init(8) runs `mount -a` at boot once `/` is writable.

`mount -o remount,ro DIR` makes a mounted file system (or `/`)
read-only and marks its disk clean; it fails at once with EBUSY while
a file on it is open for writing. `remount,rw` makes it writable.

**umount** detaches the file system on DIR (or the one DEVICE is
mounted from). It refuses while a process works in it or has a file
in it open. `umount /` remounts the root read-only, as the root cannot
be detached. `umount -a` detaches all but `/`, the last mounted first.
`-f` detaches a file system whose disk is gone without marking it.

At boot the kernel grows a clean root TFS to the size of its device
when the device is larger. The kernel mounts `/` read-only, and init
remounts it read-write after the disk has passed fsck(8). Mounting and
unmounting need root.

## OPTIONS

- **-a**: everything in /etc/fstab (mount), or everything but / (umount).
- **-r**: read-only.
- **-o** *OPTIONS*: comma separated: `ro`, `rw`, `remount`.
- **-t tfs**: accepted; TFS is the only type mounted.
- **-f** (umount): the disk is gone; do not mark it clean.

## EXIT STATUS

0 on success, 1 when something could not be mounted or unmounted, 2 for
a wrong command line.

## FILES

- `/etc/fstab`: the file systems to mount (fstab(5)).
- `/proc/mounts`: what is mounted.

## EXAMPLES

    fdisk /dev/nvme0n1 add 50G tfs     # a partition, /dev/nvme0n1p3
    newfs /dev/nvme0n1p3
    mkdir /data
    mount /dev/nvme0n1p3 /data
    echo "/dev/nvme0n1p3 /data tfs rw 0 2" >> /etc/fstab
    umount /data
    mount -o remount,ro /

## STANDARDS

Not in POSIX. After the BSDs' mount(8): only TFS file systems, on
block devices.

## SEE ALSO

fstab(5), mount(2), newfs(8), fdisk(8), fsck(8), df(1), devfs(4)
