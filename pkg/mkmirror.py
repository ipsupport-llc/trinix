#!/usr/bin/env python3
"""pkg/mkmirror.py [--machine M] [--release R] [OUT [RECIPES]] - build the package
mirror (docs/PKG.md), for every machine or only M.

For each recipe in pkg/recipes and each machine it names, take the
built files (make buildworld for that machine built them), make the
package file, name it by its hash, and write the release's index for
that machine, signed. OUT is out/mirror by default:

    OUT/releases/RELEASE/MACHINE/index      (and index.sig)
    OUT/files/HASH.tpk

Files are only added. An index is rewritten only when what it lists
changes, and then its serial grows by one. The signing key is
out/pkg-key (32 random bytes in hex, made on the first run; its public
half is out/pkg-key.pub, which install.sh puts into the image's
/usr/share/pkg/keys). The release is os/release, or --release R (a new
release's set, before os/release moves to it).

A recipe's `source = PATH` (a GPL package's) makes the file PATH in
the package: where its Corresponding Source is. With
$TRINIX_SOURCE_COMMIT and $TRINIX_SOURCE_URL (a release's build sets
them) it names that commit and that archive of the source tree;
without them, a fixed text saying the package was built from a
development tree. Such a package changes with every build only by that
note, so when the release's index already lists the same version-
revision and its package, less the note, is the same as the new one,
the old package stays (its note names the older commit's source, which
the mirror keeps): pkg upgrade fetches it only when it changed. The
old package comes from OUT/files or, when $TRINIX_PREVIOUS_MIRROR
names the published mirror (a URL or a directory; build.py sets it),
from there, checked against the index's hash.

A file's contents travel in their byte view: on riscv64 the built
file's bytes; on trivm what `tfs tbytes` gives, the file as trinix
holds it (a program's words as trytes) in <tbytes.h>'s mapping, which
pkg turns back into trytes when it installs (tryton.tbytes_write).
"""
import fcntl
import gzip
import hashlib
import io
import os
import time
import re
import subprocess
import sys
import tarfile
import tempfile
import textwrap
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "pkg"))
sys.path.insert(0, os.path.join(ROOT, "tests", "ty"))
import ed25519          # noqa: E402
import mirrorpage       # noqa: E402
from tryton import b27encode   # noqa: E402

MACHINES = {"trivm": ("out/os", "trx"), "riscv64": ("out/riscv64", "elf"), "x86_64": ("out/x86_64", "elf")}


def die(msg):
    sys.exit("mkmirror: " + msg)


def read_recipe(path):
    """key = value lines; file, dir, link and setuid may repeat"""
    r = {"file": [], "dir": [], "link": [], "setuid": []}
    for n, line in enumerate(open(path, encoding="utf-8"), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if "=" not in line:
            die(f"{path}:{n}: not key = value")
        k, v = (s.strip() for s in line.split("=", 1))
        if k in ("file", "dir", "link", "setuid"):
            r[k].append(v.split())
        else:
            r[k] = v
    for k in ("name", "version", "revision", "summary", "license", "machines"):
        if not r.get(k):
            die(f"{path}: no {k}")
    for k in ("name", "version", "revision"):     # what pkg takes (good_name in pkg.ty)
        if not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z+._-]*", r[k]) or ".." in r[k]:
            die(f"{path}: a {k} pkg would refuse: letters, digits and + - . _ only")
    # store names are VERSION-REVISION-HHHHHHHH and TFS names 23 characters at most
    if len(r["version"]) + 1 + len(r["revision"]) > 14 or len(r["name"]) > 21:
        die(f"{path}: name or version-revision too long for the store's directory names")
    return r


def for_machine(words, machine, n_fixed):
    """the words of a file/dir/link line, if the line is for this machine"""
    if len(words) > n_fixed and machine not in words[n_fixed:]:
        return None
    return words[:n_fixed]


def byte_view(path, machine):
    if machine != "trivm":                      # a byte machine: the file is its bytes
        return open(path, "rb").read()
    r = subprocess.run([os.path.join(ROOT, "out", "tfs"), "tbytes", path], capture_output=True)
    if r.returncode:
        die(f"tfs tbytes {path}: {r.stderr.decode().strip()}")
    return r.stdout


