# STRTONUM(3)

## NAME

strtonum - convert a decimal string to a bounded number

## SYNOPSIS

    #include <stdlib.h>

    long long strtonum(const char *s, long long minval, long long maxval,
                       const char **errstr);

## DESCRIPTION

**strtonum** converts the decimal number in *s* as strtoll does. The
whole string must be the number, and the value must be from *minval*
to *maxval*, both ends included.

When *errstr* is not NULL, it points after the call at NULL on success
or at the string "invalid" (not a number, or *minval* above *maxval*),
"too small", or "too large" on failure. On failure errno is EINVAL
or ERANGE.

## EXIT STATUS

The converted number, or 0 on failure.

## STANDARDS

An OpenBSD extension, not in POSIX.

## SEE ALSO

intro(3)
