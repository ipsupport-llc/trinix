# CP(1)

## NAME

cp - copy files

## SYNOPSIS

    cp [-afipv] [-R [-H | -L | -P]] SOURCE TARGET
    cp [-afipv] [-R [-H | -L | -P]] SOURCE... DIRECTORY

## DESCRIPTION

**cp** copies SOURCE to TARGET, or each SOURCE into DIRECTORY under its
own name. The last argument must be a directory when there are more
than two. A new file gets the mode of its source; an existing TARGET
is overwritten in place and keeps its mode. A file is not copied onto
itself.

A directory is copied only with -R, with everything inside it. A
symbolic link is copied as a link when cp does not follow it.

## OPTIONS

- **-a**: archive: like -R -P -p, and FIFOs and devices are made anew
  rather than read (see STANDARDS).
- **-f**: when TARGET cannot be opened for writing, remove it and try
  again.
- **-i**: ask before overwriting an existing file; a line starting with
  `y` or `Y` says yes.
- **-p**: keep the source's modification time, owner, group and mode.
- **-R**, **-r**: copy directories and their contents.
- **-v**: print `SOURCE -> TARGET` for each file copied.
- **-H**: follow symbolic links named on the command line.
- **-L**: follow every symbolic link (the default without -R).
- **-P**: follow no symbolic link: copy links as links (the default
  with -R).

## EXIT STATUS

0, or 1 when a file could not be copied.

## EXAMPLES

    cp notes.txt notes.bak
    cp *.md /tmp/docs
    cp -R src /tmp/src-copy
    cp -iv new/* .

## STANDARDS

POSIX cp; -a, -r and -v are extensions.

On trinix only root can change a file's owner, so -p and -a run by
another user report a chown error for each file and exit with 1,
although the data, the time and the mode are copied. A file keeps one
time, its modification time. FIFOs and devices cannot be made, so -a
fails on them.

## SEE ALSO

mv(1), ln(1), rm(1), xinstall(1), tar(1)
