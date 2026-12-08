# REMOUNT(2)

## NAME

remount - make the root file system read-only or read-write

## SYNOPSIS

    #include <sys/mount.h>

    int remount(char *path, int readonly);

## DESCRIPTION

trinix has one disk file system, on `/`; it cannot be unmounted, only
switched between read-only and read-write. **remount** does that:
*path* must name the root directory, and *readonly* 1 makes it
read-only, 0 read-write. Only root may call it.

Going read-only does not wait: if any disk file is open for writing
the call fails with EBUSY. Otherwise the disk is marked clean (the
cache writes through, so nothing is pending) and the kernel prints
`trinix: / remounted read-only (clean)`. Going read-write marks the
disk in use again.

On a read-only root every change fails with EROFS: creating, writing,
truncating, removing, renaming, linking, chmod, chown and utime.
Devices and /proc stay writable. Asking for the state the root is in
already does nothing and succeeds.

The kernel's call is number 60, `mount(path, ro)`; mount(8) uses it
for `mount -o remount,ro /` and `remount,rw`, `umount /` for read-only,
and init(8) to make the root read-write at boot.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EPERM**: the caller's effective uid is not 0.
- **EINVAL**: *path* is not the root directory.
- **EBUSY**: going read-only while a disk file is open for writing.
- **ENOENT**, **ENOTDIR**, **EACCES**, **ENAMETOOLONG**: *path* cannot
  be looked up.
- **EFAULT**: *path* is outside the process.

## STANDARDS

trinix's own: there is no general mount call, since there is only the
one disk file system.

## SEE ALSO

mount(8), init(8), shutdown(8), statfs(2), poweroff(2)
