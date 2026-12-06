# RC.CONF(5)

## NAME

rc.conf - network interfaces and services at boot

## SYNOPSIS

    /etc/rc.conf
    /etc/defaults/rc.conf

    NAME_enable="YES"
    NAME_flags="..."

## DESCRIPTION

The scripts in /etc/rc.d (rc(8)) read /etc/defaults/rc.conf and then
/etc/rc.conf, both as sh(1) scripts, so a later assignment wins. For
each service NAME:

- **NAME_enable**: whether the service starts at boot and with
  `service NAME start`. YES, yes, true, on or 1 (any case) mean yes;
  anything else means no, except for ntpdate's AUTO setting below.
- **NAME_flags**: arguments added after the script's own when the
  program starts.

/etc/defaults/rc.conf holds the defaults and belongs to the system: an
install replaces it. /etc/rc.conf holds your own values: an install
keeps it. Change it with sysrc(8) rather than an editor:

    sysrc httpd_enable=YES      # sets the line in /etc/rc.conf
    sysrc -x httpd_enable       # removes it: back to the default

The services of a new disk:

| service | default flags | what |
|---|---|---|
| httpd | `-p 80 -d /var/www -u httpd` | a small web server (httpd(8)) |
| dropbear | `-r /etc/dropbear/ed25519_key` | the ssh server (dropbear(8)) |
| syslogd | | the system log in /var/log/messages (syslogd(8)) |
| cron | | the jobs of /etc/crontab (cron(8), crontab(5)) |
| ntpdate | | a one-shot clock check and step (ntpdate(8)) |

`ntpdate_enable` defaults to AUTO, which starts it when
`kernel.wallclock` is 0. The other services default to NO.
`ntpdate_servers` defaults to `pool.ntp.org` and may hold up to three
space-separated IPv4 names or addresses. Configure IPv4 in /etc/rc.net
so it is ready before the service runs.

### Network interfaces

For each Ethernet interface, /etc/rc.net reads `ifconfig_INTERFACE`.
Use `DHCP` to select dhclient(8) even with a firmware address. Otherwise
a matching firmware `ip=` setting is used when present. Without one,
a static line gives ifconfig(8) its arguments, with an optional
leading `inet`. Set `defaultrouter` for a static default route and
put static DNS servers in /etc/resolv.conf. An unset policy defaults
to DHCP. `NO` skips the interface.

## FILES

- /etc/rc.conf: your values.
- /etc/defaults/rc.conf: the defaults (replaced by an install).
- /etc/rc.d/NAME: the services' scripts.

## EXAMPLES

    ifconfig_eth0="DHCP"
    dropbear_enable="YES"
    syslogd_enable="YES"
    syslogd_flags="-s 0"

## STANDARDS

Not in POSIX; the scheme of FreeBSD's rc.conf, with far fewer
variables. The host's name is in /etc/hostname.

## SEE ALSO

rc(8), dhclient(8), service(8), sysrc(8), init(8)
