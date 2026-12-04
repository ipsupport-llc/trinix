#!/usr/bin/env python3
"""tests/man/shape.py - manual pages in the fixed shape of man(7).

    python3 -I tests/man/shape.py DIR...

DIR is a tree of manN/NAME.md pages: man/ (ours) or out/man (the ports'
pages, converted by man/troff2md.py). Each page must have:

- a first line `# NAME(N)`, NAME its file's name (any case), N its
  directory's section;
- `## NAME` with one line `names - text`, its own name among the names;
- `## SYNOPSIS`, then `## DESCRIPTION`, as the next sections;
- the other standard sections (OPTIONS, EXIT STATUS, ENVIRONMENT, FILES,
  EXAMPLES, STANDARDS, SEE ALSO) in that order where they are; a section
  of another name only after DESCRIPTION, and SEE ALSO the last;
- no other level-1 heading, and a name no longer than TFS allows.

In man/ the references `name(N)` of SEE ALSO must name pages that exist
(in any DIR given, or a page a recipe in pkg/recipes ships). Prints
one line per fault and exits 1 if there was one.
"""
import os
import re
import sys

STANDARD = ["NAME", "SYNOPSIS", "DESCRIPTION", "OPTIONS", "EXIT STATUS", "ENVIRONMENT",
            "FILES", "EXAMPLES", "STANDARDS", "SEE ALSO"]
SECTIONS = "123456789"
TFS_NAME = 23


def pages(top):
    for d in sorted(os.listdir(top)):
        if not re.fullmatch(r"man[1-9]", d):
            continue
        for f in sorted(os.listdir(os.path.join(top, d))):
            if f.endswith(".md"):
                yield os.path.join(top, d, f), d[3], f[:-3]


def headings(lines):
    """(line number, level, text) of the headings outside code"""
    fence = False
    for n, l in enumerate(lines, 1):
        if l.startswith("```"):
            fence = not fence
            continue
        if fence or l.startswith(("    ", "\t")):
            continue
        m = re.match(r"(#{1,6}) (.*)", l)
        if m:
            yield n, len(m.group(1)), m.group(2).strip()


def names_of(path):
    """the names of a page's NAME line"""
    lines = open(path, encoding="utf-8").read().split("\n")
    for k, l in enumerate(lines):
        if l == "## NAME":
            for m in lines[k + 1:]:
                if m.strip():
                    return [n.strip() for n in m.split(" - ", 1)[0].split(",")] if " - " in m else []
    return []


def check(path, sect, name, bad):
    def fault(msg):
        bad.append("%s: %s" % (path, msg))
    if len(name) + 3 > TFS_NAME:
        fault("the file name is longer than TFS's %d characters" % TFS_NAME)
    text = open(path, encoding="utf-8").read()
    lines = text.split("\n")
    if not re.fullmatch(r"# .+\([1-9]\)", lines[0]):
        fault("the first line is not '# NAME(N)'")
        return
    m = re.fullmatch(r"# (.+)\(([1-9])\)", lines[0])
    if m.group(1).lower() != name.lower() or m.group(2) != sect:
        fault("the first line is %r, not %s(%s)" % (lines[0], name.upper(), sect))
    hs = list(headings(lines))
    if [h for h in hs if h[1] == 1][1:]:
        fault("a second level-1 heading at line %d" % [h for h in hs if h[1] == 1][1][0])
    top = [(n, t) for n, lvl, t in hs if lvl == 2]
    if [t for _, t in top[:3]] != ["NAME", "SYNOPSIS", "DESCRIPTION"]:
        fault("the sections do not start NAME, SYNOPSIS, DESCRIPTION: %s" % [t for _, t in top[:3]])
        return
    body = [l for l in lines[top[0][0]:top[1][0] - 1] if l.strip()]
    if len(body) != 1 or " - " not in body[0]:
        fault("NAME is not one line 'names - text'")
    elif name not in [n.strip() for n in body[0].split(" - ", 1)[0].split(",")]:
        fault("NAME's line does not name %s" % name)
    last = 2
    for k, (n, t) in enumerate(top[3:]):
        if t in STANDARD:
            r = STANDARD.index(t)
            if r <= last:
                fault("%s at line %d is out of order (or twice)" % (t, n))
            last = r
        elif last == STANDARD.index("SEE ALSO"):
            fault("%s at line %d comes after SEE ALSO" % (t, n))
    for n, t in top:
        if t.upper() in STANDARD and t not in STANDARD:
            fault("%s at line %d: the standard sections are written in capitals" % (t, n))


def see_also(path, known, bad):
    lines = open(path, encoding="utf-8").read().split("\n")
    try:
        k = lines.index("## SEE ALSO")
    except ValueError:
        return
    for ref in re.findall(r"([A-Za-z0-9_.+\[-]+)\(([1-9])\)", " ".join(lines[k + 1:])):
        if ref not in known:
            bad.append("%s: SEE ALSO names %s(%s), which is no page" % (path, ref[0], ref[1]))


def main():
    dirs = sys.argv[1:] or ["man"]
    bad = []
    known = set()
    found = []
    for top in dirs:
        if not os.path.isdir(top):
            continue
        for path, sect, name in pages(top):
            found.append((top, path, sect, name))
            known.add((name, sect))
            for n in names_of(path):
                known.add((n, sect))
    # what packages ship: share/man/manN/NAME.md in a recipe
    for f in sorted(os.listdir("pkg/recipes")) if os.path.isdir("pkg/recipes") else []:
        for l in open(os.path.join("pkg/recipes", f), encoding="utf-8"):
            m = re.match(r"\s*file\s*=\s*share/man/man([1-9])/(\S+)\.md\s+(\S+)", l)
            if m:
                known.add((m.group(2), m.group(1)))
    for top, path, sect, name in found:
        check(path, sect, name, bad)
        if os.path.normpath(top) == "man":
            see_also(path, known, bad)
    for b in bad:
        print("FAIL man shape: " + b)
    print("%s man shape: %d pages in %s" % ("ok  " if not bad else "FAIL", len(found), " ".join(dirs)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
