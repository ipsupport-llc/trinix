#!/usr/bin/env python3
"""man/troff2md.py - the upstream ports' troff pages as trinix pages.

    python3 man/troff2md.py OUTDIR PAGE...

Each PAGE (a -man or mdoc page, such as ports/bzip2/bzip2.1) becomes
OUTDIR/manS/NAME.md in the fixed shape of man(7): `# NAME(S)`, `## NAME`
with one "names - text" line, SYNOPSIS, DESCRIPTION, then the other
sections, the standard ones in their order (an upstream section of
another name stays, after DESCRIPTION; SEE ALSO comes last).

PAGE.trinix.md beside the page, if there is one, adds trinix's part:
its `## SECTION`s are appended to the page's sections of that name or
added; a first line `names: a, b, c` replaces the names of the NAME
line (pdpmake is also make). Every converted page needs one with a
STANDARDS section that says where the page comes from, its license,
and what trinix's build leaves out.

Only the requests these pages use are known (the -man macros, a subset
of mdoc, tbl tables, .ds strings, .de macros without arguments); the others are
dropped. An escape without its closing `]` or `'` takes the rest of
the line. The page's name and section (from .TH or .Dt) must be plain
(letters, digits, `.`, `_`, `+`, `-`; not `.` or `..`), or the page is
refused: they name the file written under OUTDIR. It runs on the host
at build time (make buildworld).
"""
import os
import re
import sys

STANDARD = ["NAME", "SYNOPSIS", "DESCRIPTION", "OPTIONS", "EXIT STATUS", "ENVIRONMENT",
            "FILES", "EXAMPLES", "STANDARDS", "SEE ALSO"]
RENAME = {"FORMAT": "SYNOPSIS", "SYNTAX": "SYNOPSIS", "COMMAND-LINE OPTIONS": "OPTIONS",
          "ENVIRONMENT VARIABLES": "ENVIRONMENT", "EXAMPLE": "EXAMPLES",
          "CONFORMING TO": "STANDARDS", "RETURN VALUES": "EXIT STATUS"}
CHARS = {"em": "—", "en": "–", "bu": "•", "oq": "'", "cq": "'", "dq": '"',
         "lq": '"', "rq": '"', "aq": "'", "rs": "\\", "co": "(c)", "hy": "-", "mi": "-",
         "ga": "`", "ti": "~", "ha": "^", "Fo": "<<", "Fc": ">>", "<=": "<=", ">=": ">=",
         "->": "->", "<-": "<-", "mu": "x", "de": "°", "tm": "(tm)", "rg": "(R)",
         "sq": "'", "at": "@", "sh": "#", "Q": '"', "U": '"', "R": "(R)"}
MD_SPECIAL = re.compile(r"([\\`*_|])")

B, I, R = "B", "I", "R"


def unquote(args):
    """a request's arguments, as troff splits them (quotes group)"""
    out, cur, q, had = [], "", False, False
    i = 0
    while i < len(args):
        c = args[i]
        if c == '"':
            if q and i + 1 < len(args) and args[i + 1] == '"':
                cur += '"'
                i += 2
                continue
            q = not q
            had = True
        elif c in " \t" and not q:
            if cur or had:
                out.append(cur)
            cur, had = "", False
        elif c == "\\" and i + 1 < len(args):
            cur += args[i:i + 2]
            i += 2
            continue
        else:
            cur += c
        i += 1
    if cur or had:
        out.append(cur)
    return out


def escape_text(s):
    return MD_SPECIAL.sub(r"\\\1", s)


def close(s, ch, i):
    """where ch closes an escape that starts at i: its index, or the end
    of s when it is missing (the escape takes the rest of the line)"""
    j = s.find(ch, i)
    return len(s) if j < 0 else j


