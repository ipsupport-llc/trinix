# CLOSE(2)

## NAME

close - close a descriptor

## SYNOPSIS

    #include <unistd.h>

    int close(int fd);

## DESCRIPTION

**close** frees the descriptor *fd*. The open file behind it goes away
when its last descriptor is closed, in this process or any other that
shares it through fork(2) or dup(2):

- a pipe end: when the last write end goes, readers get end of file;
  when the last read end goes, writers get EPIPE;
- a socket: the connection is closed (see socket(2));
- a pty master: the slave is hung up and its session gets SIGHUP.

Closing any descriptor of a file releases all the record locks the
process holds on that file (fcntl(2)), even when another descriptor
for it stays open.

Exit closes every descriptor; execve(2) closes those marked
close-on-exec.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EBADF**: *fd* is not an open descriptor.

## STANDARDS

POSIX.1. close does not wait for data to reach the host's disk (the
cache writes through to the disk image; fsync(2) flushes that) and is
never interrupted by a signal.

## SEE ALSO

open(2), dup(2), pipe(2), fcntl(2), socket(2), fsync(2), _exit(2)