def source_note(rec):
    """the text of a package's source = PATH file (docs/PKG.md)"""
    n = rec["name"]
    lead = (f"{n} {rec['version']}-{rec['revision']} is under {rec['license']}; its text is "
            f"share/licenses/{n}, beside this file. Its Corresponding Source is the trinix source tree "
            "the package was built from")
    commit, url = os.environ.get("TRINIX_SOURCE_COMMIT", ""), os.environ.get("TRINIX_SOURCE_URL", "")
    if commit and url:
        paras = [lead + ":", f"    commit   {commit}\n    archive  {url}",
                 "The mirror that offers this package keeps that archive for as long as it offers the package."]
    else:
        paras = [lead + ", a development tree, not a release: its source is that tree. A release's "
                 "package names here the commit and the archive of the source tree."]
    paras.append(f"In that tree, ports/{n} holds the program's sources with the changes "
                 f"ports/{n}/TRINIX.md lists; pkg/recipes/{n}.recipe, the Makefile and the toolchain "
                 "(tools/, os/) build it.")
    return "\n\n".join(p if p.startswith("    ") else textwrap.fill(p, 72) for p in paras) + "\n"


def collect(rec, machine):
    """(path in the package, contents, mode) for each file, sorted"""
    build, ext = MACHINES[machine]
    out = {}

    def add(dest, src):
        if not os.path.isfile(src):
            die(f"{rec['name']} ({machine}): no {src} (make buildworld TARGET={machine})")
        if dest.startswith("/") or ".." in dest.split("/") or " " in dest:
            die(f"{rec['name']}: a bad path {dest}")
        mode = 0o755 if dest.startswith("bin/") else 0o644
        out[dest] = (byte_view(src, machine), mode)

    for words in rec["file"]:
        w = for_machine(words, machine, 2)
        if w:
            add(w[0], os.path.join(ROOT, w[1].replace("{build}", build).replace("{x}", ext)))
    for words in rec["dir"]:
        w = for_machine(words, machine, 2)
        if w:
            src = os.path.join(ROOT, w[1])
            for name in sorted(os.listdir(src)):
                if os.path.isfile(os.path.join(src, name)) and not name.startswith("."):
                    add(w[0] + "/" + name, os.path.join(src, name))
    for words in rec["setuid"]:
        if not words or not re.fullmatch(r"bin/[0-9A-Za-z_+.-]+", words[0]) or words[0] in ("bin/.", "bin/.."):
            die(f"{rec['name']}: setuid needs a path of the form bin/NAME")
        w = for_machine(words, machine, 1)
        if w:
            dest = w[0]
            if dest not in out:
                die(f"{rec['name']} ({machine}): no file for setuid path {dest}")
            out[dest] = (out[dest][0], 0o4755)
    if rec.get("source"):
        with tempfile.NamedTemporaryFile("w", dir=os.path.join(ROOT, "out"), suffix=".source",
                                         encoding="utf-8", delete=False) as f:
            f.write(source_note(rec))
        try:
            add(rec["source"], f.name)
        finally:
            os.remove(f.name)
    return sorted((d, c, m) for d, (c, m) in out.items())


def b27(data):
    return b27encode(hashlib.sha256(data).digest())


def links(rec, machine):
    return [w[0] for w in (for_machine(x, machine, 1) for x in rec["link"]) if w]


def manifest(rec, machine, release, files):
    lines = ["trinix-package 1",
             "name " + rec["name"],
             "version " + rec["version"] + "-" + rec["revision"],
             "machine " + machine,
             "release " + release,
             "summary " + rec["summary"],
             "license " + rec["license"],
             "depends " + rec.get("depends", "")]
    lines += ["link " + l for l in links(rec, machine)]
    lines += [f"file {mode:o} {b27(data)} {len(data)} {dest}" for dest, data, mode in files]
    return ("\n".join(lines) + "\n").encode("utf-8")


def package(rec, machine, release, files=None, man=None):
    if files is None:
        files = collect(rec, machine)
    if not files:
        return None
    if man is None:
        man = manifest(rec, machine, release, files)
    tar = io.BytesIO()
    with tarfile.open(fileobj=tar, mode="w", format=tarfile.USTAR_FORMAT) as t:
        def member(name, data, mode):
            info = tarfile.TarInfo(name)
            info.size = len(data)
            info.mode = mode
            info.mtime = 0
            info.uid = info.gid = 0
            info.uname = info.gname = ""
            t.addfile(info, io.BytesIO(data))
        member("+MANIFEST", man, 0o644)
        for dest, data, mode in files:
            member("root/" + dest, data, mode)
    tpk = gzip.compress(tar.getvalue(), compresslevel=9, mtime=0)
    return tpk, sum(len(d) for _, d, _ in files)


