# LOGGER(1)

## NAME

logger - send a message to the system log

## SYNOPSIS

    logger [-is] [-p FACILITY.LEVEL] [-t TAG] [MESSAGE...]

## DESCRIPTION

**logger** sends MESSAGE, its words joined by spaces, to syslogd(8)
as one record. Without MESSAGE it sends each line of the standard
input as a record of its own. A record is `TAG: MESSAGE`, with the
login name as TAG unless -t gives one, at the priority user.notice
unless -p gives another. A record is cut at 511 characters.

When no syslogd listens, a record from root goes into the kernel's
log, where dmesg(8) shows it, and another user's record is dropped.

## OPTIONS

- **-i**: put logger's process ID after the tag: `TAG[PID]:`.
- **-p** *FACILITY.LEVEL*: the priority. FACILITY is one of auth,
  authpriv, cron, daemon, ftp, kern, lpr, mail, news, security,
  syslog, user, uucp and local0 to local7; LEVEL one of emerg (or
  panic), alert, crit, err (or error), warning (or warn), notice, info
  and debug.
- **-s**: write the record to the standard error as well.
- **-t** *TAG*: the tag instead of the login name.

## EXIT STATUS

0, or 1 for a wrong priority or command line.

## ENVIRONMENT

- **LOGNAME**: the default tag, when set.

## FILES

- `/var/run/log`: the socket syslogd reads (`/dev/log` is a link to it).

## EXAMPLES

    logger backup done
    logger -t backup -p daemon.err "disk full"
    make 2>&1 | logger -t make

## STANDARDS

POSIX logger takes only MESSAGE; every option is an extension. The
kern facility is kept as user.

## SEE ALSO

syslogd(8), dmesg(8), logname(1)
