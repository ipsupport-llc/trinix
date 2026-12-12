# SYSLOGD(8)

## NAME

syslogd - the system log daemon

## SYNOPSIS

    syslogd [-l LEVEL] [-o FILE] [-s SIZE] [-n COUNT]
    syslogd -c

## DESCRIPTION

**syslogd** receives the records that programs send with the C
library's syslog(),
one datagram each, on the Unix-domain socket /var/run/log (/dev/log
is a link to it), and appends
them to /var/log/messages. Any user may send. Each record is written
as one line:

    2026-12-01T08:15:02Z <37> login[12]: root logged in (uid 0)

the time in UTC, the priority as a number (facility times 8 plus the
level) and the message, which holds the sender's tag. Control
characters in a message, newlines among them, become spaces, so a
sender cannot forge lines of its own; line endings at its end are cut.
A record without a priority counts as user.notice. The tag and the
priority are what the sender says: syslogd does not check who sent a
record.

Records less severe than LEVEL (notice by default) are dropped. The
log file is created with mode 600.

**Rotation.** Before a record would take the log over SIZE (1000000
trytes on trivm, bytes on riscv64), syslogd rotates it: the archives
`messages.1` to `messages.N` move up by one, the oldest beyond COUNT
(4) is overwritten, the log becomes `messages.1`, and a new, empty log
takes its place. The live name is never missing during a rotation. A
single record longer than SIZE is still written. A rotation that fails
is reported and tried again after a minute. At start syslogd removes
what a rotation cut short by a crash left behind.

syslogd stays in the foreground, and only one runs at a time (it
holds a lock on /var/run/syslogd.lock).

Signals:

- **SIGHUP**: reopen the log file (after another program renamed it).
  If it cannot be opened the old one stays in use.
- **SIGUSR1**: rotate now.
- **SIGTERM**, **SIGINT**: remove the socket, write what was already
  queued, and exit.

It runs as the service syslogd, started at boot by default
(`syslogd_enable="YES"` in /etc/defaults/rc.conf; `service syslogd
disable` turns it off). The service waits until the socket takes
records, and service(8) starts syslogd before the other services and
stops it after them. While syslogd is not running, records from root
go to the kernel log (dmesg(8)) and other users' records are lost.

## OPTIONS

- **-l** *LEVEL*: the least severe level kept: emerg (or panic),
  alert, crit, err (or error), warning (or warn), notice, info or
  debug.
- **-o** *FILE*: the log file (/var/log/messages). Its name may be at
  most 21 characters, to leave room for the archives' suffixes. Keep
  it in a directory only root can write.
- **-s** *SIZE*: rotate before the log grows past SIZE; 0 never
  rotates by size.
- **-n** *COUNT*: keep COUNT archives, 1 to 9. Archives above a
  lowered COUNT are left for you to remove.
- **-c**: only check: exit 0 if a syslogd takes connections on
  /var/run/log, 1 if not. It must be the only argument.

## EXIT STATUS

0 after SIGTERM; 1 when the lock, the log file or the socket cannot
be had, or the socket fails; 2 for a wrong command line or a bad level.

## FILES

- `/var/run/log`: the socket; `/dev/log` is a link to it (devfs(4)).
- `/var/log/messages`, `/var/log/messages.N`: the log and its archives.
- `/var/run/syslogd.lock`: held while it runs.
- `/var/run/syslogd.pid`: its pid, when run as the service.

## EXAMPLES

    service syslogd status
    logger -t backup 'done'
    tail /var/log/messages
    sysrc 'syslogd_flags=-l info'       # keep httpd's requests too
    service syslogd restart
    kill -USR1 $(cat /var/run/syslogd.pid)      # rotate now

## STANDARDS

Not in POSIX, which has only the syslog() interface. trinix's syslogd
takes local records only (no network), writes everything to one file
(there is no syslog.conf to sort by facility), and stamps records with
the UTC time when they arrive. /etc/crontab has an example of a daily
rotation with cron(8). /usr/share/doc/reference/OS.md, "Kernel log,
sysctl, statfs", describes it in full.

## SEE ALSO

logger(1), dmesg(8), service(8), cron(8), login(8), httpd(8)