def package_manifest(tpk):
    """the +MANIFEST of a package file"""
    with tarfile.open(fileobj=io.BytesIO(gzip.decompress(tpk))) as t:
        return t.extractfile("+MANIFEST").read()


def local_package(out, h):
    """the package file h of OUT/files, checked against h; None when absent"""
    path = os.path.join(out, "files", h + ".tpk")
    if not os.path.exists(path):
        return None
    data = open(path, "rb").read()
    return data if b27(data) == h else None


def without_note(tpk, note):
    """a package's contents less its source note (the file note and its
    manifest line), for comparing two builds of one version"""
    out = []
    with tarfile.open(fileobj=io.BytesIO(gzip.decompress(tpk))) as t:
        for m in t.getmembers():
            data = t.extractfile(m).read()
            if m.name == "+MANIFEST":
                data = b"\n".join(l for l in data.split(b"\n") if not l.endswith(b" " + note.encode()))
            elif m.name == "root/" + note:
                continue
            out.append((m.name, m.mode, data))
    return out


def old_entries(ipath):
    """{name: entry} of the index at ipath (its own format, index_text)"""
    out, cur = {}, None
    if not os.path.exists(ipath):
        return out
    for line in open(ipath, encoding="utf-8").read().split("\n"):
        k, _, v = line.partition(" ")
        if k == "package":
            cur = {"name": v}
        elif cur is not None and k in ("version", "summary", "license", "depends"):
            cur[k] = v
        elif cur is not None and k == "file":
            cur["hash"], cur["size"] = v.split()[0], int(v.split()[1])
        elif cur is not None and k == "size":
            cur["isize"] = int(v)
        elif cur is not None and k == "end":
            out[cur["name"]] = cur
            cur = None
    return out


def old_package(out, h):
    """the published package file h: from OUT/files, or from
    $TRINIX_PREVIOUS_MIRROR; None when it cannot be had or its hash is
    not h"""
    path = os.path.join(out, "files", h + ".tpk")
    data = open(path, "rb").read() if os.path.exists(path) else None
    prev = os.environ.get("TRINIX_PREVIOUS_MIRROR", "")
    if data is None and prev and prev != "none":
        if prev.startswith(("http://", "https://")):
            # the published index names it, so the mirror has it: a fetch
            # that fails is the network, and a build that went on without
            # it would make a package of its own where the other build
            # keeps the old one (rc.16: not reproducible). Tried again,
            # then the build stops.
            url = prev.rstrip("/") + "/files/" + h + ".tpk"
            for t in range(3):
                try:
                    req = urllib.request.Request(url, headers={"User-Agent": "trinix-release"})
                    data = urllib.request.urlopen(req, None, 120).read()
                    if b27(data) == h:
                        break
                except OSError as e:
                    print(f"mkmirror: {url}: {e} (try {t + 1} of 3)", file=sys.stderr)
                data = None
                time.sleep(5)
            if data is None:
                sys.exit(f"mkmirror: the published {h}.tpk cannot be had from {prev}: stopped")
        else:
            try:
                data = open(os.path.join(prev, "files", h + ".tpk"), "rb").read()
            except OSError:
                data = None
    return data if data is not None and b27(data) == h else None


def index_text(release, machine, serial, entries):
    lines = ["trinix-index 1", "release " + release, "machine " + machine, f"serial {serial}"]
    for e in entries:
        lines += ["package " + e["name"], "version " + e["version"], "summary " + e["summary"],
                  "license " + e["license"], "depends " + e["depends"],
                  f"file {e['hash']} {e['size']}", f"size {e['isize']}", "end"]
    return "\n".join(lines) + "\n"


