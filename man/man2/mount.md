# MOUNT(2)

## NAME

mount, unmount, remount - attach, detach and switch TFS file systems

## SYNOPSIS

    #include <sys/mount.h>

    int mount(const char *dev, const char *dir, int flags);
    int unmount(const char *dir, int flags);
    int remount(char *dir, int readonly);

## DESCRIPTION

The root file system is the machine's disk (or, on a VisionFive 2, the
partition `root=` names). **mount** attaches the TFS on block device
*dev* (a disk or partition in /dev: `/dev/nvme0n1p3`, `/dev/sda1`) on
directory *dir*, an absolute path: from then on *dir* shows the new
file system's root, and `..` of that root leads back up past *dir*.
*flags* MNT_RDONLY mounts it read-only. A file system that was not
cleanly unmounted is mounted only read-only (EUCLEAN otherwise): fsck(8)
it first. Up to 7 file systems may be mounted besides the root.

**unmount** detaches the file system mounted on *dir*. It fails with
EBUSY while anything on it is in use: a process's working directory, an
open file, a file system mounted inside it. MNT_FORCE skips marking the
disk clean (its disk is gone).

**remount** makes the file system whose root *dir* is (the root `/`
or a mounted one) read-only (*readonly* 1) or read-write (0).
Going read-only fails with EBUSY while a file on it is open for writing;
otherwise the disk is marked clean. Going read-write marks it in use.

On a read-only file system every change fails with EROFS: creating,
writing, truncating, removing, renaming, linking, chmod, chown and
utime. Links and renames from one file system to another fail with
EXDEV; mv(1) copies instead. A mounted disk takes no raw writes through
/dev (EBUSY): they would go past the kernel's cache. When a mounted
disk goes away (a USB stick pulled) its file system fails from then on:
reads give zeros, it turns read-only, and it stays until unmounted.

All three are the kernel's call 60, `mount(path, flags, device)`, with
flags 1 read-only, 2 attach, 4 detach, 8 force. Only root may call it,
and not in a jail.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the caller's effective uid is not 0, or it is jailed.
- **ENOTBLK**: *dev* is not a block device.
- **EINVAL**: *dev* holds no TFS; *dir* is not a mount point (unmount,
  remount) or not absolute.
- **EUCLEAN**: a read-write mount of a file system that was not
  cleanly unmounted.
- **EBUSY**: *dev* or a partition of its disk is mounted already; *dir*
  is a mount point already; unmount of a file system in use; going
  read-only while a file is open for writing.
- **ENOTDIR**: *dir* is not a directory.
- **ENOSPC**: 7 file systems are mounted already.
- **ENODEV**: the machine's blocks are not 512-byte sectors (trivm).
- **ENOENT**, **EACCES**, **ENAMETOOLONG**, **EFAULT**: a path cannot be
  looked up or read.

## STANDARDS

mount and unmount after the BSDs' calls of those names, with a device
path instead of file system arguments. remount is trinix's own.

## SEE ALSO

mount(8), fstab(5), newfs(8), fdisk(8), fsck(8), devfs(4), statfs(2)
