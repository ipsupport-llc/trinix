"""check.py - the one reader of licenses/components (licenses/README.md).

    python3 -I licenses/check.py
        the checks below; one line per failure, exit 1 on any
    python3 -I licenses/check.py --disk MACHINE
        the license files of a new MACHINE disk, "SOURCE DEST" a line
        (os/install.sh puts them)
    python3 -I licenses/check.py --emulator TOOLCHAIN
        the texts an emulator archive built with TOOLCHAIN carries,
        "COMPONENT TEXT" a line; nothing for a toolchain that links
        nothing of others in statically (NOTHING_STATIC)
    python3 -I licenses/check.py --list
        "COMPONENT IN" a line (the suite compares it with its own list)
    python3 -I licenses/check.py --scan-as PATH FILE
        the header scan of FILE as though it were PATH in the tree

The checks: the manifest's form (fields in their order, single tokens
where a token is meant), each license an SPDX expression of known ids
(LicenseRef-NAME where none fits), each text there and not empty,
every directory in ports/ some component's source, NOTICE naming every
component, every package's recipe shipping its text (and the License
of a package of trinix's own, and a GPL package's SOURCE note) with
the manifest's license, every emulator toolchain decided, and the
header scan: every copyright line in the shipped trees (ports/,
emulator/, os/, tools/, nn/, pkg/src) is in the text of the component
whose source holds it, or is trinix's own.

Other programs import it (parse, load, disk_files, emulator_texts)."""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# the fields of a block, in this order; notice may be left out
FIELDS = ["component", "name", "authors", "license", "text", "notice", "src", "in", "url"]
OPTIONAL = {"notice"}
TOKEN = re.compile(r"[a-z0-9][a-z0-9-]*")
PATH = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_./+-]*")

# the toolchains the release builds the emulator with (release/build.py
# picks one per host); each is some component's `in = emulator ...` or
# here, where linking nothing of others' in statically is a decision
TOOLCHAINS = {
    "zig-linux": "Linux builds (zig cc, static, musl)",
    "zig-macos": "macOS builds made with zig cc",
    "llvm-mingw": "Windows builds (LLVM MinGW, static)",
    "apple-cc": "macOS builds made on a Mac with its cc",
}
NOTHING_STATIC = {
    # libSystem is linked dynamically; clang's builtins come from it too
    "apple-cc": "the Mac's cc links the emulator against libSystem, dynamically: nothing of others' is in it",
}
# what each toolchain also links in and needs no text: object code
# embedded under the LLVM exception (Apache-2.0 WITH LLVM-exception
# lifts sections 4(a), 4(b) and 4(d) for it)
EXEMPT = {
    "llvm-mingw": "compiler-rt's builtins (Apache-2.0 WITH LLVM-exception): embedded object code, no text needed",
}

# SPDX ids whose texts were compared with the components' (and
# trinix's own); anything else is a LicenseRef-NAME
SPDX = {"0BSD", "Apache-2.0", "BSD-1-Clause", "BSD-2-Clause", "BSD-3-Clause", "GPL-3.0-or-later", "ICU", "ISC", "MIT",
        "MPL-2.0", "Unicode-3.0", "Unlicense", "WTFPL", "Zlib", "blessing", "bzip2-1.0.6"}
SPDX_EXCEPTIONS = {"LLVM-exception"}

# the trees whose files go into a release (the header scan)
SHIPPED = ["ports", "emulator", "os", "tools", "nn", "pkg/src"]
# copyright lines the scan finds that need no text, with why
ACCOUNTED = {
    "ports/deco/draw.c": "the program's own banner (S.Vakulenko: Serge Vakulenko, LICENSE.txt)",
    "ports/crypto/libtommath/bn_mp_prime_strong_lucas_selfridge.c":
        "Thomas R. Nicely's code, released into the public domain: no notice to keep",
}
# a component whose text names no holders and whose sources travel
# with it keeps its per-file notices there: the GPL's Corresponding Source
COPYLEFT = re.compile(r"^GPL-")


class Bad(ValueError):
    pass