def inline(s, font=R):
    """troff text with its escapes: Markdown with **bold** and *emphasis*,
    the font at the end (troff's font carries over lines)"""
    segs = []                                   # (font, text)
    prev = font
    i = 0
    buf = ""

    def flush():
        nonlocal buf
        if buf:
            segs.append((font, buf))
        buf = ""
    while i < len(s):
        c = s[i]
        if c != "\\" or i + 1 == len(s):
            buf += c
            i += 1
            continue
        e = s[i + 1]
        i += 2
        if e == "f":
            name = s[i] if i < len(s) else "R"
            i += 1
            if name == "(":
                name = s[i:i + 2]
                i += 2
            elif name == "[":
                j = close(s, "]", i)
                name, i = s[i:j], j + 1
            flush()
            new = {"B": B, "I": I, "R": R, "P": prev, "1": R, "2": I, "3": B, "CW": R, "CR": R,
                   "BI": B, "CB": B, "": prev}.get(name, R)
            prev, font = font, new
        elif e == "(":
            buf += CHARS.get(s[i:i + 2], "")
            i += 2
        elif e == "[":
            j = close(s, "]", i)
            buf += CHARS.get(s[i:j], "")
            i = j + 1
        elif e == "*":
            if s[i:i + 1] == "(":
                buf += CHARS.get(s[i + 1:i + 3], "")
                i += 3
            elif s[i:i + 1] == "[":
                j = close(s, "]", i)
                buf += CHARS.get(s[i + 1:j], "")
                i = j + 1
            else:
                buf += CHARS.get(s[i:i + 1], "")
                i += 1
        elif e in "-e\\":
            buf += {"-": "-", "e": "\\", "\\": "\\"}[e]
        elif e in " 0~":
            buf += " "
        elif e in "&|^%:cdu":
            pass
        elif e == "s":                          # \s+1, \s-1, \s0: sizes
            m = re.match(r"[+-]?\d", s[i:])
            i += len(m.group(0)) if m else 0
        elif e == '"':
            break
        elif e in "'`":
            buf += "'" if e == "'" else "`"
        elif e == "N" and s[i:i + 1] == "'":    # \N'n': a character by number
            j = close(s, "'", i + 1)
            try:
                buf += chr(int(s[i + 1:j]))
            except ValueError:
                pass
            i = j + 1
        elif e in "hvwkoz" and s[i:i + 1] == "'":   # motions and widths
            i = close(s, "'", i + 1) + 1
        else:
            buf += e
    flush()
    return segs, font


def md(segs):
    """segments as Markdown: bold and emphasis around the words only"""
    out = ""
    for font, text in segs:
        t = escape_text(text)
        if font == R or not text.strip():
            out += t
            continue
        lead = t[:len(t) - len(t.lstrip())]
        trail = t[len(t.rstrip()):]
        mark = "**" if font == B else "*"
        out += lead + mark + t.strip() + mark + trail
    return out


def plain(segs):
    return "".join(t for _, t in segs)


class Page:
    def __init__(self):
        self.title = ""
        self.section = ""
        self.sections = []              # [title, [blocks]]
        self.para = []                  # the words of the paragraph being filled
        self.font = R
        self.item = None                # a list item's tag (a .TP/.IP)
        self.tag_next = False           # .TP: the next text line is the tag
        self.nofill = None              # lines of a .nf block
        self.table = None

    def blocks(self):
        if not self.sections:
            self.sections.append(["DESCRIPTION", []])
        return self.sections[-1][1]

    def end_para(self):
        text = " ".join(w for w in self.para if w).strip()
        text = re.sub(r"\s+", " ", text)
        self.para = []
        if self.item is not None:
            tag = self.item.strip()
            self.item = None
            if tag in ("•", "-", "*", "\\-", "o") or not tag:
                if text:
                    self.blocks().append("- " + text if tag else text)
                return
            self.blocks().append("- " + tag + (": " + text if text else ""))
            return
        if text:
            if re.match(r"([#>+-]|\d+\.)(\s|$)", text):
                text = "\\" + text
            self.blocks().append(text)

    def text(self, s):
        segs, self.font = inline(s, self.font)
        t = md(segs)
        if self.tag_next:
            self.tag_next = False
            self.item = t
            return
        self.para.append(t)

    def heading(self, title, level):
        self.end_para()
        title = plain(inline(title)[0]).strip()
        if level == 2:
            up = title.upper()
            # A separate SYNTAX section can describe a language in depth.
            if up != "SYNTAX" or not any(t == "SYNOPSIS" for t, _ in self.sections):
                up = RENAME.get(up, up)
            self.sections.append([up if up in STANDARD else title, []])
        else:
            self.blocks().append("### " + title)

    def code(self, lines):
        self.end_para()
        if lines:
            self.blocks().append("\n".join("    " + l for l in lines))


def fonts_of(req):
    return {"B": [B], "I": [I], "SB": [B], "SM": [R], "BR": [B, R], "RB": [R, B], "BI": [B, I],
            "IB": [I, B], "IR": [I, R], "RI": [R, I]}.get(req)


def alternate(req, args):
    """.BR a b c: the words in alternating fonts, as Markdown"""
    fs = fonts_of(req)
    if len(fs) == 1:                            # .B a b: one font, the words spaced
        return md(inline(" ".join(args), fs[0])[0]) + " "
    out = ""
    for k, a in enumerate(args):
        segs, _ = inline(a, fs[k % len(fs)])
        out += md(segs)
    return out + (" " if len(fs) == 1 else "")


