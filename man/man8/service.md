# SERVICE(8)

## NAME

service - start, stop and enable the services in /etc/rc.d

## SYNOPSIS

    service NAME COMMAND
    service -l
    service -e
    service -A start | stop

## DESCRIPTION

A service is a long-running program with a script in /etc/rc.d that
starts and stops it; /etc/rc.conf says which services start at boot.
rc(8) describes the scripts. **service** runs a script for you:
`service NAME COMMAND` runs `sh /etc/rc.d/NAME COMMAND` and exits with
its status. `enable` and `disable` are handled by service itself.

Enabling a service does not start it, and starting it does not enable
it.

## COMMANDS

These are the commands of the scripts built on /etc/rc.subr; service
passes any word other than enable and disable on to the script.

- **start**: start the service if `NAME_enable` is YES (or yes, true,
  on, 1); otherwise do nothing.
- **onestart**, **forcestart**: start it whether it is enabled or not.
- **stop**, **onestop**: stop it: SIGTERM, then SIGKILL if it still
  runs after 5 seconds. Fails when it is not running.
- **faststop**: the same, quietly, and not a failure when it is not
  running.
- **restart**: stop it if it runs, then start it, enabled or not.
- **status**: say whether it runs, and its pid. Exits 1 when it does
  not.
- **enabled**: exit 0 if it is enabled, 1 if not; prints nothing.
- **rcvar**: print `NAME_enable="VALUE"`.
- **enable**, **disable**: set `NAME_enable` to YES or NO in
  /etc/rc.conf, with sysrc(8). Nothing is started or stopped.

## OPTIONS

- **-l**: list the services: the files in /etc/rc.d, sorted.
- **-e**: list the enabled ones, as paths (`/etc/rc.d/httpd`).
- **-A** *start*: start every enabled service in name order, syslogd
  first when it is there, so the others can log from their start, and
  ntpdate next, so they see the real time.
- **-A** *stop*: stop every running service in reverse name order,
  quietly, then ntpdate and syslogd last.

init(8) runs `service -A start` at boot and `service -A stop` at
shutdown.

## EXIT STATUS

The script's status for a command; 0 for -l, -e and -A; 1 when
/etc/rc.d/NAME does not exist; 2 for a wrong command line.

## FILES

- `/etc/rc.d/NAME`: the scripts.
- `/etc/rc.conf`: your settings; `/etc/defaults/rc.conf`: the
  defaults (rc.conf(5)).
- `/var/run/NAME.pid`, `/var/log/NAME.log`: a running service's pid
  and its output.

## EXAMPLES

    service -l
    service dropbear enable
    service dropbear start
    service dropbear status
    service httpd onestart      # this once, without enabling it

## STANDARDS

Not in POSIX. It follows the BSD service(8) and rc.subr: the scripts
take the same commands, and -l and -e list as there. -A is trinix's
own: it is how init starts and stops them all. There is no ordering
between services other than syslogd first, ntpdate next (so what the
others record, dhcpd(8)'s leases among it, has the real time) and the
rest by name: no dependencies between them.

## SEE ALSO

rc(8), sysrc(8), init(8), syslogd(8), cron(8), httpd(8), dropbear(8),
rc.conf(5)
