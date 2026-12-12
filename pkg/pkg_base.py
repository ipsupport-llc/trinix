# pkg_base.py - pkg (pkg/pkg.ty): the configuration and its globals
# (set at run time: the other modules read them as cfg.NAME), the
# database, the lock, mirror fetches and index signatures, and small
# helpers.
import hashlib
import os
import shutil
import sqlite3
import sys
import urllib.request
import tryton


ROOT = ""                              # where the system is: "" in trinix, a staging tree on the host


LOCK = ""                              # the lock directory while this pkg holds it


BOOTING = False                        # pkg boot, which init runs before anything else


RELEASE = ""


MACHINE = ""


MIRRORS: list[str] = []


KEYS: list[bytes] = []


class PkgError(Exception):
    pass


def say(msg: str) -> None:
    print("pkg: " + msg)
    sys.stdout.flush()


def path(p: str) -> str:
    return ROOT + p


def read_text(p: str) -> str:
    with open(p) as f:
        return f.read()


# ---- the system: release, machine, mirrors, keys ----

def os_release() -> dict[str, str]:
    d: dict[str, str] = {}
    p = path("/usr/lib/os-release")
    if not os.path.exists(p):
        return d
    for line in read_text(p).split("\n"):
        if "=" in line and not line.startswith("#"):
            i = line.find("=")
            v = line[i + 1:].strip()
            if len(v) >= 2 and v.startswith('"') and v.endswith('"'):
                v = v[1:-1]
            d[line[:i]] = v
    return d


def load_config() -> None:
    global RELEASE, MACHINE
    rel = os_release()
    if RELEASE == "":
        RELEASE = rel.get("VERSION_ID", "")
    if MACHINE == "":
        MACHINE = rel.get("TRINIX_MACHINE", "")
    if RELEASE == "" or MACHINE == "":
        raise PkgError("no release or machine (/usr/lib/os-release)")
    if not good_name(RELEASE) or not good_name(MACHINE):
        raise PkgError("a bad release or machine name: " + RELEASE + "/" + MACHINE)
    conf = path("/etc/pkg.conf")
    if len(MIRRORS) == 0 and os.path.exists(conf):
        for line in read_text(conf).split("\n"):
            w = line.split()
            if len(w) == 2 and w[0] == "mirror":
                MIRRORS.append(w[1] if w[1].endswith("/") else w[1] + "/")
    kdir = path("/usr/share/pkg/keys")
    if os.path.isdir(kdir):
        for name in sorted(os.listdir(kdir)):
            if name.endswith(".pub"):
                KEYS.append(bytes.fromhex(read_text(os.path.join(kdir, name)).strip()))


# ---- the database ----

def db() -> sqlite3.Connection:
    os.makedirs(path("/pkg/db"), exist_ok=True)
    con = sqlite3.connect(path("/pkg/db/pkg.sqlite"))
    con.executescript(
        "CREATE TABLE IF NOT EXISTS serials (release TEXT, machine TEXT, serial INTEGER, "
        "hash TEXT, PRIMARY KEY (release, machine));"
        "CREATE TABLE IF NOT EXISTS avail (release TEXT, machine TEXT, name TEXT, version TEXT, "
        "summary TEXT, license TEXT, depends TEXT, hash TEXT, size INTEGER, isize INTEGER, "
        "PRIMARY KEY (release, machine, name));"
        "CREATE TABLE IF NOT EXISTS inst (release TEXT, name TEXT, version TEXT, hash TEXT, "
        "store TEXT, auto INTEGER, depends TEXT, PRIMARY KEY (release, name));"
        "CREATE TABLE IF NOT EXISTS links (release TEXT, link TEXT, name TEXT, "
        "PRIMARY KEY (release, link));"
        "CREATE TABLE IF NOT EXISTS boots (release TEXT PRIMARY KEY, seq INTEGER);"
        "CREATE TABLE IF NOT EXISTS migrated (release TEXT PRIMARY KEY);")
    return con


# ---- one pkg at a time ----
# Every command that changes something holds /pkg/db/lock (a directory:
# mkdir is atomic) for its whole run, so the database and the files it
# describes change together. A lock whose pkg is gone (a crash, a power
# loss) is taken over: its pid file names no running pkg.

def lock_owner(d: str) -> str:
    if os.path.exists(d + "/pid"):
        return read_text(d + "/pid").strip()
    return ""


