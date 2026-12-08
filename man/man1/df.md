# DF(1)

## NAME

df - show free space on the file systems

## SYNOPSIS

    df [-h] [-i] [PATH...]

## DESCRIPTION

**df** prints a line for each mounted file system, as /proc/mounts
lists them: the device, its size, what is used, what is free, the used
part in percent (rounded up) and where it is mounted. With PATH
arguments it prints a line for the file system of each PATH instead.

Sizes are counted in file system blocks: 2187 trytes on trivm (the
header says `2187T-blks`), 4096 bytes on riscv64 (`4096B-blks`). The
proc file system holds nothing and shows zeros.

When /proc/mounts cannot be read, df shows the root file system only.

## OPTIONS

- **-h**: sizes in trytes (`T`) or bytes (`B`) with the suffixes k and
  M, in powers of ten: `1.4MT` is 1.4 million trytes.
- **-i**: inodes instead of blocks: their number, how many are used
  and how many are free.

Each option is a word of its own: `-h -i`, not `-hi`.

## EXIT STATUS

0, also when a PATH could not be examined (df names it on standard
error); 2 for an unknown option.

## FILES

- `/proc/mounts`: the mounted file systems.

## EXAMPLES

    df
    df -h /
    df -i

## STANDARDS

POSIX's df has -k, -P and -t and counts 512-byte units by default;
this one has none of those and counts the file system's own blocks.
-h and -i are as in the BSDs and GNU, but -h scales by powers of ten.
The tryte units are trinix's.

## SEE ALSO

du(1), mount(8), statfs(2), disk(4), ternary(7)
