# JEXEC(8)

## NAME

jexec - run a command in a jail

## SYNOPSIS

    jexec [-l] [-u user | -U user] jail [command [arg ...]]

## DESCRIPTION

**jexec** enters the jail named by *jail* (its name or jid) and runs
*command* there, or the user's shell when there is none. Descriptors
above 2 are closed first, so that nothing of the host's tree stays
open in the jail. The command runs in the jail's `/` as root, unless a
user is given.

## OPTIONS

- **-u** *user*: run as *user* of the host's /etc/passwd.
- **-U** *user*: run as *user* of the jail's /etc/passwd.
- **-l**: a clean environment (HOME, SHELL, USER, PATH, TERM) and the
  user's home directory, as a login.

## EXIT STATUS

The command's status; 1 when the jail or the user does not exist or the
jail cannot be entered; 127 when the command cannot be run; 2 for a
wrong command line.

## EXAMPLES

    jexec www                        # a shell in jail www
    jexec www service httpd start
    jexec -l -U web www              # a login as web, from the jail's accounts

## STANDARDS

FreeBSD's jexec(8), without -d.

## SEE ALSO

jail(8), jls(8), jail(2), su(1)
