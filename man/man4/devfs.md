# DEVFS(4)

## NAME

devfs - the device files in /dev

## SYNOPSIS

    /dev/console  /dev/null  /dev/zero  /dev/random  /dev/urandom
    /dev/disk  /dev/tty  /dev/bpf  /dev/pty0-7  /dev/pts/0-7
    /dev/ttyv0-3                         (with a screen)
    /dev/mmcblk1  /dev/mmcblk1p1  /dev/nvme0n1  /dev/nvme0n1p2  /dev/sda  /dev/sda1 ...

## DESCRIPTION

/dev is the kernel's: its names are the devices the system has now,
not files on the disk. A disk a driver finds (the VisionFive 2's SD
card and NVMe drive, a USB stick) is there under its name as soon as
it is found, and so is each partition of its MBR or GPT partition
table: a name that ends in a digit takes a p before the partition's
number (nvme0n1p1, mmcblk1p2), another does not (sda1). A USB stick
pulled out goes, partitions and all; a descriptor still open on it
then fails with ENXIO, also when another stick has taken its name.
The screen's terminals are there while a screen is attached.

Disks and partitions are character devices of major 12, raw, in
512-byte sectors (a partial sector is read, changed and written back),
mode 600 and root's only; their minor numbers are the kernel's own and
change from boot to boot. /proc/partitions lists them with their sizes.

Nothing can be made, removed or renamed in /dev (EACCES or EPERM): no
mknod(2) or rm(1) there. A node's mode, owner and modification time
may be changed (chmod(1), chown(1), touch(1), by root or the node's
owner): login gives a terminal to its user, screen(1) its pty. The
kernel keeps them in memory until the reboot, and a disk's are
dropped when the disk goes (one that takes its name later starts
from mode 600 again). The directory on the
disk is only where /dev stands; what is under it on the disk is not
seen. A jail's /dev is a directory of its own with the nodes
mkjail(8) makes.

## EXAMPLES

    ls /dev                    # what the machine has
    cat /proc/partitions       # the disks and partitions, in KiB
    dd if=/dev/nvme0n1 bs=4096 count=1 | od -c | head

## STANDARDS

Not in POSIX, which names only /dev/null, /dev/tty and /dev/console.
As FreeBSD's devfs(5) in spirit: the kernel decides the names.

## SEE ALSO

disk(4), null(4), pty(4), tty(4), vt(4), bootfat(8), mkjail(8)
