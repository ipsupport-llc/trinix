# DISK(4)

## NAME

disk - the raw disk

## SYNOPSIS

    /dev/disk           (major 5)

## DESCRIPTION

/dev/disk is the whole disk the system runs on, read and written past
the file system: block b of the file system starts at offset b times
the block size, 2187 trytes on trivm and 4096 bytes on riscv64. A read
or a write goes through the kernel's buffer cache, so it sees the file
system as it is; it stops at the last block.

Only root may write it (EACCES for others), and the device itself is
mode 600. kinstall(8) uses it to write a kernel into a kernel slot of
the boot area; fsck(8) checks the file system through it.

There is one kernel disk. On VisionFive 2 with an SD root, /dev/disk
maps only the selected TFS partition. Offset zero is the start of that
partition.

## FILES

- /dev/disk

## STANDARDS

Not in POSIX. The disk's layout is in /usr/share/doc/reference/OS.md
("Disk layout (TFS)"). Writing the blocks of a mounted file system
under it damages it.

## SEE ALSO

kinstall(8), fsck(8), mount(8), dd(1)
