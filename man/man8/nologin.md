# NOLOGIN(8)

## NAME

nologin - the shell of an account nobody logs in to

## SYNOPSIS

    nologin

## DESCRIPTION

**nologin** prints `This account is currently not available.` on
standard error and exits 1. It ignores its arguments.

It is put in the shell field of system accounts, so that neither
login(8) nor su(1) nor an ssh connection can start a shell for them.
The account httpd, which httpd(8) runs as, has /sbin/nologin as its
shell.

## EXIT STATUS

Always 1.

## FILES

- `/etc/passwd`: the accounts and their shells (passwd(5)).

## EXAMPLES

An account line for a service that must never log in:

    web:*:81:81:web:/var/www:/sbin/nologin

## STANDARDS

Not in POSIX. It does what the BSDs' nologin(8) does; the message is
fixed.

## SEE ALSO

login(8), su(1), httpd(8), adduser(8), passwd(5)
