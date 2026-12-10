# GETCONF(1)

## NAME

getconf - print a system limit or setting

## SYNOPSIS

    getconf [-v SPEC] NAME
    getconf [-v SPEC] NAME PATH

## DESCRIPTION

**getconf** prints the value of the configuration variable NAME, a
number or a string, followed by a newline.

With NAME alone it looks NAME up, in this order, among:

- the values of sysconf (trinix's libc answers these): `ARG_MAX`
  (19683), `CLK_TCK` (100), `OPEN_MAX` (the soft limit of open files,
  ulimit -n), `PAGESIZE` and `PAGE_SIZE` (2187 trytes on trivm, 4096
  bytes on riscv64), `LOGIN_NAME_MAX` (32), `HOST_NAME_MAX` (63),
  `_NPROCESSORS_CONF` and `_NPROCESSORS_ONLN` (the harts);
- the string of confstr: `PATH`, the directories with the standard
  utilities (`/bin:/sbin:/usr/bin`);
- the constants of <limits.h>: `CHAR_BIT`, `CHAR_MAX`, `CHAR_MIN`,
  `SCHAR_MAX`, `SCHAR_MIN`, `UCHAR_MAX`, `SHRT_MAX`, `SHRT_MIN`,
  `USHRT_MAX`, `INT_MAX`, `INT_MIN`, `UINT_MAX`, `LONG_MAX`,
  `LONG_MIN`, `SSIZE_MAX`, `LINE_MAX`, `NZERO`, `TTY_NAME_MAX`,
  `IOV_MAX`, and the POSIX minimums `_POSIX_ARG_MAX`,
  `_POSIX_HOST_NAME_MAX`, `_POSIX_LOGIN_NAME_MAX`, `_POSIX_NAME_MAX`,
  `_POSIX_OPEN_MAX`, `_POSIX_PATH_MAX`, `_POSIX2_LINE_MAX` and
  `_XOPEN_PATH_MAX`.

With a PATH it asks pathconf about that file: `NAME_MAX` (255, the
longest file name on TFS) and `PATH_MAX` (1024).

A value the system does not have prints `undefined`. The limits of
<limits.h> are the machine's: on trivm a char is a tryte and an int a
27-trit word, so `CHAR_BIT`, `INT_MAX` and the rest differ from
riscv64's (ternary(7)).

## OPTIONS

- **-v** *SPEC*: a programming environment; accepted and ignored.

## EXIT STATUS

0; 1 for a NAME getconf does not know, or a wrong command line.

## EXAMPLES

    getconf ARG_MAX
    getconf NAME_MAX /
    getconf _NPROCESSORS_ONLN
    PATH=$(getconf PATH)

## STANDARDS

POSIX getconf, from sbase, with only the names above: trinix's own
list (ports/sbase/getconf.h) of what its libc answers, where upstream
generates one from every name a libc might have. `ULONG_MAX` is left
out (it does not fit getconf's `long` on riscv64), and so are the
POSIX2_ version names and the other pathconf variables. -v does not
select an environment.

## SEE ALSO

sh(1), nproc(1), uname(1), ternary(7)
