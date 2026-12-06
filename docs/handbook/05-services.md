# Services

Long-running programs (the web server, the ssh server) are services,
started and stopped by scripts in /etc/rc.d, as in BSD. Network clock
setup on boards without a wall clock is enabled automatically.

## Using them

    service -l                   # the services there are
    service -e                   # the enabled ones
    service httpd enable         # start it at every boot (httpd_enable=YES in /etc/rc.conf)
    service httpd start          # start it now
    service httpd status
    service httpd stop
    service httpd restart
    service httpd onestart       # start it once, enabled or not
    service httpd disable

Enabling does not start a service, and starting does not enable it:
`enable` then `start` does both.

## Settings

Each service's defaults are in /etc/defaults/rc.conf. Do not edit that
file: an update replaces it. Your own settings go in /etc/rc.conf,
which an update keeps. `sysrc` reads and writes it:

    sysrc httpd_enable                   # show a setting
    sysrc httpd_flags="-p 8080 -d /var/www -u httpd"
    sysrc -x httpd_flags                 # back to the default

The settings a service takes are NAME_enable and NAME_flags (the
arguments of its program); the comments in /etc/defaults/rc.conf say
what each means.

## What there is

| service | what | notes |
|---|---|---|
| httpd | a small web server: files from /var/www, `GET /health` | binds port 80 as root, then serves as the user httpd. From the host: `./trinix.sh -N 8080:80`, then http://127.0.0.1:8080/ |
| dropbear | the ssh server | its host key is made on the first start; set passwords first (chapter 6) |
| ntpdate | set the clock from an SNTP server | runs once when the machine has no wall clock and writes to syslog |

Set `ntpdate_servers` in /etc/rc.conf to choose servers. It defaults
to `pool.ntp.org`. Run `ntpdate -q pool.ntp.org` to check the offset
without setting the clock, or remove `-q` to set it as root. Root
can also set UTC manually with `date -s "YYYY-MM-DD HH:MM:SS"`. For network setup
on the VisionFive 2, see the [Ethernet procedure](../BOARDS.md#ethernet).

## At boot and shutdown

At boot init checks the disk and mounts it read-write, runs
/etc/rc.net (the network), starts every enabled service in name order
(`service -A start`), runs /etc/rc once (it sources /etc/rc.local, the
place for your own commands at boot), then offers the login. A
service's pid is in /var/run/NAME.pid and its output in
/var/log/NAME.log. At shutdown init stops the running services in
reverse order, then runs /etc/rc.shutdown.

`./trinix.sh --single` (or `s` in the boot menu, chapter 9) boots to a
root shell without /etc/rc and without services.

## Writing one

A service is a short sh script in /etc/rc.d that sets a few variables
and calls rc.subr's functions; /etc/rc.d/httpd is an example to copy.
The scripts belong to the base and an update replaces them, so a
service of your own belongs in a package (chapter 11). How the scripts
work is in docs/OS.md "Services".

## System log

    service syslogd enable
    service syslogd start
    logger -t example 'service is ready'
    tail /var/log/messages

The service records local messages from programs such as `login`, `su`,
and `logger`. It rotates the log by size and keeps four archives by
default. To include HTTP access records, run:

    sysrc 'syslogd_flags=-l info'
    service syslogd restart

See [the system log reference](../OS.md#kernel-log-sysctl-statfs) for
severity, rotation and the output path.

## Scheduled jobs

    service cron enable
    service cron start

Edit `/etc/crontab` to add root jobs. A line has minute, hour, day of
month, month, and weekday fields followed by the command. The file
includes a commented example for log rotation by time. Reload the
table with `kill -HUP "$(cat /var/run/cron.pid)"`.