def parse(text, where="licenses/components"):
    """[{field: value}] of the manifest's text, in its order; Bad on
    anything out of form"""
    out = []
    for n, line in enumerate(text.split("\n"), 1):
        if not line.strip() or line.startswith("#"):
            continue
        m = re.fullmatch(r"([a-z]+) = (\S.*)", line)
        if not m:
            raise Bad(f"{where}:{n}: not FIELD = VALUE")
        k, v = m.groups()
        if v != v.strip():
            raise Bad(f"{where}:{n}: {k}: spaces around the value")
        if k not in FIELDS:
            raise Bad(f"{where}:{n}: no field {k}")
        if k == "component":
            out.append({"component": v, "_line": n})
        elif not out:
            raise Bad(f"{where}:{n}: {k} before the first component")
        else:
            c = out[-1]
            have = [f for f in FIELDS if f in c]
            nxt = [f for f in FIELDS[FIELDS.index(have[-1]) + 1:]]
            want = next(f for f in nxt if f not in OPTIONAL or f == k) if nxt else None
            if k != want:
                raise Bad(f"{where}:{n}: {k} out of order in {c['component']} (fields: {', '.join(FIELDS)})")
            c[k] = v
    for c in out:
        miss = [f for f in FIELDS if f not in c and f not in OPTIONAL]
        if miss:
            raise Bad(f"{where}:{c['_line']}: {c['component']} has no {', '.join(miss)}")
        if not TOKEN.fullmatch(c["component"]):
            raise Bad(f"{where}:{c['_line']}: component {c['component']}: a-z, 0-9 and - only")
        for f in ("text", "notice"):
            if f in c and not PATH.fullmatch(c[f]):
                raise Bad(f"{where}:{c['_line']}: {c['component']}: {f} is one path")
        if c["src"] != "none" and not all(PATH.fullmatch(s) for s in c["src"].split(" ")):
            raise Bad(f"{where}:{c['_line']}: {c['component']}: src is paths or none")
        where_to(c, where)
    names = [c["component"] for c in out]
    for x in names:
        if names.count(x) > 1:
            raise Bad(f"{where}: {x} named twice")
    return out


def where_to(c, where="licenses/components"):
    """(kind, args) of a component's in: base, package NAME, model
    MACHINE..., emulator TOOLCHAIN..."""
    w = c["in"].split(" ")
    ok = (w == ["base"] or (w[0] == "package" and len(w) == 2 and TOKEN.fullmatch(w[1]))
          or (w[0] == "model" and len(w) > 1 and all(m in ("trivm", "riscv64") for m in w[1:]))
          or (w[0] == "emulator" and len(w) > 1 and all(t in TOOLCHAINS for t in w[1:])))
    if not ok:
        raise Bad(f"{where}:{c['_line']}: {c['component']}: in = {c['in']} (base, package NAME, "
                  f"model MACHINE..., emulator {'|'.join(TOOLCHAINS)}...)")
    return w[0], w[1:]


def load(root=ROOT):
    return parse(open(os.path.join(root, "licenses", "components"), encoding="utf-8").read())


def disk_files(comps, machine):
    """(source, destination) of the license files on a new disk"""
    out = [("LICENSE", "/usr/share/licenses/trinix"), ("NOTICE", "/usr/share/licenses/NOTICE")]
    for c in comps:
        kind, args = where_to(c)
        if kind == "base" or (kind == "model" and machine in args):
            out.append((c["text"], "/usr/share/licenses/" + c["component"]))
            if "notice" in c:
                out.append((c["notice"], "/usr/share/licenses/" + c["component"] + ".NOTICE"))
    return out


def emulator_texts(comps, toolchain):
    """(component, text) of what TOOLCHAIN links in; Bad for a
    toolchain the manifest has not decided"""
    if toolchain not in TOOLCHAINS:
        raise Bad(f"no toolchain {toolchain} ({', '.join(TOOLCHAINS)})")
    out = [(c["component"], c["text"]) for c in comps
           if where_to(c)[0] == "emulator" and toolchain in where_to(c)[1]]
    if not out and toolchain not in NOTHING_STATIC:
        raise Bad(f"the toolchain {toolchain} has no components and is not in NOTHING_STATIC")
    return out


# ---------------- SPDX expressions ----------------

def spdx_ok(expr):
    """an SPDX expression of known ids (or LicenseRef-NAME), with AND,
    OR, WITH and parentheses"""
    toks = re.findall(r"\(|\)|[^\s()]+", expr)
    pos = 0

    def ident():
        nonlocal pos
        if pos >= len(toks):
            return False
        t = toks[pos]
        if t == "(":
            pos += 1
            if not ors() or pos >= len(toks) or toks[pos] != ")":
                return False
            pos += 1
            return True
        if t in SPDX or re.fullmatch(r"LicenseRef-[A-Za-z0-9.-]+", t):
            pos += 1
            if pos < len(toks) and toks[pos] == "WITH":
                pos += 1
                if pos >= len(toks) or toks[pos] not in SPDX_EXCEPTIONS:
                    return False
                pos += 1
            return True
        return False

    def ands():
        nonlocal pos
        if not ident():
            return False
        while pos < len(toks) and toks[pos] == "AND":
            pos += 1
            if not ident():
                return False
        return True

    def ors():
        nonlocal pos
        if not ands():
            return False
        while pos < len(toks) and toks[pos] == "OR":
            pos += 1
            if not ands():
                return False
        return True

    return ors() and pos == len(toks)


