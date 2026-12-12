# ERR(3)

## NAME

err, errx, warn, warnx, errc, warnc, verr, verrx, vwarn, vwarnx, verrc, vwarnc - print an error message, or stop with one

## SYNOPSIS

    #include <err.h>

    void err(int status, const char *fmt, ...);
    void errx(int status, const char *fmt, ...);
    void errc(int status, int code, const char *fmt, ...);
    void warn(const char *fmt, ...);
    void warnx(const char *fmt, ...);
    void warnc(int code, const char *fmt, ...);
    void verr(int status, const char *fmt, va_list ap);
    void verrx(int status, const char *fmt, va_list ap);
    void verrc(int status, int code, const char *fmt, va_list ap);
    void vwarn(const char *fmt, va_list ap);
    void vwarnx(const char *fmt, va_list ap);
    void vwarnc(int code, const char *fmt, va_list ap);

## DESCRIPTION

The **warn** functions print on the standard error: the program's
name, a colon, the message made from *fmt* and the arguments, and a
newline. **warn** and **vwarn** add a colon and strerror(errno) after
the message; **warnc** and **vwarnc** use *code* instead of errno.

The **err** functions print the same message and then exit with
*status*. The **x** forms do not add an errno string. The forms whose
names start with **v** take a va_list instead of the arguments.

The program's name is the basename of argv[0], saved by crt0 as the
BSDs' `__progname`.

## STANDARDS

Not in POSIX; the BSDs have these functions. **errc** and **warnc**
are OpenBSD's.

## SEE ALSO

intro(3)
