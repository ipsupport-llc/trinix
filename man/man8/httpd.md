# HTTPD(8)

## NAME

httpd - a small HTTP file server and FastCGI client

## SYNOPSIS

    httpd [-f FILE] [-p PORT] [-d DIR] [-u USER] [-F PREFIX=ADDR]... [-t SECS] [-b SIZE]

## DESCRIPTION

**httpd** serves the files under a directory over HTTP/1.0. It
listens on PORT (80 by default) on every IPv4 address and starts one
child process per connection; each answer ends the connection.

- **GET** and **HEAD** are answered; any other method gets 501.
  On a FastCGI route (below) **POST**, **PUT** and **DELETE** reach
  the application; a body comes by `Content-Length`, gets 411 without
  one and 413 above `max_body` (64 MiB by default; httpd.conf(5), -b).
  The body goes on to the application as it arrives, a record at a
  time: an upload never sits whole in httpd's memory.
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

## FASTCGI

Each **-F** *PREFIX=ADDR* routes a path to a FastCGI 1.0 responder:
a request whose path is PREFIX or starts with PREFIX/ goes to the
application at ADDR, and the longest matching prefix wins. ADDR is
`unix:/path` (an AF_UNIX socket) or `host:port` (TCP). One connection
to the application per request; keep-connection is off.

httpd plays the client: BEGIN_REQUEST for the Responder role, the
CGI/1.1 parameters in PARAMS records, the request body (if any) in
STDIN, then it reads STDOUT and STDERR until END_REQUEST. The
parameters are `REQUEST_METHOD`, `SCRIPT_NAME` (the prefix),
`PATH_INFO` (the path minus the prefix), `QUERY_STRING`,
`CONTENT_TYPE`, `CONTENT_LENGTH`, `REMOTE_ADDR`, `REMOTE_PORT`,
`SERVER_NAME`, `SERVER_PORT`, `SERVER_PROTOCOL`, `SERVER_SOFTWARE`,
`GATEWAY_INTERFACE`, `REQUEST_URI`, and every request header as
`HTTP_NAME` (`X_Foo` for `X-Foo`).

The application's STDOUT is a CGI answer: header lines, a blank line,
the body. `Status:` names the reply code (200 by default; a
`Location:` alone means 302), every other header goes through, the
body is the reply's. Lines the application writes to STDERR go to
syslog. An application that is not listening or dies in the middle
gets a 502; no answer within -t seconds (30 by default) gets a 504;
both are logged like any request.

What an application sends is written back as it is: the application
owns its reply. On trivm that means applications keep to byte text
(UTF-8): a tryte outside 0 to 255 cannot cross a socket, so unlike a
served file an application's answer is never marked `x-tbytes`.

With -u (or `user`), httpd binds its port first (only root may bind a
port below 1024), then takes USER's group and user id, and checks that
it cannot become root again before it serves anything. trinix keeps no
supplementary groups yet: an application's socket that httpd must
reach is the httpd group's (sysweb's account has it as its own group).

httpd stays in the foreground. Each request is logged through syslog
with the facility daemon: `PEER METHOD PATH CODE` (the path without
its query) at level info, or err for a 5xx answer; the start is logged
at notice. syslogd(8) keeps info records only when its level is
lowered to info.

Settings come from /etc/httpd.conf when it is there (httpd.conf(5):
the port, the directory, the user, FastCGI routes, timeout, max_body,
the index page, listings, /health), or the file -f names; the flags
win over it. The httpd service (/etc/rc.d/httpd) runs `httpd` with
`httpd_flags` (empty by default) and, when sysweb_enable is YES, a
route of /sys to sysweb(8). The shipped /etc/httpd.conf says port 80,
/var/www and the user httpd (uid and gid 80, home /var/www, shell
/sbin/nologin), the account that exists for this.

## OPTIONS

- **-f** *FILE*: the settings file (/etc/httpd.conf, read when it is
  there; a FILE named here must be).
- **-p** *PORT*: the TCP port (80).
- **-d** *DIR*: the directory to serve. Without it: /var/www if it can
  be read, else the current directory.
- **-u** *USER*: run as USER once the port is bound.
- **-F** *PREFIX=ADDR*: route a path prefix to a FastCGI responder
  (repeatable; see above).
- **-t** *SECS*: the seconds a FastCGI exchange may take (30).
- **-b** *SIZE*: the largest request body, with K, M or G (64M); 0 for
  no limit.

## EXIT STATUS

httpd runs until it is killed. It exits 1 when USER does not exist,
DIR cannot be entered, the port cannot be bound, or the change of user
fails; 2 for a wrong command line or a wrong line in the settings file
(it says which).

## FILES

- `/etc/httpd.conf`: the settings (httpd.conf(5)).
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

Route /sys to the sysweb(8) responder and everything under /app to a
Tryton application on a TCP socket:

    httpd -p 80 -d /var/www -F /sys=unix:/var/run/sysweb.sock -F /app=127.0.0.1:9000

## STANDARDS

Not in POSIX. HTTP/1.0 only: no keep-alive, no ranges, no
conditional requests, no TLS (put it behind something that
speaks HTTPS if it must). The `x-tbytes` encoding and /health are
trinix's own.

## SEE ALSO

wget(1), service(8), syslogd(8), nologin(8), rc(8), sysweb(8),
tbytes(3), rc.conf(5), httpd.conf(5)
