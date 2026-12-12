"""web - a small web framework over fcgi for Tryton (docs/TRYTON-WEB.md).

Tryton v1 has no classes or function values, so an App object that
registers handlers cannot exist: the framework keeps the request and
the reply in module state, and the application's own dispatch() picks
the handler by the route's name:

    import fcgi, web

    web.route("GET", "/notes/<id>", "note")

    def dispatch(name: str) -> None:
        if name == "note":
            web.html("<h1>note " + web.escape(web.arg("id")) + "</h1>")
        else:
            web.notfound()

    srv = fcgi.listen("unix:/var/run/notes.sock")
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

Route patterns match whole path segments; <name> takes one segment.
The reply is a CGI head (Status, Content-Type, extra headers) and a
body, sent as the FastCGI STDOUT stream.
"""

import fcgi
import socket

_routes: list[tuple[str, str, str]] = []    # (method, pattern, name), in order
_rid = 0
_method = "-"
_path = "/"
_args: dict[str, str] = {}
_query: dict[str, str] = {}
_form: dict[str, str] = {}
_headers: dict[str, str] = {}
_cookies: dict[str, str] = {}
_body = b""
_code = 200
_ctype = "text/plain; charset=utf-8"
_extra: list[str] = []
_err = b""
_pathseen = False                           # the path matched under another method
_allow: list[str] = []


def route(method: str, pattern: str, name: str) -> None:
    """register a route: method (or "*"), a path pattern with <name>
    segments, and the name dispatch() returns for it"""
    _routes.append((method, pattern, name))


def urldec(s: str) -> str:
    """'+', and %XX as UTF-8, decoded"""
    b = b""
    i = 0
    while i < len(s):
        c = s[i]
        if c == "+":
            b += b" "
            i += 1
        elif c == "%" and i + 2 < len(s):
            try:
                b += bytes.fromhex(s[i + 1:i + 3])
            except ValueError:
                b += c.encode()
            i += 3
        else:
            b += c.encode()
            i += 1
    return b.decode()


def _fields(s: str, d: dict[str, str]) -> None:
    """'a=1&b=2' into d; a bare name and bad escapes keep something readable"""
    for f in s.split("&"):
        if not f:
            continue
        i = f.find("=")
        if i < 0:
            d[urldec(f)] = ""
        else:
            d[urldec(f[:i])] = urldec(f[i + 1:])


def begin(c: socket.socket) -> int:
    """read the request on c into the module state: 1 when one came,
    0 when the client left or sent junk (the caller closes c)"""
    global _rid, _method, _path, _body, _code, _ctype, _err, _pathseen, _extra, _allow
    try:
        _rid, params, _body = fcgi.request(c)
    except (fcgi.Closed, ValueError, OSError):
        return 0
    _args.clear()
    _query.clear()
    _form.clear()
    _headers.clear()
    _cookies.clear()
    _extra = []
    _err = b""
    _pathseen = False
    _allow = []
    _code = 200
    _ctype = "text/plain; charset=utf-8"
    _method = params.get("REQUEST_METHOD", "GET")
    _path = params.get("PATH_INFO", "")
    if not _path:
        _path = "/"
    try:
        _fields(params.get("QUERY_STRING", ""), _query)
    except ValueError:
        pass                            # not UTF-8: no query fields
    for k in params:
        if k.startswith("HTTP_"):
            _headers[k[5:].lower()] = params[k]
    if params.get("CONTENT_TYPE", "").startswith("application/x-www-form-urlencoded"):
        try:
            _fields(_body.decode(), _form)
        except ValueError:
            pass                            # not UTF-8: no form fields
    for c2 in _headers.get("cookie", "").split(";"):
        i = c2.find("=")
        if i >= 0:
            _cookies[c2[:i].strip()] = urldec(c2[i + 1:].strip())
    return 1


def _match(pattern: str, path: str) -> bool:
    """does path match pattern, segment for segment? <name> segments
    take one segment each into _args"""
    pp = pattern.split("/")
    sp = path.split("/")
    if len(pp) != len(sp):
        return False
    args: dict[str, str] = {}
    for i in range(len(pp)):
        if len(pp[i]) > 2 and pp[i].startswith("<") and pp[i].endswith(">"):
            if not sp[i]:
                return False
            args[pp[i][1:-1]] = sp[i]
        elif pp[i] != sp[i]:
            return False
    _args.clear()
    for k in args:
        _args[k] = args[k]
    return True


