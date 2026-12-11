#!/usr/bin/env python3
"""pkg/mkbase.py [--machine M] [--image IMG] [OUT] - the base set of
this release for machine M (trivm by default, or $MACHINE), what
sysupdate(8) installs (docs/PKG.md "The base set").

The set is the base tree and the kernel exactly as os/install.sh puts
them on a disk: mkbase makes a new image with os/mkdisk.sh (into out/,
removed after) or takes IMG, and takes out of it, with `tfs export`,
the active base tree (/usr: /system/A on a new disk) and the kernel
and its symbols from /boot. One source of truth: what install.sh
writes is what the set holds.

    OUT/files/HASH.tbase                     the set, named by its hash
    OUT/releases/RELEASE/MACHINE/base        its index (and base.sig)

The set is a gzip'd ustar archive of the machine's own units, as
trinix's tar writes one: on trivm a member's size counts trytes and the
archive travels in its byte view (<tbytes.h>), so `tar -xzf` inside
trinix gives back every file exactly; on riscv64 units are bytes and it
is a plain tar.gz. Its members: +base/MANIFEST, +base/kernel,
+base/kernel.map, then the tree (directories, files with their modes,
links), sorted, owner 0, one time (SOURCE_DATE_EPOCH or the commit's),
so building it again gives the same file.
The riscv64 release also carries its SD-boot kernel's symbols at
+base/visionfive2.map (provided with --visionfive2-map) and that kernel
itself at +base/visionfive2.Image (--visionfive2-image), which sysupdate
writes to a board's boot partition (bootfat(8)).

The index names the release line, the machine, a serial (raised only
when the index changes, as mkmirror.py does), the version (TRINIX_VERSION
in the tree's /usr/lib/os-release: a release's X.Y.Z or X.Y.Z-rc.N,
else a development build X.Y-dev.N), the codename, the commit
($TRINIX_SOURCE_COMMIT or git's HEAD), the kernel's build id, the set's
hash and size and the room the tree takes on a disk. It is signed with
out/pkg-key, as the package indexes are (release/build.py signs it again
with the release's package key).
"""
import fcntl
import gzip
import io
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "pkg"))
import ed25519          # noqa: E402
import mirrorpage       # noqa: E402
import mkmirror         # noqa: E402

# the disk's block in units and the block pointers a block holds (tfscore.h)
BLOCK = {"trivm": (2187, 729), "riscv64": (4096, 512), "x86_64": (4096, 512)}
KERNEL = {"trivm": "kernel", "riscv64": "kernel.elf", "x86_64": "kernel.elf"}       # install.sh's copy in /boot


def die(msg):
    sys.exit("mkbase: " + msg)


def tfs(*args):
    r = subprocess.run([os.path.join(ROOT, "out", "tfs"), *args], capture_output=True, text=True)
    if r.returncode:
        die(f"tfs {' '.join(args)}: {r.stderr.strip()}")
    return r.stdout


def export(img, path, dest):
    """[(type, mode, size, path, target)] of what is below path"""
    out = []
    for line in tfs("export", img, path, dest).split("\n"):
        w = line.split(" ")
        if len(w) < 6:
            continue
        if w[2] != "0" or w[3] != "0":
            die(f"{path}/{w[5]} is not root's")
        out.append((w[0], int(w[1], 8), int(w[4]), w[5], w[6] if w[0] == "l" else ""))
    return out


def blocks(units, machine):
    """the blocks a file of so many units takes: data and indirect ones"""
    b, ptrs = BLOCK[machine]
    n = (units + b - 1) // b
    if n > 16:
        left = n - 16
        n += 1                                  # the single indirect block
        if left > ptrs:
            n += 1 + (left - ptrs + ptrs - 1) // ptrs
    return n


def os_release(path):
    d = {}
    for line in open(path, encoding="utf-8").read().split("\n"):
        k, _, v = line.partition("=")
        if k:
            d[k] = v.strip('"')
    return d


def build_id(kernel):
    """the kernel's build id, "#812 7f26fd0" after "C compiler) " in its
    version string (as kinstall and tfs find it); ASCII is itself in the
    byte view"""
    data = open(kernel, "rb").read()
    i = data.find(b"C compiler) #")
    if i < 0:
        return "-"
    words = data[i + len("C compiler) "):i + 64].split(b"\n")[0].split(b"\0")[0].split(b" ")
    return " ".join(w.decode("ascii", "replace") for w in words[:2])


def header(name, kind, mode, size, epoch, target=""):
    info = tarfile.TarInfo(name)
    info.type = {"d": tarfile.DIRTYPE, "f": tarfile.REGTYPE, "l": tarfile.SYMTYPE}[kind]
    info.mode = mode
    info.size = size if kind == "f" else 0
    info.mtime = epoch
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    info.linkname = target
    return info.tobuf(tarfile.USTAR_FORMAT, "ascii", "strict")


