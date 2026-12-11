# FDISK(8)

## NAME

fdisk - show or change a disk's partition table, GPT or MBR

## SYNOPSIS

    fdisk DISK
    fdisk [-f] DISK init [gpt|mbr]
    fdisk DISK add [SIZE] [tfs|fat|HEX]
    fdisk DISK del N

## DESCRIPTION

DISK is a whole disk in /dev: `/dev/nvme0n1`, `/dev/sda`,
`/dev/mmcblk1`. Without a command **fdisk** prints its table: each
partition's number, first sector, sectors, size and type.

`init` writes an empty table: a GPT (the default) or an MBR. It refuses
while the disk has partitions, unless `-f`.

`add` makes a partition in the largest free stretch of the disk, on a
1 MiB boundary: SIZE like `512M` or `20G` (all of that stretch when
left out), of type `tfs` (the default) or `fat`; on an MBR disk the
type may also be a hex byte. It takes the lowest free number: on GPT
1 to 128, on MBR 1 to 4 (primary partitions only).

`del N` removes partition N; the data stays on the disk until written
over.

A GPT has its 128 entries after its header, at sector 1, and a copy of
both at the disk's end, each with its CRC32, behind a protective MBR.
The type GUIDs are trinix's own for tfs,
`7472696E-6978-4654-9346-545249584654`, and the basic data GUID for
fat, which U-Boot and other systems read. Each partition gets a random
unique GUID and a name (`trinix` or `boot`).

After a change the kernel reads the table again, and the partitions'
devices (`/dev/nvme0n1p3`) are there at once (devfs(4)). While a
partition of the disk is mounted the kernel keeps the old table: the
change then counts from the next boot.

## EXIT STATUS

0 on success, 1 on failure (with a message), 2 for a wrong command line.

## EXAMPLES

    fdisk /dev/nvme0n1                 # the table
    fdisk -f /dev/nvme0n1 init         # a new GPT
    fdisk /dev/nvme0n1 add 256M fat    # p1: U-Boot's Image
    fdisk /dev/nvme0n1 add 32G         # p2: a root
    fdisk /dev/nvme0n1 add             # p3: the rest
    newfs /dev/nvme0n1p3

## STANDARDS

Not in POSIX. The commands are trinix's own; the tables are the UEFI
GPT and the PC MBR.

## SEE ALSO

newfs(8), mount(8), fstab(5), devfs(4), bootfat(8)
