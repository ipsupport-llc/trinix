#!/usr/bin/env python3
"""tests/man/commands.py - every command on a disk image has a page.

    python3 -I tests/man/commands.py IMG DIR...

Lists /bin, /sbin, /usr/libexec and /pkg/bin of IMG (out/tfs ls) and looks for each
name among the names of the NAME lines of the pages in DIR... (man/ and
out/man: the base's and the packages' pages, sections 1 and 8) that
IMG has in /usr/share/man or /pkg/share/man. The
test programs of os/tests (installed in /bin for the os suite) and the
names in tests/man/nopage.txt need none. Prints a line per command
without a page and exits 1 if there was one.
"""
import os
import re
import subprocess
import sys


def listing(img, d):
    """the names in directory d of the image, but subdirectories"""
    out = subprocess.run(["out/tfs", "ls", img, d], capture_output=True, text=True).stdout
    names = []
    for line in out.split("\n"):
        m = re.match(r"\s*\d+\s+(\d+)\s+\d+\s+(\S+)$", line)
        if m and m.group(2) not in (".", "..") and m.group(1) != "1":
            names.append(m.group(2))
    return names


def page_names(top, installed):
    """the names of the pages of top (sections 1 and 8) that the image has"""
    names = set()
    for s in ("man1", "man8"):
        d = os.path.join(top, s)
        if not os.path.isdir(d):
            continue
        for f in os.listdir(d):
            if not f.endswith(".md") or (s, f) not in installed:
                continue
            names.add(f[:-3])
            lines = open(os.path.join(d, f), encoding="utf-8").read().split("\n")
            if "## NAME" in lines:
                for l in lines[lines.index("## NAME") + 1:]:
                    if l.strip():
                        names.update(n.strip() for n in l.split(" - ", 1)[0].split(","))
                        break
    return names


def main():
    img, dirs = sys.argv[1], sys.argv[2:]
    installed = set()                  # (manN, NAME.md) on the image, base or package
    for top in ("/usr/share/man", "/pkg/share/man"):
        for s in ("man1", "man8"):
            installed |= {(s, f) for f in listing(img, top + "/" + s)}
    have = set()
    for d in dirs:
        have |= page_names(d, installed)
    exempt = {f[:-2] for f in os.listdir("os/tests") if f.endswith(".c")}
    for l in open("tests/man/nopage.txt", encoding="utf-8"):
        l = l.split("#", 1)[0].strip()
        if l:
            exempt.add(l)
    missing, n = [], 0
    for d in ("/bin", "/sbin", "/usr/libexec", "/pkg/bin"):
        for c in listing(img, d):
            n += 1
            if c not in have and c not in exempt:
                missing.append(d + "/" + c)
    for m in missing:
        print("FAIL man: %s has no page" % m)
    print("%s man: %d commands on %s, %d without a page" % ("ok  " if not missing else "FAIL", n,
                                                             os.path.basename(img), len(missing)))
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
