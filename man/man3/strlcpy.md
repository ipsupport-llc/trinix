# STRLCPY(3)

## NAME

strlcpy, strlcat - copy and concatenate strings with a size

## SYNOPSIS

    #include <string.h>

    size_t strlcpy(char *dst, const char *src, size_t size);
    size_t strlcat(char *dst, const char *src, size_t size);

## DESCRIPTION

**strlcpy** copies at most *size* - 1 characters from *src* to *dst*
and writes a NUL after them when *size* is not 0. It returns the
length of *src*.

**strlcat** appends at most *size* - strlen(*dst*) - 1 characters of
*src* to *dst*, which must hold a string already and have *size* as
its size, and writes a NUL. It returns strlen(*src*) plus the length
of *dst* (or *size* when *dst* has no NUL in its first *size*
characters).

A result of *size* or more means the output was truncated. When the
strings overlap the result is undefined.

## STANDARDS

POSIX.1-2024. The functions came from OpenBSD.

## SEE ALSO

intro(3)