def table(lines):
    """tbl's lines (options; formats.; rows) as a Markdown table"""
    tab = "\t"
    k = 0
    if lines and lines[0].rstrip().endswith(";"):
        m = re.search(r"tab\s*\((.)\)", lines[0])
        if m:
            tab = m.group(1)
        k = 1
    while k < len(lines) and not lines[k].rstrip().endswith("."):
        k += 1
    k += 1
    rows, cur, inblock, block = [], None, False, []
    for line in lines[k:]:
        if line.startswith(".T&"):
            continue
        if inblock:
            if line.startswith("T}"):
                inblock = False
                cur.append(" ".join(block))
                rest = line[2:]
                if rest.startswith(tab):
                    rest = rest[1:]
                    cells = rest.split(tab) if rest else []
                    if cells and cells[-1] == "T{":
                        cur.extend(md(inline(c)[0]) for c in cells[:-1])
                        inblock, block = True, []
                        continue
                    cur.extend(md(inline(c)[0]) for c in cells)
                rows.append(cur)
                cur = None
            elif line.startswith("."):
                continue
            else:
                block.append(md(inline(line)[0]))
            continue
        if line.strip() in ("_", "=") or line.startswith("."):
            continue
        cells = line.split(tab)
        cur = cur or []
        for n, cell in enumerate(cells):
            if cell == "T{" and n == len(cells) - 1:
                inblock, block = True, []
                break
            cur.append(md(inline(cell)[0]))
        if not inblock:
            rows.append(cur)
            cur = None
    width = max((len(r) for r in rows), default=0)
    out = []
    for n, r in enumerate(rows):
        r = [c.strip() for c in r] + [""] * (width - len(r))
        out.append("| " + " | ".join(r) + " |")
        if n == 0:
            out.append("|" + "---|" * width)
    return "\n".join(out)


MDOC_INLINE = {"Fl": "flag", "Ar": I, "Cm": B, "Pa": I, "Ev": B, "Dv": B, "Em": I, "Sy": B,
               "Li": R, "Ic": B, "Va": I, "Nm": "name", "Ql": "quote", "Dq": "dquote",
               "Pq": "paren", "Op": "opt", "Xr": "xref", "Lk": R, "An": R, "Po": "(", "Pc": ")",
               "No": R, "Ns": "ns", "Sq": "quote", "Aq": "angle", "Mt": R, "Ux": "UNIX"}


def mdoc_line(words, page):
    """an mdoc line of macros and words as Markdown"""
    out = ""
    nospace = False
    k = 0
    stack = []

    def add(t):
        nonlocal out, nospace
        if out and not nospace and t and t[0] not in ".,;:)]" and not out.endswith(("(", "[")):
            out += " "
        out += t
        nospace = False
    while k < len(words):
        w = words[k]
        kind = MDOC_INLINE.get(w)
        if kind is None:
            add(md(inline(w)[0]))
            k += 1
            continue
        k += 1
        if kind == "ns":
            nospace = True
            continue
        if kind in ("(", ")", "UNIX"):
            add(kind)
            if kind == "(":
                nospace = True
            continue
        if kind == "name":
            if k < len(words) and words[k] not in MDOC_INLINE and words[k] not in ".,;:)":
                page.mdoc_name = page.mdoc_name or words[k]
                add("**" + escape_text(words[k]) + "**")
                k += 1
            else:
                add("**" + escape_text(page.mdoc_name) + "**")
            continue
        if kind == "xref":
            if k + 1 < len(words):
                add(escape_text(words[k]) + "(" + words[k + 1] + ")")
                k += 2
            continue
        if kind in ("opt", "quote", "dquote", "paren", "angle"):
            o, c = {"opt": ("[", "]"), "quote": ("'", "'"), "dquote": ('"', '"'), "paren": ("(", ")"),
                    "angle": ("<", ">")}[kind]
            rest, trail = words[k:], []
            while rest and rest[-1] in (".", ",", ";", ":"):
                trail.insert(0, rest.pop())
            add(o)
            nospace = True
            inner = mdoc_line(rest, page)
            out += inner + c
            for t in trail:
                add(t)
            return out
        while k < len(words) and words[k] not in MDOC_INLINE:
            a = words[k]
            k += 1
            if a in (".", ",", ";", ":", ")"):
                out += a
                continue
            if kind == "flag":
                add("**-" + escape_text(a) + "**")
            elif kind == R:
                add(escape_text(a))
            else:
                mark = "**" if kind == B else "*"
                add(mark + escape_text(a) + mark)
            break
        else:
            if kind == "flag":
                add("**-**")
    return out


