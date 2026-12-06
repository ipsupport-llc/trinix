# CRONTAB(5)

## NAME

crontab - the jobs cron runs

## SYNOPSIS

    /etc/crontab

    MINUTE HOUR DAY-OF-MONTH MONTH DAY-OF-WEEK COMMAND

## DESCRIPTION

cron(8) reads /etc/crontab when it starts and again on SIGHUP. Each
line that is not empty and does not start with `#` is a job: five time
fields and a command, separated by spaces or tabs. Every minute, cron
runs the command of each job whose fields all match the time, with
`/bin/sh -c`, as root (the user cron runs as: there is no user field).

The fields and their ranges:

| field | values |
|---|---|
| minute | 0-59 |
| hour | 0-23 |
| day of month | 1-31 |
| month | 1-12 |
| day of week | 0-6, 0 is Sunday |

A field is one of:

- `*`: every value;
- `*/N`: every Nth value;
- `N`: that value;
- `N-M`: the values from N to M;
- `N,M,...`: those values.

Only the first five fields are read this way; the rest of the line is
the command.

A line with a bad field stops the reading of the file there, with a
message in cron's log.

## FILES

- /etc/crontab

## EXAMPLES

    # at 03:30 every day
    30 3 * * * rm -f /tmp/*.old
    # every 15 minutes on weekdays
    */15 * * * 1-5 sh /root/check.sh

## STANDARDS

This is sbase's cron (with its month field fixed: cron(8)), with one
file of system jobs: there is no
crontab command and no per-user crontabs, no names for months and
days, no ranges with steps (`1-10/2`) and no `@reboot` or `@daily`.
cron runs only when enabled: `sysrc cron_enable=YES`, then
`service cron start`.

## SEE ALSO

cron(8), sh(1), rc.conf(5), syslogd(8)