def member(out, name, kind, mode, units, epoch, data=b"", target=""):
    """one member: its header, then (a file) its byte view and zeros up
    to the next 512 units (a zero unit is a zero byte in the byte view)"""
    out.write(header(name, kind, mode, units, epoch, target))
    if kind == "f":
        out.write(data)
        out.write(b"\0" * ((512 - units % 512) % 512))


def units_of(data, machine):
    """the units of a file's byte view: bytes, or on trivm its trytes"""
    if machine != "trivm":
        return len(data)
    n, i = 0, 0
    while i < len(data):                        # as tfs's tb_dec reads it
        c = data[i]
        ln = 2 if 0xC2 <= c < 0xE0 else 3 if 0xE0 <= c < 0xF0 else 4 if c == 0xF0 else 1
        if ln > 1 and (i + ln > len(data) or not all(0x80 <= x <= 0xBF for x in data[i + 1:i + ln])):
            ln = 1
        n += 1
        i += ln
    return n


def make_set(machine, img, epoch, commit, visionfive2_map=None, visionfive2_image=None):
    """(the set's file, its index fields)"""
    work = tempfile.mkdtemp(dir=os.path.join(ROOT, "out"), prefix="mkbase.")
    try:
        tree = export(img, "/usr", os.path.join(work, "tree"))
        boot = {p: (k, s) for k, _, s, p, _ in export(img, "/boot", os.path.join(work, "boot"))}
        kfile = KERNEL[machine]
        for n in (kfile, "kernel.map"):
            if boot.get(n, ("", 0))[0] != "f":
                die(f"{img} has no /boot/{n}")
        rel = os_release(os.path.join(work, "tree", "lib", "os-release"))
        version, line = rel.get("TRINIX_VERSION", ""), rel.get("VERSION_ID", "")
        if not re.fullmatch(re.escape(line) + r"(\.\d+(-rc\.\d+)?|-dev\.\d+)", version):
            die(f"{img}: /usr/lib/os-release has no version of its line ({line} {version})")
        if rel.get("TRINIX_MACHINE") != machine:
            die(f"{img} is not a {machine} disk")
        m = re.search(r"\((.*)\)", rel.get("VERSION", ""))
        codename = m.group(1) if m else "-"
        kpath = os.path.join(work, "boot", kfile)
        kbuild = build_id(kpath)
        man = ["trinix-base 1", "release " + line, "machine " + machine, "version " + version,
               "codename " + codename, "commit " + commit, "kernel " + kbuild]
        need = 0
        for kind, mode, size, p, target in tree:
            if " " in p or " " in target:
                die(f"a space in {p}")
            if kind == "d":
                man.append(f"dir {mode:o} {p}")
            elif kind == "l":
                man.append(f"link {p} {target}")
            else:
                data = open(os.path.join(work, "tree", p), "rb").read()
                man.append(f"file {mode:o} {mkmirror.b27(data)} {size} {p}")
            need += blocks(size, machine) if kind == "f" else 1
        mtext = ("\n".join(man) + "\n").encode("ascii")
        tar = io.BytesIO()
        member(tar, "+base", "d", 0o755, 0, epoch)
        member(tar, "+base/MANIFEST", "f", 0o644, len(mtext), epoch, mtext)
        for dest, src in (("kernel", kfile), ("kernel.map", "kernel.map")):
            data = open(os.path.join(work, "boot", src), "rb").read()
            if units_of(data, machine) != boot[src][1]:
                die(f"/boot/{src}: its byte view does not give back its {boot[src][1]} units")
            member(tar, "+base/" + dest, "f", 0o644, boot[src][1], epoch, data)
        if visionfive2_map:
            with open(visionfive2_map, "rb") as f:
                data = f.read()
            member(tar, "+base/visionfive2.map", "f", 0o644, len(data), epoch, data)
            need += blocks(len(data), machine)
        if visionfive2_image:
            with open(visionfive2_image, "rb") as f:
                data = f.read()
            member(tar, "+base/visionfive2.Image", "f", 0o644, len(data), epoch, data)
            need += blocks(len(data), machine)
        for kind, mode, size, p, target in tree:
            data = open(os.path.join(work, "tree", p), "rb").read() if kind == "f" else b""
            member(tar, p, kind, mode, size, epoch, data, target)
        tar.write(b"\0" * 1024)
        tgz = gzip.compress(tar.getvalue(), compresslevel=9, mtime=0)
        b, _ = BLOCK[machine]
        return tgz, {"version": version, "codename": codename, "commit": commit, "kernel": kbuild,
                     "line": line, "size": (need + 2) * b}
    finally:
        shutil.rmtree(work)


