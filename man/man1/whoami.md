# WHOAMI(1)

## NAME

whoami - print your user name

## SYNOPSIS

    whoami

## DESCRIPTION

**whoami** prints the name of the user its effective user ID belongs
to, as /etc/passwd gives it. After su(1) that is the user switched to.

## EXIT STATUS

0 on success, 1 when the user ID has no name or the output could not
be written.

## FILES

- `/etc/passwd`: the names of the users.

## EXAMPLES

    whoami
    [ "$(whoami)" = root ] || exit 1

## STANDARDS

Not in POSIX, where `id -un` does the same; it is the BSD program.

## SEE ALSO

id(1), logname(1), su(1), passwd(5)
