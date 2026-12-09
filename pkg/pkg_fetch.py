# pkg_fetch.py - pkg (pkg/pkg.ty): a package file from the mirrors, streamed to the cache and hashed,
# then checked and unpacked member by member; the signed indexes.
import hashlib
import os
import subprocess
import urllib.request
import tryton
from typing import BinaryIO
import pkg_base as cfg
from pkg_base import PkgError, b27sha, fetch_from, octal, parse_blocks, path, safe, say, signed


def best_index(name: str, what: str, magic: str, quiet: bool) -> tuple[str, str, int]:
    """the newest good signed index releases/RELEASE/MACHINE/name of
    the mirrors: its text, hash and serial (-1: none); magic is its
    first line's word, so a package index never passes for a base index
    or the other way round (one key signs both)"""
    rel = "releases/" + cfg.RELEASE + "/" + cfg.MACHINE + "/" + name
    best = ""
    best_hash = ""
    best_serial = -1
    for m in cfg.MIRRORS:
        try:
            data = fetch_from(m, rel)
            sig = fetch_from(m, rel + ".sig").decode("ascii")
        except Exception as e:
            if not quiet:
                say(m + ": " + str(e))
            continue
        if not signed(data, sig):
            if not quiet:
                say(m + ": the " + what + "'s signature does not check: skipped")
            continue
        text = data.decode("utf-8")
        head = parse_blocks(text, "package")[0]
        if head.get(magic, "") != "1" or head.get("release", "") != cfg.RELEASE or head.get("machine", "") != cfg.MACHINE:
            if not quiet:
                say(m + ": not the " + what + " of " + cfg.RELEASE + "/" + cfg.MACHINE + ": skipped")
            continue
        n = int(head.get("serial", "0"))
        if n > best_serial:
            best_serial = n
            best = text
            best_hash = b27sha(data)
    return (best, best_hash, best_serial)


# ---- installing ----

PKG_TRIES = 3


def fetch_package(name: str, h: str, size: int, version: str) -> str:
    """the package's file in /var/cache/pkg, streamed there and hashed
    as it comes; a download that fails or comes short is tried again,
    PKG_TRIES times a mirror"""
    rel = "files/" + h + ".tpk"
    os.makedirs(path("/var/cache/pkg"), exist_ok=True)
    dest = path("/var/cache/pkg/" + h[:16] + ".gz")     # TFS names: 23 characters at most
    for m in cfg.MIRRORS:
        for t in range(1, PKG_TRIES + 1):
            e = fetch_file_from(m, rel, dest, size, h, "the package")
            if e == "":
                return dest
            if t < PKG_TRIES:
                say(m + ": " + name + ": " + e + "; trying again (" + str(t + 1) + " of " + str(PKG_TRIES) + ")")
            else:
                say(m + ": " + name + ": " + e)
    raise PkgError("no mirror has " + name + " " + version)


def unpack(name: str, gz: str) -> str:
    """the package's tar as a file of octets, made without holding it in
    memory. On trivm gzip writes the tar's byte view as trytes; tbytes
    encodes it back, one octet in a tryte. Host staging and riscv64
    already have that form."""
    base = gz[:-3]                         # without .gz
    r = subprocess.run(["gzip", "-dkf", gz], capture_output=True, text=True)
    if r.returncode != 0:
        raise PkgError(name + ": gzip: " + r.stderr.strip())
    if cfg.ROOT != "" or cfg.MACHINE != "trivm":
        return base
    tar = base + ".tar"
    r = subprocess.run(["sh", "-c", 'tbytes "$1" > "$2"', "pkg-tbytes", base, tar],
                       capture_output=True, text=True)
    if r.returncode != 0:
        raise PkgError(name + ": tbytes: " + r.stderr.strip())
    os.remove(base)
    return tar


def read_exact(f: BinaryIO, n: int, what: str) -> bytes:
    out = b""
    while len(out) < n:
        b = f.read(n - len(out))
        if len(b) == 0:
            raise PkgError(what + ": a cut archive")
        out += b
    return out


def tar_name(h: bytes) -> str:
    name = h[0:100].split(b"\x00")[0].decode("ascii")
    prefix = h[345:500].split(b"\x00")[0].decode("ascii")
    if prefix != "":
        name = prefix + "/" + name
    return name


def copy_member(f: BinaryIO, out: BinaryIO, size: int, what: str) -> bytes:
    """copy one tar member in bounded pieces, hash it, then skip its padding"""
    hs = hashlib.sha256()
    left = size
    while left > 0:
        want = 65536
        if left < want:
            want = left
        b = f.read(want)
        if len(b) == 0:
            raise PkgError(what + ": a cut archive")
        hs.update(b)
        out.write(b)
        left -= len(b)
    pad = (size + 511) // 512 * 512 - size
    if pad > 0:
        read_exact(f, pad, what)
    return hs.digest()


def first_manifest(name: str, tar: str, cache: str) -> str:
    """the raw +MANIFEST member in a cache file (it must be first)"""
    with open(tar, "rb") as f:
        h = read_exact(f, 512, name)
        if h == bytes(512) or tar_name(h) != "+MANIFEST" or (h[156] != 48 and h[156] != 0):
            raise PkgError(name + ": no manifest")
        size = octal(h[124:136])
        dest = cache + ".man"
        with open(dest, "wb") as out:
            copy_member(f, out, size, name)
        return dest


