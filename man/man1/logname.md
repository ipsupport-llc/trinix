# LOGNAME(1)

## NAME

logname - print the user's login name

## SYNOPSIS

    logname

## DESCRIPTION

**logname** prints the name the user logged in with.

On trinix this is the value of LOGNAME when it is set, and else the
name /etc/passwd gives the user ID logname runs as.

## EXIT STATUS

0, or 1 when there is no name.

## ENVIRONMENT

- **LOGNAME**: the name, when set.

## FILES

- `/etc/passwd`: the user names.

## EXAMPLES

    logname
    echo "hello, $(logname)"

## STANDARDS

POSIX logname. Because the name is taken from LOGNAME first, a
LOGNAME that was changed is believed.

## SEE ALSO

whoami(1), id(1), su(1), login(8), passwd(5)
