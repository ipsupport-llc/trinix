# CRON(8)

## NAME

cron - run commands at scheduled times

## SYNOPSIS

    cron [-n] [-f FILE]

## DESCRIPTION

**cron** reads a table of jobs, /etc/crontab, and runs each job's
command at the minutes its time fields match. It wakes at the start of
every minute, compares the time with each line, and runs the command
of every line that matches with `/bin/sh -c`, as its own user (root,
when run as the service), in a new session. A job whose command is
still running from an earlier match is not started again; cron says so
instead.

A line of the table has five time fields (minute, hour, day of the
month, month, day of the week) and then the command; crontab(5)
describes them. A line that begins with `#` is a comment. If any line
cannot be read, cron keeps no jobs at all from the file and reports
the line.

Without -n, cron puts itself in the background, writes its pid to
/var/run/crond.pid, and reports what it does (each job started, each
job's end and status, errors) to the system log with the facility
cron. With -n it stays in the foreground and prints the reports
instead.

The service cron (/etc/rc.d/cron) runs `cron -n`: its pid is then in
/var/run/cron.pid and its reports in /var/log/cron.log. Enable it with
`service cron enable` and start it with `service cron start`.

Signals:

- **SIGHUP**: read the table again. If the new one cannot be read, no
  jobs are kept until it can.
- **SIGTERM**: exit, leaving the running jobs alone.

Times are the system's clock in UTC: trinix has no time zones.

## OPTIONS

- **-n**: stay in the foreground and print to standard output and
  error instead of the system log.
- **-f** *FILE*: read FILE instead of /etc/crontab.

## EXIT STATUS

0 after SIGTERM; 1 when it cannot go into the background, or for a
wrong command line.

## FILES

- `/etc/crontab`: the table (crontab(5)).
- `/var/run/crond.pid`: the pid, without -n.
- `/var/run/cron.pid`, `/var/log/cron.log`: the pid and the reports,
  when run as the service.

## EXAMPLES

    service cron enable
    service cron start
    echo '30 2 * * * /root/backup.sh' >> /etc/crontab
    kill -HUP $(cat /var/run/cron.pid)

## BUGS

A job that ends while cron is busy starting the jobs of a minute can
make cron skip the jobs of the next minute.

## STANDARDS

Not in POSIX, which has a crontab command but no cron daemon. This
is sbase's cron (suckless.org, MIT license), with one fix: upstream
compares the month field (1-12) with a month counted from 0, so its
jobs run a month late and 12 never matches. One system table, no
per-user tables and no crontab command, no names for months and days, no `@reboot`-style lines, no mail of a job's output (send it to
a file in the command). The sample /etc/crontab has a commented line
that rotates the system log at midnight (syslogd(8)).

## SEE ALSO

crontab(5), service(8), syslogd(8), sh(1), date(1)
