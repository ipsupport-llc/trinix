# UNAME(1)

## NAME

uname - print the name of the system and the machine

## SYNOPSIS

    uname [-amnrsv]

## DESCRIPTION

**uname** prints facts about the system, on one line separated by
spaces, always in the order of the options below. With no option it
prints the system's name, as with -s.

On trinix the system's name is `trinix` and the machine `trivm` or
`riscv64`; the release and the version are read from /proc/version
(the release is the number after `version`, the version all from the
`#` of the build on).

## OPTIONS

- **-s**: the name of the system.
- **-n**: the name of this host on the network.
- **-r**: the release of the system.
- **-v**: the version: the kernel's build.
- **-m**: the kind of machine.
- **-a**: all of the above.

## EXIT STATUS

0 on success, 1 on an error.

## FILES

- `/proc/version`: where the release and the version are read from.

## EXAMPLES

    uname -a
    [ "$(uname -m)" = trivm ] && echo ternary

## STANDARDS

POSIX uname, with -a, -m, -n, -r, -s and -v. The machine name is the
one the C library was built for, not read from the hardware.

## SEE ALSO

hostname(1), sysctl(8), ternary(7)