# ---------------- the header scan ----------------

COPY = re.compile(r"(?:\bcopyright\s*(?:\(c\)|©)\s*|\bcopyright\s+(?=\d{4})|©\s*(?=\d{4}))"
                  r"((?:\d{4}(?:\s*[-,]\s*\d{2,4})*[,.\s]*)*)(.*)", re.I)


def norm(s):
    return re.sub(r"[^a-z0-9]+", " ", s.lower()).strip()


def holders(text):
    """the holders of the copyright lines in a file's text: a
    "copyright" with (c), © or a year after it; the holder on the next
    line when the line has only years"""
    out = []
    lines = text.split("\n")
    for i, line in enumerate(lines):
        m = COPY.search(line)
        if not m:
            continue
        rest = m.group(2).replace("\\n", " ")
        rest = re.sub(r"<[^>]*>|\ball rights reserved\b.*|\bby\b", " ", rest, flags=re.I)
        h = norm(rest)
        if not h and i + 1 < len(lines):
            h = norm(re.sub(r"\ball rights reserved\b.*", "", lines[i + 1], flags=re.I))
        if len(h) >= 3:
            out.append((i + 1, h))
    return out


def owner(comps, path):
    best, n = None, -1
    for c in comps:
        for s in c["src"].split(" "):
            if s != "none" and (path == s or path.startswith(s + "/")) and len(s) > n:
                best, n = c, len(s)
    return best


def scan_text(comps, root, path, text, cache):
    """problems with one file's copyright lines: each is in its
    component's text, or trinix's own"""
    bad = []
    if path in ACCOUNTED:
        return bad
    c = owner(comps, path)
    for n, h in holders(text):
        if c is None:
            if "ipsupport" not in h:
                bad.append(f"{path}:{n}: a copyright of others ({h[:50]}) in no component's source")
            continue
        if COPYLEFT.match(c["license"]):
            continue
        if c["text"] not in cache:
            cache[c["text"]] = norm(re.sub(r"<[^>]*>", " ", open(os.path.join(root, c["text"]), encoding="utf-8",
                                                                     errors="replace").read()))
        if h[:40] not in cache[c["text"]]:
            bad.append(f"{path}:{n}: {h[:50]} is not in {c['text']} ({c['component']})")
    if c is None:
        for n, line in enumerate(text.split("\n"), 1):
            m = re.search(r"SPDX-License-Identifier:\s*(\S+)|Permission is hereby granted|Redistribution and use in "
                          r"source and binary forms|released into the public domain", line)
            if m and m.group(1) != "Apache-2.0":
                bad.append(f"{path}:{n}: a license notice in no component's source: {line.strip()[:60]}")
    return bad


def scan(comps, root=ROOT):
    texts = {c["text"] for c in comps} | {c["notice"] for c in comps if "notice" in c}
    bad, cache = [], {}
    for top in SHIPPED:
        for dirpath, dirs, names in os.walk(os.path.join(root, top)):
            dirs[:] = sorted(d for d in dirs if not d.startswith(".") and d != "__pycache__")
            for name in sorted(names):
                p = os.path.join(dirpath, name)
                rel = os.path.relpath(p, root)
                if name.startswith(".") or rel in texts or os.path.islink(p):
                    continue
                with open(p, "rb") as f:
                    data = f.read()
                if b"\0" in data[:8192]:
                    continue
                bad += scan_text(comps, root, rel, data.decode("utf-8", "replace"), cache)
    return bad


# ---------------- the checks ----------------

def recipe(root, name):
    p = os.path.join(root, "pkg", "recipes", name + ".recipe")
    if not os.path.isfile(p):
        return None
    r = {"_lines": []}
    for line in open(p, encoding="utf-8"):
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            k, v = (s.strip() for s in line.split("=", 1))
            r["_lines"].append((k, v))
            r.setdefault(k, v)
    return r


