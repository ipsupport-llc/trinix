# STRSEP(3)

## NAME

strsep - separate a string at a delimiter

## SYNOPSIS

    #include <string.h>

    char *strsep(char **stringp, const char *delim);

## DESCRIPTION

**strsep** looks in the string at `*stringp` for the first character
that is in *delim*. It replaces that character with NUL and advances
`*stringp` after it. If no delimiter is there, `*stringp` becomes
NULL.

## EXIT STATUS

The first field, or NULL when `*stringp` was NULL. Empty fields are
returned as empty strings.

## STANDARDS

Not in POSIX; the BSDs and glibc have it.

## SEE ALSO

intro(3)
