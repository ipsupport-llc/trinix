# CLOSEFROM(3)

## NAME

closefrom - close a range of file descriptors

## SYNOPSIS

    #include <unistd.h>

    int closefrom(int first);

## DESCRIPTION

**closefrom** closes every open descriptor numbered *first* or higher.
Unused descriptor numbers are skipped. Open descriptors above a
lowered descriptor limit are closed too.

## EXIT STATUS

0 on success. A negative *first* returns -1 and sets errno to EBADF.

## STANDARDS

A BSD extension. Trinix returns a status, following NetBSD.

## SEE ALSO

close(2), fcntl(2)
