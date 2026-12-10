# FSCK(8)

## NAME

fsck - check and repair the file system

## SYNOPSIS

    fsck [-n | -y | -p] [-f] [DEVICE]

## DESCRIPTION

**fsck** checks the TFS file system on DEVICE (/dev/disk by default)
and, with -y or -p, repairs what it finds. The superblock says whether
the file system was cleanly unmounted; a clean one is not checked
unless -f is given.

The check runs in five phases, each printed as it starts, with one
line for each problem found (`[fixed]` after it when it was repaired):

1. **Inodes and blocks**: every inode has a known type (one that has
   not is cleared), every block
   pointer lies inside the data area (one that does not is dropped),
   and no block belongs to two inodes. When two claim one block, the
   first keeps it and every later one gets a copy of its own.
2. **The directory tree**, walked from the root: every entry names an
   inode in use (an entry that does not is removed), `.` and `..` are
   right, and no directory is reached twice. A missing `..` is
   recreated when there is one known parent.
3. **The block bitmap** matches the blocks the inodes own: blocks in
   use but marked free, and blocks marked used that nothing owns.
4. **Unreferenced inodes**: an inode in use that no directory names is
   moved to /lost+found as `#INUM` (with a numeric suffix if needed).
   An orphan directory goes there with its subtree when each
   descendant has one parent. /lost+found is created as needed.
   Cycles and multiple directory parents need manual repair.
5. **Link counts**: a file's count is the number of entries naming
   it; a directory's is 1 for its entry in its parent plus one for
   each subdirectory (2 plus its subdirectories for the root).

At the end it prints the inodes and data blocks in use and the number
of problems and repairs. When every problem was repaired, it marks the
file system clean.

Repairing /dev/disk needs the root mounted read-only: in single-user
mode after a failed boot check it is, and otherwise
`mount -o remount,ro /` makes it so (which needs every file closed for
writing).
At boot, init(8) runs `fsck -p` itself when the disk was not cleanly
unmounted: after a repair it reboots, and when the repair fails it
stays in single-user mode for you to run `fsck -y`.

The same program checks trivm's ternary TFS (blocks of 2187 trytes) on
trivm and the binary TFS (blocks of 4096 bytes) on riscv64.

## OPTIONS

- **-n**: only report; change nothing (the default).
- **-y**: repair what can be repaired.
- **-p**: the same as -y (the name init uses at boot).
- **-f**: check even when the file system is marked clean.

## EXIT STATUS

- 0: clean, or marked clean and not checked.
- 1: errors were found and all of them repaired.
- 4: errors are left (with -n: any error at all).
- 8: a wrong command line, a device that cannot be opened, read or
  written, or a repair asked for while / is writable.

## FILES

- `/dev/disk`: the disk.
- `/lost+found`: where unreferenced files and directories go.

## EXAMPLES

    fsck -f                     # check the running disk, change nothing
    mount -o remount,ro /
    fsck -f -y
    reboot

## STANDARDS

Not in POSIX. trinix's fsck knows only TFS and has no file system
table to walk: it checks one device. It does not ask before each
repair; -y repairs everything at once. The tool that builds disk
images on the host shares its checking code. The disk layout is in
/usr/share/doc/reference/OS.md, "Disk layout (TFS)".

## SEE ALSO

mount(8), init(8), shutdown(8), df(1), disk(4)
