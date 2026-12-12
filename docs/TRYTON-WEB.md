# Tryton for the web: fcgi, web, and httpd

A Tryton program can be a web application: **httpd(8)** serves it over
HTTP, speaking FastCGI 1.0 to the program, and two system modules in
`/usr/share/tryton` do the program's side:

- **fcgi**: the FastCGI protocol — records, requests, replies,
  listening on a Unix socket or TCP address.
- **web**: a small framework on top — routes, requests, replies,
  HTML escaping, a minimal template helper.

Both are plain Python files that are also valid Tryton, so the same
program runs under `ty` inside trinix and under `python3` on the host
(tests/ty/webfw.ty checks they print the same).

## Hello, world

```python
import fcgi
import web

web.route("GET", "/", "index")

def dispatch(name: str) -> None:
    if name == "index":
        web.html("<h1>hello from trinix</h1>")
    else:
        web.notfound()

srv = fcgi.listen("unix:/var/run/hello.sock")
while True:
    c = fcgi.accept(srv)
    if web.begin(c):
        try:
            dispatch(web.dispatch())
        except Exception as e:
            web.fail(e)
        web.finish(c)
    else:
        c.close()
```

Run it (`ty hello.ty`, or build it with `ty -c hello.ty -o hello`),
then tell httpd where it lives:

    httpd -p 80 -d /var/www -F /hello=unix:/var/run/hello.sock

and `http://machine/hello` answers the page. Every request whose path
is `/hello` or starts with `/hello/` goes to the program; httpd sends
the path's rest as `PATH_INFO` (`/hello/a/b` reaches the program as
`/a/b`), the longest `-F` prefix wins, and everything else is still
served as files.

## Why it looks like this

Tryton v1 has no classes and no first-class functions, so the usual
`app.route("GET", "/x", handler)` with a table of functions cannot be
written. Instead:

- `web.route(method, pattern, name)` registers a route by **name**;
  patterns match whole path segments and `<name>` captures one.
- `web.begin(c)` reads the request on the accepted socket into the
  framework's state; it returns 0 when the client sent nothing usable
  (just close the socket then).
- `web.dispatch()` returns the name of the first route matching the
  request, or `""`. Your `dispatch()` maps the name to the code —
  an `if` chain, as above, is the whole mechanism.
- The handler's reply is picked up by `web.finish(c)`, which writes
  the CGI-style answer and closes the connection. An exception in the
  handler gives a 500 and a line on STDERR (httpd logs it), not a dead
  server; a nameless request gets `web.notfound()` — 404, or 405 with
  an `Allow:` header when the path matched under other methods.

## Requests

Inside a handler the request is read through the module:

- `web.method()`, `web.path()`: the method and `PATH_INFO`.
- `web.arg(name)`: a `<name>` segment the route captured.
- `web.q(name)`: a `?a=1&b=2` field, `+` and `%XX` decoded.
- `web.form(name)`: a field of a `application/x-www-form-urlencoded`
  body (httpd passes POST, PUT and DELETE to FastCGI routes; a body
  needs `Content-Length`, 411 without, 413 above 1 MiB).
- `web.header(name)`, `web.cookie(name)`: request headers (HTTP_*
  params) and `Cookie:` fields.
- `web.body()`: the raw request body.

## Replies

- `web.text(s)`, `web.html(s)`, `web.jsons(s)`, `web.send(code, type, s)`
  and `web.sendb(code, type, bytes)` set the reply.
- `web.redirect(url)` sends 303 See Other — the redirect after a POST
  that makes the follow-up a GET.
- `web.add_header("Set-Cookie: a=b; Path=/")` adds a header line.
- `web.escape(s)` is for anything the request sent that goes back
  into HTML; `web.tpl(text, d)` substitutes `{name}` escaped and
  `{name!}` raw.

## A form: the guestbook

A second example, kept small: entries in `/var/db/guestbook.txt`, a
POST form, a redirect back (the POST-redirect-GET of every guestbook
ever). Put it under `/var/db` because that is where a trinix machine
keeps mutable data.

```python
import fcgi
import os
import web

DB = "/var/db/guestbook.txt"

web.route("GET", "/", "index")
web.route("POST", "/sign", "sign")

PAGE = """<html><body>
<h1>guestbook</h1>
<form method="post" action="sign">
<p><input name="who" size="20"> <input name="note" size="40"></p>
<p><input type="submit" value="sign"></p>
</form>
{entries}
</body></html>"""


def index() -> None:
    rows = ""
    try:
        for line in open(DB).read().split("\n"):
            if line:
                f2 = line.split("\t", 1)
                if len(f2) == 2:
                    who, note = f2[0], f2[1]
                else:
                    continue
                rows += "<p><b>" + web.escape(who) + "</b>: " + \
                        web.escape(note) + "</p>\n"
    except OSError:
        pass
    web.html(web.tpl(PAGE, {"entries": rows}))


def dispatch(name: str) -> None:
    if name == "index":
        index()
    elif name == "sign":
        who = web.form("who").replace("\t", " ").replace("\n", " ")
        note = web.form("note").replace("\t", " ").replace("\n", " ")
        if who and note:
            f = open(DB, "a")
            f.write(who + "\t" + note + "\n")
            f.close()
        web.redirect(".")              # back to the form
    else:
        web.notfound()


srv = fcgi.listen("unix:/var/run/guestbook.sock")
while True:
    c = fcgi.accept(srv)
    if web.begin(c):
        try:
            dispatch(web.dispatch())
        except Exception as e:
            web.fail(e)
        web.finish(c)
    else:
        c.close()
```

    httpd -p 80 -d /var/www -F /gb=unix:/var/run/guestbook.sock

## fcgi on its own

Programs that do not want the framework still get the protocol:
`fcgi.listen(addr)` (which also accepts `host:port`), `fcgi.accept`,
`fcgi.request(c)` returning `(request_id, params, body)`,
`fcgi.reply(c, rid, stdout_bytes, stderr_bytes)`. The codec —
`record()`, `stream()`, `scan()`, `pairs()`, `unpairs()` — works on
bytes alone, which is how the host-side tests cover it without a
socket.

## Debugging

- The program's own `print` goes to its console or, as a service, to
  `/var/log/NAME.log`; `web.fail(e)` reports handler exceptions on the
  FastCGI STDERR stream, which httpd writes to syslog (`/var/log/messages`).
- httpd logs every request as `PEER METHOD PATH CODE` — 502 says the
  responder was not there or died, 504 that it took over `-t` seconds.
- Answer directly: `nc -l -p PORT` style checks do not apply to a Unix
  socket, but the same program can `fcgi.listen("127.0.0.1:9000")` and
  httpd can `-F /app=127.0.0.1:9000`.
- Run the program under `python3` on the host with
  `PYTHONPATH=.../os/share/tryton` to iterate quickly; the modules are
  ordinary Python.

## Limits of Tryton v1 that shaped this

- No classes or function values: routes are named, the application
  owns dispatch; the request and reply live in module state, so one
  request is served at a time (which is also what httpd's
  one-connection-per-request asks for).
- `d.get(k)` without a default is refused (it could give `None`,
  which v1 cannot hold): the accessors all give `""` for an absent
  field.
- `str.partition` is not in v1; `find` is.
