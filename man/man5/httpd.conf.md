# HTTPD.CONF(5)

## NAME

httpd.conf - the settings of httpd, the web server

## SYNOPSIS

    /etc/httpd.conf
    /usr/etc/httpd.conf
    /usr/share/doc/examples/httpd.conf

## DESCRIPTION

httpd(8) takes its settings from one file when it starts:

1. the file `-f FILE` names, which must be there;
2. else /etc/httpd.conf, the system's own, when it is there;
3. else /usr/etc/httpd.conf, the defaults that come with the base
   system (sysupdate(8) keeps them current; do not edit them).

Flags on the command line win over the file: `httpd -p 8081` serves on
8081 whatever the file says. The service (/etc/rc.d/httpd) adds
`httpd_flags` from rc.conf(5), empty by default. Settings are read
once: `service httpd restart` after a change.

### The format

One setting a line: a key, one or more blanks or tabs, its value.
`#` starts a comment, on a line of its own or after a value; blank
lines do not count. Keys are lower case. A line httpd cannot use stops
it before it serves anything (exit status 2), with the file and the
line:

    httpd: /etc/httpd.conf:7: unknown setting prot
    httpd: /etc/httpd.conf:9: a bad value for max_body

## SETTINGS

### port *number*

The TCP port to serve on, 1 to 65535. Default: **80**. Only root may
bind a port below 1024; httpd binds it before it becomes `user`.

### root *directory*

The directory served: `GET /a/b.html` is *directory*/a/b.html. A path
that leaves it, through `..` or a symbolic link, is not served (403 or
404). Default: **/var/www** when it can be read, else the directory
httpd was started in. Flag: `-d`.

### user *name*

The account httpd runs as once its port is bound: it reads files and
connects to FastCGI sockets with that account's rights, and checks
that it cannot become root again before it serves anything. The
account httpd (uid and gid 80, shell /sbin/nologin) exists for this.
Default: **none** - httpd stays the user that started it, root for the
service. Flag: `-u`.

### index *name*

The page a request for a directory is answered with, from that
directory. Default: **index.html**.

### listing yes | no

What a directory without that page gives: a list of its files (`yes`)
or 403 Forbidden (`no`). Default: **yes**. `on`, `off`, `1`, `0` mean
the same.

### health yes | no

Whether `GET /health` answers with the machine's state in JSON
(uptime, load, processes, memory, the machine) for a monitor
elsewhere.
Default: **yes**.

### fastcgi *prefix* *address*

A route to a FastCGI application (a responder): a request whose path
is *prefix* or begins with *prefix*/ goes to the application at
*address*, `unix:/path` (a unix socket) or `host:port` (TCP). The
application gets the CGI/1.1 variables (SCRIPT_NAME is *prefix*,
PATH_INFO the rest of the path) and the request's body; httpd sends
its answer back. Up to 16 routes, the `-F prefix=address` flags
counted; the longest matching prefix wins, so `/app/admin` may go
elsewhere than `/app`. The application's socket must be reachable for
`user`: a unix socket of mode 0660 with the group httpd, as Tryton's
fcgi.listen() makes it. Default: **none** (sysweb's `/sys` is added
by /etc/rc.d/httpd when `sysweb_enable` is YES). Flag: `-F`.

### timeout *seconds*

How long an application may take to answer, and a client to send a
request's body, before the client gets 504 Gateway Timeout. Default:
**30**. Flag: `-t`.

### max_body *size*

The largest request body (an upload) a FastCGI route takes: a number
of bytes, or with **K**, **M** or **G** (1024, 1024², 1024³); 0 for no
limit. A larger `Content-Length` gets 413 Payload Too Large; a body
without one gets 411. The body is passed to the application as it
arrives, so the limit is a policy, not memory httpd needs. Default:
**64M**. Flag: `-b`.

## FILES

- /etc/httpd.conf: the system's settings; an install writes one and
  keeps an edited one, sysupdate(8) does not touch it.
- /usr/etc/httpd.conf: the defaults of the base system, used when
  /etc/httpd.conf is not there (a system updated from an older
  release has none).
- /usr/share/doc/examples/httpd.conf: every setting, commented; a
  start for /etc/httpd.conf.

## EXAMPLES

The file a new system has:

    port 80
    root /var/www
    user httpd

A site whose directories show no file lists, with a Tryton guestbook
behind /guest and uploads up to 256 MiB:

    port 80
    root /var/www
    user httpd
    listing no
    fastcgi /guest unix:/var/run/guest.sock
    max_body 256M

Two applications, one of them on another machine's port, and a quiet
/health:

    port 8080
    root /srv/www
    user httpd
    health no
    fastcgi /app       unix:/var/run/app.sock
    fastcgi /app/admin unix:/var/run/admin.sock
    fastcgi /api       10.0.0.5:9000
    timeout 60

A setting tried on the side before the service takes it:

    httpd -f /etc/httpd.conf -p 8081 &
    wget -q -O - http://127.0.0.1:8081/health
    kill %1
    service httpd restart

## SEE ALSO

httpd(8), sysweb(8), rc.conf(5), sysupdate(8),
/usr/share/doc/reference/TRYTON-WEB.md (web applications in Tryton)