def live_pkg(pid: str) -> bool:
    """could the pkg that wrote pid still run? (when in doubt: yes)"""
    if pid == "":
        return not BOOTING             # being made this moment, unless we are booting
    if not os.path.isdir("/proc/1"):
        return True                    # no /proc: cannot tell
    st = "/proc/" + pid + "/status"
    if not os.path.exists(st):
        return False
    t = read_text(st)
    return "Name:\tpkg\n" in t or "Name:\tsysupdate\n" in t or "Name:\tpython" in t   # python: pkg.ty on a host


def lock() -> None:
    lock_at(path("/pkg/db/lock"), "another pkg is running (/pkg/db/lock; if none is, remove it)")


def lock_at(d: str, busy: str) -> None:
    global LOCK
    os.makedirs(os.path.dirname(d), exist_ok=True)
    if os.path.isdir(d):
        pid = lock_owner(d)
        if live_pkg(pid):
            raise PkgError(busy)
        old = d + "." + str(os.getpid())    # taken over by one rename: of two pkgs, one wins
        try:
            os.rename(d, old)
        except OSError:
            raise PkgError(busy)
        if lock_owner(old) != pid:          # a new lock came between the look and the rename
            os.rename(old, d)
            raise PkgError(busy)
        remove_tree(old)
    try:
        os.mkdir(d)
    except FileExistsError:
        raise PkgError(busy)
    LOCK = d
    with open(d + "/pid", "w") as f:
        f.write(str(os.getpid()) + "\n")


def unlock() -> None:
    if LOCK != "" and lock_owner(LOCK) == str(os.getpid()):
        remove_tree(LOCK)


# ---- fetching ----

def fetch_from(mirror: str, rel: str) -> bytes:
    if mirror.startswith("file:"):
        with open(mirror[5:] + rel, "rb") as f:
            return f.read()
    return urllib.request.urlopen(mirror + rel, None, 120).read()      # a mirror that stalls is given up


def b27sha(data: bytes) -> str:
    return tryton.b27encode(hashlib.sha256(data).digest())


def parse_blocks(text: str, start: str) -> list[dict[str, str]]:
    """'key value' lines; a block begins at a 'start' line and ends at
    'end'; the lines before the first block are block 0"""
    out: list[dict[str, str]] = []
    cur: dict[str, str] = {}
    for line in text.split("\n"):
        if line == "":
            continue
        i = line.find(" ")
        k = line if i < 0 else line[:i]
        v = "" if i < 0 else line[i + 1:]
        if k == start:
            if len(out) == 0 or len(cur) > 0:    # the head (block 0), or a block without 'end'
                out.append(cur)
            cur = {}
        if k == "end":
            out.append(cur)
            cur = {}
            continue
        if k in cur:
            cur[k] = cur[k] + "\n" + v
        else:
            cur[k] = v
    if len(cur) > 0:
        out.append(cur)
    return out


def signed(data: bytes, sig: str) -> bool:
    try:
        s = bytes.fromhex(sig.strip())
    except ValueError:
        return False
    for k in KEYS:
        if tryton.ed25519_verify(k, s, data):
            return True
    return False


# ---- unpacking a package file ----

def octal(b: bytes) -> int:
    n = 0
    for c in b:
        if c >= 48 and c <= 55:
            n = n * 8 + c - 48
        elif c == 0 or c == 32:
            if n > 0:
                break
        else:
            raise PkgError("a bad tar header")
    return n


NAME_CHARS = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-._"


def good_name(s: str) -> bool:
    """a package's name or version, a release, a machine: a path component"""
    if s == "" or len(s) > 21 or s[0] == "." or s[0] == "-":
        return False
    for c in s:
        if c not in NAME_CHARS:
            return False
    return ".." not in s


def safe(p: str) -> bool:
    if p == "" or p.startswith("/") or "\\" in p:
        return False
    for part in p.split("/"):
        if part == "" or part == "." or part == "..":
            return False
    return True


def remove_tree(p: str) -> None:
    if os.path.islink(p):
        os.remove(p)
    elif os.path.isdir(p):
        shutil.rmtree(p)
    elif os.path.exists(p):
        os.remove(p)


def put_text(p: str, text: str) -> None:
    """write p whole, through a temporary and a rename"""
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p + ".new", "w") as f:
        f.write(text)
    os.rename(p + ".new", p)
