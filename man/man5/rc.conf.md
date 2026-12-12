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
| httpd | | a small web server (httpd(8)); its settings are /etc/httpd.conf (httpd.conf(5)) |
| sysweb | | the machine's state page (sysweb(8)); httpd routes /sys to it |
| dropbear | `-r /etc/dropbear/ed25519_key` | the ssh server (dropbear(8)) |
| syslogd | | the system log in /var/log/messages (syslogd(8)) |
| cron | | the jobs of /etc/crontab (cron(8), crontab(5)) |
| ntpdate | | a one-shot clock check and step (ntpdate(8)) |

`ntpdate_enable` defaults to AUTO, which starts it when
`kernel.wallclock` is 0. The other services default to NO.

`rtc_offset` says how far the machine's clock is ahead of UTC when it
keeps local time (a Proxmox VM with localtime on, a PC that also boots
Windows), as ±HHMM or ±HH:MM: `rtc_offset="-0700"` for Mountain
Standard Time. The clock service (`clock_enable`, AUTO: when
rtc_offset is set) gives it to the kernel (`kernel.rtc_offset`, in
seconds), which then reads the clock as UTC. Empty, the clock keeps
UTC. On x86-64 the kernel writes the clock back whenever the time is
set (date(1), ntpdate(8)) and at shutdown, so a corrected time lasts
past a reboot.
`ntpdate_servers` defaults to `pool.ntp.org` and may hold up to three
space-separated IPv4 names or addresses. Configure IPv4 in /etc/rc.net
so it is ready before the service runs.

`vtfont_enable` (AUTO: when there is a screen) loads `vtfont_font`
(unscii-16) on the screen's terminals with vtfont(8).
`kbdmap_enable` (AUTO: when there is a screen or a USB keyboard) loads
`kbdmap_layouts` (`us`; `us ru` for Russian as well) for the USB keyboards with kbdmap(8), with
`kbdmap_switch` (`alt+shift`; `ctrl+shift`, `capslock` or `none`) to
switch between the two.

### Network interfaces

For each Ethernet interface, /etc/rc.net reads `ifconfig_INTERFACE`.
Use `DHCP` to select dhclient(8) even with a firmware address. Otherwise
a matching firmware `ip=` setting is used when present. Without one,
a static line gives ifconfig(8) its arguments, with an optional
leading `inet`. Set `defaultrouter` for a static default route and
put static DNS servers in /etc/resolv.conf. An unset policy defaults
to DHCP. `NO` skips the interface.

### Routing and the packet filter

After the interfaces, /etc/rc.net adds the default route
(`defaultrouter`, when an interface has a static address), then the
static routes: `static_routes` names them and `route_NAME` holds each
one's route(8) arguments, as on FreeBSD:

    static_routes="lan2 printer"
    route_lan2="-net 10.2.0.0/24 10.1.0.1"
    route_printer="-host 10.9.0.7 10.0.2.5"

`gateway_enable="YES"` sets `net.inet4.ip.forwarding` to 1, so the
machine forwards IPv4 between its interfaces (off by default).

`pf_enable="YES"` starts the `pf` service after the network: it loads
`pf_rules` (/etc/pf.conf) with pfctl(8) and enables the packet filter;
`pf_flags` goes to pfctl too. pf.conf(5) describes the rules;
/usr/share/doc/examples/pf.conf is a NAT router's.

`dhcpd_enable="YES"` starts dhcpd(8) on the interfaces of `dhcpd_ifaces`
(for example `eth1`) with /etc/dhcpd.conf; `dnsfwd_enable="YES"` starts
dnsfwd(8), and dhcpd then names the router as the clients' name server.

## FILES

- /etc/rc.conf: your values.
- /etc/defaults/rc.conf: the defaults (replaced by an install).
- /etc/rc.d/NAME: the services' scripts.

## EXAMPLES

    ifconfig_eth0="DHCP"
    ifconfig_eth1="inet 10.0.0.1 netmask 255.255.255.0"
    gateway_enable="YES"
    pf_enable="YES"
    dropbear_enable="YES"
    syslogd_enable="YES"
    syslogd_flags="-s 0"

## STANDARDS

Not in POSIX; the scheme of FreeBSD's rc.conf, with far fewer
variables. The host's name is in /etc/hostname.

## SEE ALSO

rc(8), dhclient(8), service(8), sysrc(8), init(8)
