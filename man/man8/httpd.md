# HTTPD(8)

## NAME

httpd - a small HTTP file server

## SYNOPSIS

    httpd [-p PORT] [-d DIR] [-u USER]

## DESCRIPTION

**httpd** serves the files under a directory over HTTP/1.0. It
listens on PORT (80 by default) on every IPv4 address and starts one
child process per connection; each answer ends the connection.

- **GET** and **HEAD** are answered; any other method gets 501.
- A path names a file under DIR. A directory is answered with its
  `index.html` if it has one, else with a list of its entries (names
  that begin with `.` are left out).
- A path with `..` anywhere in it gets 403. A path that, once its
  symbolic links are followed, leads outside DIR gets 404, as does a
  missing file: a link to /etc serves nothing.
- A query (`?` and what follows) is ignored.
- `GET /health` answers 200 with the system's state as JSON: the
  machine, uptime, load averages, processes, and the total and free
  memory in `mem_unit` (trytes on trivm, bytes on byte machines). A
  monitor outside the machine can poll it.

The type of a file comes from its suffix: `.html` and `.htm` are
text/html; `.txt`, `.c`, `.h` and `.md` are text/plain; anything else
is application/octet-stream.

On trivm a file may hold trytes outside 0 to 255, a program for
instance. Such a file is sent in its byte view (tbytes(3)) and marked
`Content-Encoding: x-tbytes`; wget(1) decodes it back. A file of plain
bytes is sent as it is.

With -u, httpd binds its port first (only root may bind a port below
1024), then takes USER's group, supplementary groups and user id, and
checks that it cannot become root again before it serves anything.

httpd stays in the foreground. Each request is logged through syslog
with the facility daemon: `PEER METHOD PATH CODE` (the path without
its query) at level info, or err for a 5xx answer; the start is logged
at notice. syslogd(8) keeps info records only when its level is
lowered to info.

The httpd service (/etc/rc.d/httpd) runs it as
`httpd -p 80 -d /var/www -u httpd`, the flags of `httpd_flags` in
/etc/defaults/rc.conf. The account httpd (uid and gid 80, home
/var/www, shell /sbin/nologin) exists for this.

## OPTIONS

- **-p** *PORT*: the TCP port (80).
- **-d** *DIR*: the directory to serve. Without it: /var/www if it can
  be read, else the current directory.
- **-u** *USER*: run as USER once the port is bound.

## EXIT STATUS

httpd runs until it is killed. It exits 1 when USER does not exist,
DIR cannot be entered, the port cannot be bound, or the change of user
fails; 2 for a wrong command line.

## FILES

- `/var/www`: the default directory.
- `/etc/rc.d/httpd`: the service.
- `/var/log/httpd.log`: what it prints, when run as the service.

## EXAMPLES

Serve /var/www at boot, and see it from the host (with the port
forwarded, `-N 8080:80`) at http://127.0.0.1:8080/:

    service httpd enable
    service httpd start

Serve the current directory on port 8000 as an ordinary user:

    httpd -p 8000 -d .

## STANDARDS

Not in POSIX. HTTP/1.0 only: no keep-alive, no ranges, no
conditional requests, no CGI, no TLS (put it behind something that
speaks HTTPS if it must). The `x-tbytes` encoding and /health are
trinix's own.

## SEE ALSO

wget(1), service(8), syslogd(8), nologin(8), rc(8), tbytes(3),
rc.conf(5)