def convert(path):
    lines = open(path, encoding="utf-8", errors="replace").read().split("\n")
    page = Page()
    page.mdoc_name = ""
    macros = {}
    strings = {}
    string_ref = re.compile(r"\\\\|\\\*(?:\((..)|\[([^]]+)\]|(.))")
    lists = []                                  # mdoc: the open .Bl kinds
    i = 0
    pending = []                                # lines from expanded macros
    while i < len(lines) or pending:
        if pending:
            line = pending.pop(0)
        else:
            line = lines[i]
            i += 1
        if strings:
            line = string_ref.sub(
                lambda m: strings.get(m[1] or m[2] or m[3], m[0]), line)
        if page.table is not None:
            if line.startswith(".TE"):
                page.end_para()
                page.blocks().append(table(page.table))
                page.table = None
            else:
                page.table.append(line)
            continue
        if page.nofill is not None and not (
            line.startswith((".fi", ".EE", ".Ed")) or (line.startswith(".") and line[1:] in macros)
        ):
            if line.startswith((".", "'")):
                req = line[1:].split()
                if req and req[0] in ("br", "sp", "in", "ft", "PP", "ta", "Pp"):
                    continue
                if req and req[0] in ("B", "I", "BR", "RB", "IR", "RI", "BI", "IB"):
                    page.nofill.append(plain(inline(" ".join(unquote(" ".join(req[1:]))))[0]))
                    continue
                if req and req[0] in MDOC_INLINE:
                    page.nofill.append(re.sub(r"[*\\]", "", mdoc_line(unquote(line[1:]), page)))
                    continue
                if not line[1:].strip() or line.startswith('.\\"'):
                    continue
            page.nofill.append(plain(inline(line)[0]).rstrip())
            continue
        if not line.startswith((".", "'")):
            if not line.strip():
                page.end_para()
                continue
            page.text(line)
            continue
        body = line[1:].lstrip()
        if body.startswith('\\"') or not body:
            continue
        m = re.match(r"(\S+)\s*(.*)", body)
        req, rest = m.group(1), m.group(2)
        if req in macros:
            pending = macros[req] + pending
            continue
        args = unquote(rest)
        if req == "ds" and args:
            strings[args[0]] = rest[len(args[0]):].lstrip().removeprefix('"')
        elif req in ("if", "ie") and len(args) >= 2 and args[0] == "n" and args[1].startswith("."):
            pending.insert(0, rest.split(None, 1)[1])
        elif req == "de":
            name, body_lines = args[0], []
            while i < len(lines) and not lines[i].startswith(".."):
                body_lines.append(lines[i])
                i += 1
            i += 1
            macros[name] = body_lines
        elif req in ("TH", "Dt"):
            page.title = args[0] if args else ""
            page.section = args[1] if len(args) > 1 else "1"
        elif req in ("SH", "Sh"):
            page.heading(" ".join(args), 2)
        elif req in ("SS", "Ss"):
            page.heading(" ".join(args), 3)
        elif req in ("PP", "LP", "P", "sp", "Pp", "HP", "br"):
            page.end_para()
        elif req == "TP":
            page.end_para()
            page.tag_next = True
            page.item = ""
        elif req == "IP":
            page.end_para()
            page.item = md(inline(args[0])[0]) if args else ""
        elif fonts_of(req):
            page.para.append(alternate(req, args).rstrip() if req not in ("B", "I", "SB", "SM")
                             else alternate(req, args).rstrip())
            if page.tag_next:
                page.tag_next = False
                page.item = page.para.pop()
        elif req in ("nf", "EX", "Bd"):
            page.end_para()
            page.nofill = []
        elif req in ("fi", "EE", "Ed"):
            page.code(page.nofill or [])
            page.nofill = None
        elif req == "TS":
            page.end_para()
            page.table = []
        elif req == "Nd":
            page.para.append("- " + md(inline(" ".join(args))[0]))
        elif req == "Bl":
            page.end_para()
            lists.append(args[0] if args else "-tag")
        elif req == "El":
            page.end_para()
            if lists:
                lists.pop()
        elif req == "It":
            page.end_para()
            kind = lists[-1] if lists else "-tag"
            if kind in ("-bullet", "-dash", "-hyphen", "-item", "-enum"):
                page.item = "•"
            else:
                page.item = mdoc_line(args, page)
        elif req == "Dl":
            page.code([re.sub(r"[*\\]", "", mdoc_line(args, page))])
        elif req in MDOC_INLINE or req in ("Os", "Dd", "Xc", "Xo"):
            if req in ("Os", "Dd", "Xc", "Xo"):
                continue
            t = mdoc_line([req] + args, page)
            if req == "Nm" and page.sections and page.sections[-1][0] == "SYNOPSIS":
                page.end_para()
            page.para.append(t)
        # anything else (.RS .RE .PD .ta .ll .in .ne .rm .PU .ft ...) is dropped
    page.end_para()
    return page