def check(root=ROOT):
    """the failures, one string each"""
    bad = []
    try:
        comps = load(root)
    except Bad as e:
        return [str(e)]
    for c in comps:
        if not spdx_ok(c["license"]):
            bad.append(f"{c['component']}: license {c['license']} is not an SPDX expression of known ids")
        for f in ("text", "notice"):
            if f in c:
                p = os.path.join(root, c[f])
                if not os.path.isfile(p):
                    bad.append(f"{c['component']}: no {f} {c[f]}")
                elif len(open(p, encoding="utf-8", errors="replace").read().strip()) < 100:
                    bad.append(f"{c['component']}: the {f} {c[f]} is (nearly) empty")
        for s in c["src"].split(" "):
            if s != "none" and not os.path.exists(os.path.join(root, s)):
                bad.append(f"{c['component']}: no source {s}")
    srcs = {s for c in comps for s in c["src"].split(" ") if s != "none"}
    ports = sorted(d for d in os.listdir(os.path.join(root, "ports")) if os.path.isdir(os.path.join(root, "ports", d)))
    for d in ports:
        if not any(s == "ports/" + d or s.startswith("ports/" + d + "/") for s in srcs):
            bad.append(f"ports/{d} is no component's source")
    notice = open(os.path.join(root, "NOTICE"), encoding="utf-8").read()
    for d in ports:
        if f"ports/{d}" not in notice:
            bad.append(f"NOTICE does not name ports/{d}")
    for c in comps:
        named = re.search(r"(?<![\w-])" + re.escape(c["component"]) + r"(?![\w-])", notice, re.I) or \
            any(s != "none" and s in notice for s in c["src"].split(" "))
        if not named:
            bad.append(f"NOTICE names neither {c['component']} nor its source")
    # the packages: each recipe ships its license text, with the manifest's license
    pkgs = {where_to(c)[1][0]: c for c in comps if where_to(c)[0] == "package"}
    names = sorted(f[:-len(".recipe")] for f in os.listdir(os.path.join(root, "pkg", "recipes")) if f.endswith(".recipe"))
    for pk in set(pkgs) | set(names):
        r = recipe(root, pk)
        if r is None:
            bad.append(f"{pk}: no pkg/recipes/{pk}.recipe")
            continue
        c = pkgs.get(pk)
        text, lic = (c["text"], c["license"]) if c else ("LICENSE", "Apache-2.0")
        if ("file", f"share/licenses/{pk} {text}") not in r["_lines"] or ("link", f"share/licenses/{pk}") not in r["_lines"]:
            bad.append(f"pkg/recipes/{pk}.recipe does not ship {text} as share/licenses/{pk} (and link it)")
        if r.get("license") != lic:
            bad.append(f"pkg/recipes/{pk}.recipe: license = {r.get('license')}, licenses/components: {lic}"
                       + ("" if c else " (no component: trinix's own)"))
        if c and COPYLEFT.match(c["license"]) and (
                ("source", f"share/licenses/{pk}.SOURCE") not in r["_lines"]
                or ("link", f"share/licenses/{pk}.SOURCE") not in r["_lines"]):
            bad.append(f"pkg/recipes/{pk}.recipe: a GPL package without source = share/licenses/{pk}.SOURCE (and its link)")
    for t in TOOLCHAINS:
        try:
            emulator_texts(comps, t)
        except Bad as e:
            bad.append(str(e))
    bad += scan(comps, root)
    return bad


def main():
    a = sys.argv[1:]
    try:
        if a[:1] == ["--disk"] and len(a) == 2:
            for s, d in disk_files(load(), a[1]):
                print(s, d)
        elif a[:1] == ["--emulator"] and len(a) == 2:
            for c, t in emulator_texts(load(), a[1]):
                print(c, t)
        elif a == ["--list"]:
            for c in load():
                print(c["component"], c["in"])
        elif a[:1] == ["--scan-as"] and len(a) == 3:
            bad = scan_text(load(), ROOT, a[1], open(a[2], encoding="utf-8", errors="replace").read(), {})
            for b in bad:
                print("FAIL licenses: " + b)
            sys.exit(1 if bad else 0)
        elif not a:
            bad = check()
            for b in bad:
                print("FAIL licenses: " + b)
            if bad:
                sys.exit(1)
            print(f"ok   licenses ({len(load())} components: the manifest's form and SPDX ids, every text, every "
                  "port a component, NOTICE, the packages' texts, the toolchains, the header scan)")
        else:
            sys.exit(__doc__.split("\n\n")[0])
    except Bad as e:
        sys.exit("licenses: " + str(e))


if __name__ == "__main__":
    main()
