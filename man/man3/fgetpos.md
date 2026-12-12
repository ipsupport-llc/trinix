# FGETPOS(3)

## NAME

fgetpos, fsetpos - save and restore a stream's file position

## SYNOPSIS

    #include <stdio.h>

    int fgetpos(FILE *stream, fpos_t *pos);
    int fsetpos(FILE *stream, const fpos_t *pos);

## DESCRIPTION

**fgetpos** stores the current file position of *stream* in *pos*,
taking input or output buffering into account.

**fsetpos** restores a position saved by **fgetpos** on the same
stream. It writes pending output before seeking. A successful call
clears the end-of-file indicator and discards any character pushed
back by **ungetc**.

## EXIT STATUS

Both functions return zero on success. On error they return a nonzero
value and set **errno**. A pipe, for example, fails with **ESPIPE**.

## STANDARDS

C and POSIX. trinix streams carry no multibyte conversion state.

## SEE ALSO

lseek(2), intro(3)