def name_line(page):
    """the NAME section's text as one "names - text" line"""
    for title, blocks in page.sections:
        if title != "NAME":
            continue
        text = " ".join(blocks)
        text = re.sub(r"\*\*|(?<!\\)\*", "", text).replace("\\", "")
        parts = re.split(r"\s+(?:-|–|—)\s+", text)
        names, desc = [], ""
        for k, p in enumerate(parts[:-1]):
            words = p.split()
            if k == 0:
                chunk = p
            else:                                   # "...text bzcat": the last word is a name
                chunk = words[-1] if words else ""
            for n in re.split(r"[,\s]+", chunk):
                if n and n not in names:
                    names.append(n)
            if k == 0:
                desc = parts[1]
                if len(parts) > 2:
                    desc = " ".join(desc.split()[:-1])
        return names, desc.strip()
    return [], ""


def write(page, path, outdir):
    notes = {}
    order = []
    names, desc = name_line(page)
    side = path + ".trinix.md"
    if os.path.exists(side):
        cur = None
        for line in open(side, encoding="utf-8").read().split("\n"):
            m = re.match(r"names:\s*(.*)", line)
            if cur is None and m:
                names = [n.strip() for n in m.group(1).split(",") if n.strip()]
                continue
            if line.startswith("## "):
                cur = line[3:].strip()
                order.append(cur)
                notes[cur] = []
                continue
            if cur is not None:
                notes[cur].append(line)
    name = (page.title or os.path.basename(path).rsplit(".", 1)[0]).lower()
    sect = page.section or path.rsplit(".", 1)[1]
    for what, v in (("name", name), ("section", sect)):
        if not re.fullmatch(r"[A-Za-z0-9._+-]+", v) or v in (".", ".."):
            sys.exit("troff2md: %s: the page's %s %r is no plain file name" % (path, what, v))
    secs = [[t, "\n\n".join(b)] for t, b in page.sections if t != "NAME"]
    for t in order:
        text = "\n".join(notes[t]).strip()
        for s in secs:
            if s[0] == t:
                s[1] = (s[1] + "\n\n" + text).strip()
                break
        else:
            secs.append([t, text])
    # the standard sections in their order; another keeps its place after
    # the standard one before it (and comes before SEE ALSO)
    rank, last = [], 2
    for k, (t, _) in enumerate(secs):
        if t in STANDARD:
            r = STANDARD.index(t)
            last = r
        else:
            r = min(max(last, STANDARD.index("DESCRIPTION")), STANDARD.index("STANDARDS"))
        rank.append((r, 0 if t in STANDARD else 1, k))
    secs = [secs[k] for _, _, k in sorted(rank)]
    out = ["# %s(%s)" % (name.upper(), sect), "", "## NAME", "", "%s - %s" % (", ".join(names), desc)]
    for t, text in secs:
        out += ["", "## " + t, "", text.strip()]
    d = os.path.join(outdir, "man" + sect)
    dest = os.path.join(d, name + ".md")
    if os.path.dirname(os.path.realpath(dest)) != os.path.realpath(d) or \
            os.path.dirname(os.path.realpath(d)) != os.path.realpath(outdir):
        sys.exit("troff2md: %s: %s is not in %s" % (path, dest, outdir))
    os.makedirs(d, exist_ok=True)
    with open(dest + ".tmp", "w", encoding="utf-8") as f:
        f.write(re.sub(r"\n{3,}", "\n\n", "\n".join(out)).rstrip() + "\n")
    os.rename(dest + ".tmp", dest)
    return dest


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: troff2md.py OUTDIR PAGE...")
    for p in sys.argv[2:]:
        if not os.path.exists(p + ".trinix.md"):
            sys.exit("troff2md: %s has no %s.trinix.md (its STANDARDS: source, license, what trinix leaves out)" % (p, p))
        write(convert(p), p, sys.argv[1])


if __name__ == "__main__":
    main()
