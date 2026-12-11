# HTTPD.CONF(5)

## NAME

httpd.conf - httpd's settings

## SYNOPSIS

    /etc/httpd.conf

## DESCRIPTION

httpd(8) reads /etc/httpd.conf when it starts, if it is there (`-f FILE`
names another, which must then be there). A line is a key and its
value; `#` starts a comment; blank lines do not count. A key httpd does
not know, or a value it cannot use, stops it with the file's name and
the line's number (exit status 2). Flags on the command line win over
the file.

- **port** *N*: the TCP port (80).
- **root** *DIR*: the directory served (/var/www if it can be read,
  else the current directory).
- **user** *NAME*: the user httpd becomes once the port is bound.
- **fastcgi** *PREFIX* *ADDR*: requests under PREFIX go to the FastCGI
  responder at ADDR, `unix:/path` or `host:port`; repeatable, 16 at
  most with -F's; the longest prefix wins.
- **timeout** *SECS*: how long a FastCGI responder may take to answer,
  and a client to send a body (30); 504 after it.
- **max_body** *SIZE*: the largest request body on a FastCGI route, with
  K, M or G (1024s); 0 for no limit (64M). Larger gets 413. The body
  goes to the responder as it arrives: the limit is a policy, not
  httpd's memory.
- **index** *NAME*: the page a directory is answered with (index.html).
- **listing** *yes|no*: list a directory without that page (yes); no
  gives 403.
- **health** *yes|no*: answer `GET /health` with the machine's state in
  JSON (yes).

## EXAMPLES

The shipped file:

    port 80
    root /var/www
    user httpd

A guestbook in Tryton behind /guest, uploads up to 256 MiB:

    fastcgi /guest unix:/var/run/guest.sock
    max_body 256M

## SEE ALSO

httpd(8), sysweb(8), rc.conf(5)
