# SYSWEB(8)

## NAME

sysweb - the machine's state as a web page and JSON

## SYNOPSIS

    sysweb [ADDR]

## DESCRIPTION

**sysweb** is a FastCGI responder written in Tryton that answers with
a read-only view of the machine it runs on. It listens on a
Unix-domain socket — `unix:/var/run/sysweb.sock` by default, or ADDR
(`unix:/path` or `host:port`) — and httpd(8)'s `-F` routes /sys to
it, so the page is served at http://machine/sys.

- `GET /` answers the page: host name, trinix version, uptime and
  load, memory, disks and mounts with their use, network interfaces
  and addresses, the processes by CPU and memory, the rc services and
  whether each runs, and the last lines of the system log.
- `GET /api` answers all of the same as one JSON object.
- `GET /api/SECTION` answers one section: `system`, `disks`, `net`,
  `procs`, `services` or `log`.

The page is plain HTML with a little CSS and no JavaScript. Nothing
sysweb serves changes the system: it reads /proc, /etc/hostname,
/etc/os-release and /var/log/messages, and runs `service` for the
services' state.

## SERVICE

The sysweb service (/etc/rc.d/sysweb) runs sysweb as the unprivileged
account sysweb (uid and gid 81), `su sysweb -c "/sbin/sysweb"`:

    sysrc sysweb_enable=YES
    service sysweb start

When `sysweb_enable` is on, /etc/rc.d/httpd adds
`-F /sys=unix:/var/run/sysweb.sock` to httpd's flags itself, so an
enabled pair serves the page at /sys. `sysweb_flags` holds another
address to listen on.

## EXIT STATUS

sysweb runs until it is killed. It exits 1 when its socket cannot be
bound or an option is wrong.

## FILES

- `/var/run/sysweb.sock`: the default socket.
- `/etc/rc.d/sysweb`: the service.
- `/var/log/sysweb.log`: what it prints, when run as the service.
- `/usr/share/tryton/fcgi.py`, `web.py`: the modules it is built on.

## SEE ALSO

httpd(8), service(8), rc(8), su(1), rc.conf(5);
docs/TRYTON-WEB.md in the source tree for the framework.
