# MEMMEM(3)

## NAME

memmem - find a byte string in memory

## SYNOPSIS

    #include <string.h>

    void *memmem(const void *h, size_t hn, const void *n, size_t nn);

## DESCRIPTION

**memmem** finds the first occurrence of the *nn* units at *n* in the
*hn* units at *h*, NUL characters being memory like any other, and
returns a pointer to it. An empty needle matches at *h*. It returns
NULL when there is no occurrence.

## STANDARDS

POSIX.1-2024. On trivm a unit is a tryte.

## SEE ALSO

intro(3)
