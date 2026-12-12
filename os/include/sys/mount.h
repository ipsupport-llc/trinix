/* sys/mount.h - mounting TFS file systems (syscall 60, root only, not
 * in a jail; docs/OS.md "Mounts"). The root is the machine's disk; others
 * are on block devices (/dev/nvme0n1p3, /dev/sda1) on directories. */
#ifndef _SYS_MOUNT_H
#define _SYS_MOUNT_H
#define MNT_RDONLY 1        /* mount or remount read-only */
#define MNT_FORCE  8        /* unmount although its disk is gone */
/* mount the TFS on block device dev on directory dir (absolute) */
int mount(const char *dev, const char *dir, int flags);
/* unmount the file system mounted on dir (EBUSY while anything in it is in use) */
int unmount(const char *dir, int flags);
/* make the file system whose root dir is read-only or read-write */
int remount(char *dir, int readonly);
#endif
