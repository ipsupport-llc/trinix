# DU(1)

## NAME

du - how much disk space files use

## SYNOPSIS

    du [-a | -s] [-d DEPTH] [-h] [-k] [-H | -L | -P] [-x] [FILE...]

## DESCRIPTION

**du** prints the space each FILE (by default the current directory)
takes on disk, with the space of each directory inside it: the size,
a tab and the name. A directory's size includes all it holds. A file
with several hard links is counted once.

Sizes are in blocks of 512 bytes, or of BLOCKSIZE, or of 1024 with -k
(see STANDARDS for what they measure on trinix).

## OPTIONS

- **-a**: print every file, not only the directories.
- **-s**: print only one total for each FILE.
- **-d** *DEPTH*: print directories at most DEPTH levels below FILE
  (the totals still count everything).
- **-h**: sizes as 4.0K, 1.2M and so on (powers of 1024).
- **-k**: blocks of 1024 bytes.
- **-H**: follow symbolic links named on the command line.
- **-L**: follow every symbolic link.
- **-P**: follow no symbolic link (the default).
- **-x**: stay on the file system FILE is on.

## EXIT STATUS

0, or 1 when a file could not be read.

## ENVIRONMENT

- **BLOCKSIZE**: the size of a block, when -k is not given.

## EXAMPLES

    du -s /home/*        # one total for each home
    du -h -d 1 /usr      # the directories just under /usr
    du -a . | sort -n | tail

## STANDARDS

POSIX du; -d and -h are extensions.

On trinix a file's blocks are the file system's blocks of 2187
trytes, which du takes for 512-byte blocks. So by default du prints
the number of 2187-tryte blocks, -k half that, and -h that number
times 512. The numbers compare files with each other; ls -l gives
their sizes.

## SEE ALSO

df(1), ls(1), find(1)
