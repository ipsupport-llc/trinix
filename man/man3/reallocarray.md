# REALLOCARRAY(3)

## NAME

reallocarray - reallocate an array, checking for overflow

## SYNOPSIS

    #include <stdlib.h>

    void *reallocarray(void *ptr, size_t nmemb, size_t size);

## DESCRIPTION

**reallocarray** changes the size of the memory pointed to by *ptr* to
*nmemb* * *size* bytes, as realloc does, except that it checks whether
the multiplication overflows. With *ptr* NULL it allocates, as malloc
does.

## EXIT STATUS

The new memory, or NULL without changing the old memory. NULL means
either allocation failure or overflow of the size; errno is ENOMEM.

## STANDARDS

POSIX.1-2024. The function came from OpenBSD.

## SEE ALSO

intro(3)