def dispatch() -> str:
    """the name of the first route matching the request, or "" (then
    notfound() answers 404, or 405 when the path matched another method)"""
    global _pathseen
    for m, p, name in _routes:
        if _match(p, _path):
            if m == _method or m == "*":
                return name
            _pathseen = True
            if m not in _allow:
                _allow.append(m)
    return ""


def method() -> str:
    return _method


def path() -> str:
    return _path


def arg(name: str) -> str:
    """a <name> segment the matched route captured ("" when absent)"""
    return _args.get(name, "")


def q(name: str) -> str:
    """a field of the query string ("" when absent)"""
    return _query.get(name, "")


def form(name: str) -> str:
    """a field of a urlencoded POST body ("" when absent)"""
    return _form.get(name, "")


def header(name: str) -> str:
    """a request header, any case ("" when absent)"""
    return _headers.get(name.lower(), "")


def cookie(name: str) -> str:
    """a Cookie: field ("" when absent)"""
    return _cookies.get(name, "")


def body() -> bytes:
    """the request body as it came"""
    return _body


def escape(s: str) -> str:
    """s safe to put in HTML text or an attribute"""
    return (s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
             .replace('"', "&quot;").replace("'", "&#x27;"))


def tpl(text: str, d: dict[str, str]) -> str:
    """{name} in text replaced by escape(d[name]), {name!} by it raw;
    a missing name raises KeyError as a format would"""
    out = ""
    i = 0
    while True:
        j = text.find("{", i)
        if j < 0:
            return out + text[i:]
        out += text[i:j]
        k = text.find("}", j)
        if k < 0:
            return out + text[j:]
        name = text[j + 1:k]
        if name.endswith("!"):
            out += d[name[:-1]]
        else:
            out += escape(d[name])
        i = k + 1


def _reason(code: int) -> str:
    r = {200: "OK", 201: "Created", 204: "No Content", 301: "Moved Permanently",
         302: "Found", 303: "See Other", 400: "Bad Request", 403: "Forbidden",
         404: "Not Found", 405: "Method Not Allowed", 500: "Internal Server Error"}
    return r.get(code, "Status")


def send(code: int, ctype: str, body: str) -> None:
    """the reply: a status code, a content type and a text body (UTF-8)"""
    global _code, _ctype, _body
    _code = code
    _ctype = ctype
    _body = body.encode()


def sendb(code: int, ctype: str, body: bytes) -> None:
    """the reply, when the body is not text"""
    global _code, _ctype, _body
    _code = code
    _ctype = ctype
    _body = body


def html(page: str) -> None:
    send(200, "text/html; charset=utf-8", page)


def text(s: str) -> None:
    send(200, "text/plain; charset=utf-8", s)


def jsons(s: str) -> None:
    """an already-encoded JSON text"""
    send(200, "application/json", s)


def redirect(url: str) -> None:
    """303 See Other to url (a GET follows a POST's redirect)"""
    global _code, _extra
    _code = 303
    _extra = ["Location: " + url]


def add_header(line: str) -> None:
    """an extra reply header line ('Set-Cookie: a=b; Path=/')"""
    _extra.append(line)


def notfound() -> None:
    """404, or 405 with Allow when dispatch() saw the path under other methods"""
    if _pathseen:
        send(405, "text/plain; charset=utf-8", "405 Method Not Allowed\n")
        _extra.append("Allow: " + ", ".join(_allow))
    else:
        send(404, "text/plain; charset=utf-8", "404 Not Found\n")


def fail(e: Exception) -> None:
    """a handler's exception: a log line on the STDERR stream and 500"""
    global _err
    _err += ("web: " + type(e).__name__ + " " + str(e) + "\n").encode()
    send(500, "text/plain; charset=utf-8", "500 Internal Server Error\n")


def finish(c: socket.socket) -> None:
    """send the reply out on c and close it"""
    head = ("Status: " + str(_code) + " " + _reason(_code) + "\r\n" +
            "Content-Type: " + _ctype + "\r\n")
    for h in _extra:
        head += h + "\r\n"
    head += "\r\n"
    fcgi.reply(c, _rid, head.encode() + _body, _err)
    c.close()