def index_text(f, machine, serial, h, size):
    return "\n".join(["trinix-base 1", "release " + f["line"], "machine " + machine, f"serial {serial}",
                      "version " + f["version"], "codename " + f["codename"], "commit " + f["commit"],
                      "kernel " + f["kernel"], f"file {h} {size}", f"size {f['size']}"]) + "\n"


def publish(out, machine, tgz, f, sk):
    """the set into OUT/files, its index (a new serial only when it
    changes) and signature into place, the signature first"""
    h = mkmirror.b27(tgz)
    path = os.path.join(out, "files", h + ".tbase")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if not os.path.exists(path):
        tmp = f"{path}.{os.getpid()}.tmp"
        with open(tmp, "wb") as o:
            o.write(tgz)
        os.rename(tmp, path)
    d = os.path.join(out, "releases", f["line"], machine)
    os.makedirs(d, exist_ok=True)
    ipath = os.path.join(d, "base")
    serial = 1
    if os.path.exists(ipath):
        old = open(ipath, encoding="utf-8").read()
        m = re.search(r"^serial (\d+)$", old, re.M)
        oserial = int(m.group(1)) if m else 0
        if old == index_text(f, machine, oserial, h, len(tgz)):
            sig = ed25519.sign(sk, old.encode("utf-8")).hex() + "\n"
            if not os.path.exists(ipath + ".sig") or open(ipath + ".sig").read() != sig:
                with open(ipath + ".sig.tmp", "w") as o:
                    o.write(sig)
                os.rename(ipath + ".sig.tmp", ipath + ".sig")
            print(f"mkbase: {f['line']}/{machine}: trinix {f['version']}, unchanged (serial {oserial})")
            return
        serial = oserial + 1
    text = index_text(f, machine, serial, h, len(tgz)).encode("utf-8")
    tmp = f".{os.getpid()}.tmp"
    with open(ipath + ".sig" + tmp, "w") as o:
        o.write(ed25519.sign(sk, text).hex() + "\n")
    with open(ipath + tmp, "wb") as o:
        o.write(text)
    os.rename(ipath + ".sig" + tmp, ipath + ".sig")
    os.rename(ipath + tmp, ipath)
    print(f"mkbase: {f['line']}/{machine}: trinix {f['version']} ({f['codename']}), "
          f"{len(tgz)} bytes, serial {serial}")


def git(*a):
    r = subprocess.run(["git", *a], cwd=ROOT, capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else ""


def main():
    args = sys.argv[1:]
    machine, img, board_map, board_image = os.environ.get("MACHINE", "trivm"), "", None, None
    while args and args[0] in ("--machine", "--image", "--visionfive2-map", "--visionfive2-image") and len(args) >= 2:
        if args[0] == "--machine":
            machine = args[1]
        elif args[0] == "--image":
            img = args[1]
        elif args[0] == "--visionfive2-map":
            board_map = args[1]
        else:
            board_image = args[1]
        args = args[2:]
    if machine not in BLOCK or ((board_map or board_image) and machine != "riscv64") or \
            (board_image and not board_map) or len(args) > 1 or args[:1] and args[0].startswith("-"):
        die("usage: pkg/mkbase.py [--machine trivm|riscv64|x86_64] [--image IMG] "
            "[--visionfive2-map MAP [--visionfive2-image IMAGE]] [OUT]")
    out = args[0] if args else os.path.join(ROOT, "out", "mirror")
    commit = os.environ.get("TRINIX_SOURCE_COMMIT") or git("rev-parse", "HEAD") or "-"
    epoch = int(os.environ.get("SOURCE_DATE_EPOCH") or git("log", "-1", "--format=%ct") or 0)
    scratch = ""
    if not img:
        scratch = img = os.path.join(ROOT, "out", f"mkbase-{machine}-{os.getpid()}.img")
        r = subprocess.run(["sh", "os/mkdisk.sh", img], cwd=ROOT, env=dict(os.environ, MACHINE=machine, TRINIX_NO_TRILM="1"),
                           capture_output=True, text=True)
        if r.returncode:
            die("os/mkdisk.sh: " + (r.stdout + r.stderr)[-2000:])
    try:
        tgz, f = make_set(machine, img, epoch, commit, board_map, board_image)
    finally:
        if scratch:
            for p in (scratch, scratch + ".new"):
                if os.path.exists(p):
                    os.remove(p)
    sk = mkmirror.key()
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, ".lock"), "w") as lockf:     # one publisher at a time (mkmirror.py)
        fcntl.flock(lockf, fcntl.LOCK_EX)
        publish(out, machine, tgz, f, sk)
        mirrorpage.write(out, ed25519.public_key(sk).hex())


if __name__ == "__main__":
    main()