def manifest_of(name: str, version: str, p: str) -> tuple[dict[str, tuple[int, str, int]], list[str]]:
    """the manifest's file and link lines, read one line at a time"""
    head: dict[str, str] = {}
    want: dict[str, tuple[int, str, int]] = {}
    links: list[str] = []
    with open(p) as f:
        for line in f:
            line = line.strip()
            if line == "":
                continue
            if line.startswith("file "):
                w = line[5:].split(" ")
                if len(w) != 4 or not safe(w[3]):
                    raise PkgError(name + ": a bad file line in the manifest")
                mode = 420
                if w[0] == "755":
                    mode = 493
                elif w[0] == "4755" and w[3].startswith("bin/") and len(w[3].split("/")) == 2:
                    mode = 2541
                elif w[0] != "644":
                    raise PkgError(name + ": " + w[3] + " has an unsupported mode " + w[0])
                if w[3] in want:
                    raise PkgError(name + ": duplicate file " + w[3])
                want[w[3]] = (mode, w[1], int(w[2]))
            elif line.startswith("link "):
                links.append(line[5:])
            else:
                i = line.find(" ")
                if i > 0:
                    head[line[:i]] = line[i + 1:]
    if head.get("name", "") != name or head.get("version", "") != version or \
            head.get("machine", "") != cfg.MACHINE or head.get("release", "") != cfg.RELEASE:
        raise PkgError(name + ": the manifest is for another package, version, machine or release")
    return (want, links)


def skip_member(f: BinaryIO, size: int, what: str) -> None:
    """skip one tar member and its padding to the next 512-octet record"""
    left = (size + 511) // 512 * 512
    while left > 0:
        b = f.read(65536 if left > 65536 else left)
        if len(b) == 0:
            raise PkgError(what + ": a cut archive")
        left -= len(b)


def place_member(name: str, raw: str, dest: str) -> None:
    """the member's byte-view bytes as the file they encode (already so
    in a host staging tree, which tfs puttb decodes, and on riscv64)"""
    if cfg.ROOT != "" or cfg.MACHINE != "trivm":
        os.rename(raw, dest)
        return
    r = subprocess.run(["sh", "-c", 'tbytes -d "$1" > "$2"', "pkg-tbytes", raw, dest],
                       capture_output=True, text=True)
    if r.returncode != 0:
        raise PkgError(name + ": tbytes -d: " + r.stderr.strip())
    os.remove(raw)


def untar_stream(name: str, tar: str, cache: str, tmp: str, want: dict[str, tuple[int, str, int]]) -> None:
    """check and write the root/ members of tar, never holding one in memory"""
    seen: set[str] = set()
    raw = cache + ".mem"
    with open(tar, "rb") as f:
        while True:
            h = f.read(512)
            if len(h) == 0:
                break
            if len(h) != 512:
                raise PkgError(name + ": a cut archive")
            if h == bytes(512):
                break
            mname = tar_name(h)
            size = octal(h[124:136])
            kind = h[156]
            if mname == "+MANIFEST":
                skip_member(f, size, name)
                continue
            if kind != 48 and kind != 0:
                skip_member(f, size, name)
                continue
            if not mname.startswith("root/"):
                raise PkgError(name + ": " + mname + " is outside root/")
            p = mname[5:]
            if not safe(p) or p not in want:
                raise PkgError(name + ": " + p + " is not in the manifest")
            if p in seen:
                raise PkgError(name + ": duplicate archive member " + p)
            mode, fh, fsize = want[p]
            with open(raw, "wb") as out:
                digest = copy_member(f, out, size, name)
            if size != fsize or tryton.b27encode(digest) != fh:
                raise PkgError(name + ": " + p + " does not match its hash")
            dest = tmp + "/" + p
            os.makedirs(os.path.dirname(dest), mode=0o755, exist_ok=True)
            place_member(name, raw, dest)
            seen.add(p)
    if len(seen) != len(want):
        raise PkgError(name + ": files of the manifest are missing")


def fetch_file_from(m: str, rel: str, dest: str, size: int, h: str, what: str) -> str:
    """one download from mirror m into dest, streamed and hashed: "" when
    it came whole and its hash matches, else what went wrong"""
    hs = hashlib.sha256()
    n = 0
    try:
        with open(dest, "wb") as out:
            if m.startswith("file:"):
                with open(m[5:] + rel, "rb") as src:
                    while True:
                        b = src.read(65536)
                        if len(b) == 0:
                            break
                        hs.update(b)
                        out.write(b)
                        n += len(b)
            else:
                resp = urllib.request.urlopen(m + rel, None, 120)
                while True:
                    b = resp.read(65536)
                    if len(b) == 0:
                        break
                    hs.update(b)
                    out.write(b)
                    n += len(b)
    except Exception as e:
        return str(e) + " after " + str(n) + " of " + str(size)
    if n != size:
        return "the download ended after " + str(n) + " of " + str(size)
    if tryton.b27encode(hs.digest()) != h:
        return what + " does not match its index"
    return ""
