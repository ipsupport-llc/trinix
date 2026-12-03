# SYNC(1)

## NAME

sync - write cached file data to disk

## SYNOPSIS

    sync

## DESCRIPTION

**sync** asks the system to write to disk all file data it still holds
in memory, and returns when that is done.

On trinix the kernel's disk cache is write-through: every write is in
the disk image when it is made. The image is a file of the host that
runs the emulator, which may keep it in its own cache; **sync** makes
the emulator write it to the host's disk (sync(2)). The emulator also
does that at shutdown and reboot.

## EXIT STATUS

0.

## STANDARDS

The program every Unix system has, with no options. This is sbase's
sync (suckless.org, MIT license), built unchanged.

## SEE ALSO

sync(2), fsync(2), shutdown(8), reboot(8), mount(8)
