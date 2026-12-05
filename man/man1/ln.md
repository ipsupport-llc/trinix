# LN(1)

## NAME

ln - make links

## SYNOPSIS

    ln [-f] [-L | -P | -s] TARGET [NAME]
    ln [-f] [-L | -P | -s] TARGET... DIRECTORY

## DESCRIPTION

**ln** makes NAME a link to TARGET, or puts a link to each TARGET into
DIRECTORY under TARGET's last name. Without NAME, the link is made in
the current directory under TARGET's last name.

A hard link (the default) is another name for the same file: both are
equal, and the file stays until all its names are removed. A hard link
cannot be made to a directory or across file systems.

A symbolic link (-s) is a small file holding the text TARGET, which is
looked up when the link is used. TARGET need not exist, and a
relative TARGET is relative to the link's directory, not to the
current one.

ln does not replace an existing NAME unless -f is given, and does not
link a file to itself.

## OPTIONS

- **-f**: remove an existing NAME first.
- **-s**: make symbolic links.
- **-L**: when TARGET is a symbolic link, link to the file it points
  to (the default).
- **-P**: when TARGET is a symbolic link, link to the link itself.

## EXIT STATUS

0, or 1 when a link could not be made.

## EXAMPLES

    ln notes.txt notes-copy.txt       # a second name
    ln -s /usr/share/man/man1 m1      # a symbolic link
    ln -sf new.conf current.conf      # replace a link
    ln -s /usr/share/man/man1/*.md /tmp/pages   # several, into a directory

## STANDARDS

POSIX ln.

On trinix the kernel's link(2) always follows a symbolic TARGET, so
-P acts as -L. A hard link into DIRECTORY (the second form without
-s) fails with ENOSYS, since the C library cannot make a hard link
relative to a directory it has open; give the whole NAME
instead (`ln notes.txt dir/notes.txt`). Symbolic links into a
directory work.

## SEE ALSO

link(1), cp(1), mv(1), readlink(1), rm(1), link(2), symlink(2)