def key():
    sk_path = os.path.join(ROOT, "out", "pkg-key")
    if not os.path.exists(sk_path):
        os.makedirs(os.path.dirname(sk_path), exist_ok=True)
        fd = os.open(sk_path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        os.write(fd, (os.urandom(32).hex() + "\n").encode())
        os.close(fd)
    sk = bytes.fromhex(open(sk_path).read().strip())
    pub = ed25519.public_key(sk).hex() + "\n"
    if not os.path.exists(sk_path + ".pub") or open(sk_path + ".pub").read() != pub:
        tmp = f"{sk_path}.pub.{os.getpid()}"       # renamed into place: suites read it meanwhile
        with open(tmp, "w") as f:
            f.write(pub)
        os.rename(tmp, sk_path + ".pub")
    return sk


def main():
    args = sys.argv[1:]
    machines = list(MACHINES)
    release = open(os.path.join(ROOT, "os", "release")).read().strip()
    while args[:1] in (["--machine"], ["--release"]) and len(args) >= 2:
        if args[0] == "--machine":
            if args[1] not in MACHINES:
                die("no machine " + args[1])
            machines = [args[1]]
        else:
            release = args[1]
        args = args[2:]
    if not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z.+_-]{0,20}", release) or ".." in release:
        die("a bad release name " + release)
    out = args[0] if len(args) > 0 else os.path.join(ROOT, "out", "mirror")
    rdir = args[1] if len(args) > 1 else os.path.join(ROOT, "pkg", "recipes")
    recipes = [read_recipe(os.path.join(rdir, f)) for f in sorted(os.listdir(rdir)) if f.endswith(".recipe")]
    sk = key()
    os.makedirs(os.path.join(out, "files"), exist_ok=True)
    # one publisher at a time: a serial is read, raised and signed under
    # this lock, so two runs never sign different indexes with one serial
    lockf = open(os.path.join(out, ".lock"), "w")
    fcntl.flock(lockf, fcntl.LOCK_EX)
    for machine in machines:
        entries = []
        before = old_entries(os.path.join(out, "releases", release, machine, "index"))
        for rec in recipes:
            if machine not in rec["machines"].split():
                continue
            files = collect(rec, machine)
            if not files:
                continue
            man = manifest(rec, machine, release, files)
            isize = sum(len(d) for _, d, _ in files)
            prev = before.get(rec["name"])
            tpk = None
            if prev:
                old = local_package(out, prev["hash"])
                if old is not None and package_manifest(old) == man:
                    tpk = old                           # byte for byte what this recipe makes now
                    print(f"mkmirror: {release}/{machine}: {rec['name']} unchanged: kept")
            if tpk is None:
                tpk, isize = package(rec, machine, release, files, man)
                if rec.get("source") and prev and prev["version"] == rec["version"] + "-" + rec["revision"]:
                    old = old_package(out, prev["hash"])
                    if old is not None and without_note(old, rec["source"]) == without_note(tpk, rec["source"]):
                        tpk = old                       # the same package but for its note: the old one stays
                        print(f"mkmirror: {release}/{machine}: {rec['name']} unchanged but for its source note: kept")
            h = b27(tpk)
            path = os.path.join(out, "files", h + ".tpk")
            if not os.path.exists(path):
                tmp = f"{path}.{os.getpid()}.tmp"     # several builds may run at once
                with open(tmp, "wb") as f:
                    f.write(tpk)
                os.rename(tmp, path)
            entries.append({"name": rec["name"], "version": rec["version"] + "-" + rec["revision"],
                            "summary": rec["summary"], "license": rec["license"],
                            "depends": rec.get("depends", ""), "hash": h, "size": len(tpk), "isize": isize})
        d = os.path.join(out, "releases", release, machine)
        os.makedirs(d, exist_ok=True)
        ipath = os.path.join(d, "index")
        serial = 1
        if os.path.exists(ipath):
            old = open(ipath, encoding="utf-8").read()
            oserial = int(old.split("\n")[3].split()[1])
            if old == index_text(release, machine, oserial, entries):
                sig = ed25519.sign(sk, old.encode("utf-8")).hex() + "\n"
                if not os.path.exists(ipath + ".sig") or open(ipath + ".sig").read() != sig:
                    tmp = f"{ipath}.sig.{os.getpid()}.tmp"     # a run that stopped between the two renames
                    with open(tmp, "w") as f:
                        f.write(sig)
                    os.rename(tmp, ipath + ".sig")
                print(f"mkmirror: {release}/{machine}: {len(entries)} packages, unchanged (serial {oserial})")
                continue
            serial = oserial + 1
        text = index_text(release, machine, serial, entries).encode("utf-8")
        tmp = f".{os.getpid()}.tmp"
        with open(ipath + ".sig" + tmp, "w") as f:          # the index's signature, then the index:
            f.write(ed25519.sign(sk, text).hex() + "\n")     # both renamed in place, the index last
        with open(ipath + tmp, "wb") as f:
            f.write(text)
        os.rename(ipath + ".sig" + tmp, ipath + ".sig")
        os.rename(ipath + tmp, ipath)
        print(f"mkmirror: {release}/{machine}: {len(entries)} packages, serial {serial}")
    mirrorpage.write(out, ed25519.public_key(sk).hex())   # the front page: what the mirror has now


if __name__ == "__main__":
    main()
