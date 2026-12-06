# MKFIFO(1)

## NAME

mkfifo - make named pipes

## SYNOPSIS

    mkfifo [-m MODE] NAME...

## DESCRIPTION

**mkfifo** asks the system to make each NAME a named pipe (a FIFO): a
file that one process opens to write and another to read, the data
passing between them as through a pipe(2).

Opening a named pipe for reading waits for a writer, and for writing
waits for a reader (mknod(2)): `cat p & echo hi > p` passes the line.

## OPTIONS

- **-m** *MODE*: the permissions of the pipe, in octal or symbolic as
  chmod(1) takes them (a symbolic mode starts from 0666). Without it
  the pipe gets 0666 less the umask.

## EXIT STATUS

0 when every NAME was made, 1 when one was not.

## STANDARDS

POSIX mkfifo, with -m. This is sbase's mkfifo (suckless.org, MIT
license), built unchanged.

## SEE ALSO

mknod(2), mknod(8), pipe(2), sh(1)
