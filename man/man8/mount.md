# MOUNT(8)

## NAME

mount, umount - list the file systems, or remount the root

## SYNOPSIS

    mount
    mount -o remount,ro /
    mount -o remount,rw /
    umount /

## DESCRIPTION

trinix has one disk file system, TFS on /dev/disk, mounted on `/`,
and proc on /proc. Nothing else can be mounted, and neither can be
taken away; what can change is whether `/` may be written.

Without arguments **mount** lists what is mounted, from /proc/mounts,
as `DEVICE on DIR type TYPE (OPTIONS)`.

`mount -o remount,ro /` makes the root read-only and marks the disk
clean. It fails at once with EBUSY while any file is open for
writing. From then on every change fails with EROFS:
creating, writing, truncating, removing, renaming, linking, chmod,
chown and changing times. Devices stay writable.
`mount -o remount,rw /` makes it writable again and marks the disk not clean.

At boot the kernel grows a clean root TFS to the size of its device
when the device is larger and the old file system has room to relocate
the blocks in the way. The console reports growth before the root
mount. An interruption before the superblock update leaves the old
file system for boot-time fsck(8).

**umount** `/` does the same as `mount -o remount,ro /`: the root
cannot be detached.

The kernel mounts `/` read-only at boot, and init(8) remounts it
read-write after the disk has passed fsck(8). A read-only root is what
fsck needs to repair it while the system runs. Changing the mount
needs root.

## OPTIONS

- **-o** *remount,ro*, or *ro,remount*: make `/` read-only.
- **-o** *remount,rw*, or *rw,remount*: make `/` read-write.

## EXIT STATUS

0 on success, 1 when the remount fails or the directory is not `/`,
2 for a wrong command line.

## FILES

- `/proc/mounts`: what is mounted.
- `/dev/disk`: the disk.

## EXAMPLES

    mount
    mount -o remount,ro /
    fsck -f -y
    reboot

## STANDARDS

Not in POSIX. trinix's mount takes only the root and only these two
options; there is no /etc/fstab, no -t, and no other device to mount.
/usr/share/doc/reference/OS.md, "Mounts", describes the system call.

## SEE ALSO

fsck(8), init(8), df(1), disk(4)
