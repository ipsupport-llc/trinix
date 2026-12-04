# CHROOT(8)

## NAME

chroot - run a command with another root directory

## SYNOPSIS

    chroot DIR [COMMAND [ARG...]]

## DESCRIPTION

**chroot** makes DIR the root directory of its process, changes to
the new `/`, and runs COMMAND with its ARGs there, looked up on PATH.
Without COMMAND it runs `$SHELL -i`, or `/bin/sh -i` when SHELL is not
set.

Only root may change the root (chroot(2)); for anyone else chroot
prints `chroot: chroot DIR: Operation not permitted` and exits 1. The
programs COMMAND needs must be inside DIR: trinix's programs are
linked statically, so a copy of the program is enough.

## EXIT STATUS

1 when the root cannot be changed, or for a wrong command line; 126
when COMMAND was found but could not be run, 127 when it was not
found; otherwise the status of COMMAND.

## ENVIRONMENT

- **SHELL**: the shell to run when no COMMAND is given.
- **PATH**: where COMMAND is looked for.

## EXAMPLES

    mkdir -p /tmp/j/bin; cp /bin/sh /bin/ls /tmp/j/bin
    chroot /tmp/j /bin/sh

## STANDARDS

Not in POSIX. This is sbase's chroot (suckless.org, MIT license),
built unchanged.

## SEE ALSO

chroot(2), sh(1), env(1)
