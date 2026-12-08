# SU(1)

## NAME

su - run a shell as another user

## SYNOPSIS

    su [- | -l] [USER] [-c COMMAND]

## DESCRIPTION

**su** runs USER's shell (root's when USER is left out) with USER's
user and group ids. A caller who is not root is asked for USER's
password, when USER has one; the typing is not echoed on a terminal.

On success su sets HOME, USER and LOGNAME for USER and runs the shell
of USER's /etc/passwd line (/bin/sh when it is empty). The rest of the
environment stays as it was, PATH included.

With `-` or `-l` the shell is a login shell: su changes to USER's home
directory (to / when it cannot), and the shell, called `-sh`, reads
/etc/profile and ~/.profile. With **-c** the shell runs COMMAND and
ends instead of reading commands from the terminal.

Each change of user is written to the system log (the auth facility):
a success as a notice, a wrong password as a warning. After a wrong
password su waits half a second before it says so.

su is set-user-ID root.

## OPTIONS

- **-**, **-l**: a login shell, in USER's home directory.
- **-c** *COMMAND*: run COMMAND with the shell's -c.

## EXIT STATUS

The exit status of the shell; 1 when USER is unknown, the password was
wrong, or the ids could not be changed or the shell not run.

## FILES

- `/etc/passwd`, `/etc/shadow`: the accounts and their password
  hashes.
- `/var/log/messages`: where syslogd(8) keeps the log.

## EXAMPLES

    su                       # become root
    su - alice               # log in as alice
    su -c 'service httpd restart'

## STANDARDS

POSIX does not specify su. This one is the classic su: any user who
knows the target password may use it regardless of group, and it has
none of the BSD and Linux options beyond - and -c: no -m, -s or -p.
SHELL, TERM and PATH are not reset.

## SEE ALSO

sh(1), login(8), passwd(1), id(1), syslogd(8), setuid(2), passwd(5),
shadow(5)
