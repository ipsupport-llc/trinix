"""pkg/mirrorpage.py - the front page of a mirror (OUT/index.html):
every release and machine the mirror has, their packages, and how the
indexes are signed, in the look of trinixos.com. mkmirror.py writes it
after the indexes; it is made only from what is in the tree (no dates),
so the same mirror gives the same page."""
import html
import os

STYLE = """
:root {
  --bg: #1c1917; --bg-elev: #292524; --fg: #e7e5e4; --fg-soft: #d6d3d1;
  --muted: #a8a29e; --rule: #44403c; --accent: #a5b4fc; --plus: #22d3ee; --minus: #e879f9;
  --font-sans: "Inter", ui-sans-serif, system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
  --font-display: "Inter Tight", var(--font-sans);
  --font-mono: ui-monospace, SFMono-Regular, "JetBrains Mono", Menlo, monospace;
  --gutter: clamp(1rem, 4vw, 2.5rem);
}
@media (prefers-color-scheme: light) {
  :root { --bg: #fafaf9; --bg-elev: #ffffff; --fg: #44403c; --fg-soft: #57534e;
          --muted: #78716c; --rule: #e7e5e4; --accent: #4f46e5; --plus: #0891b2; --minus: #c026d3; }
}
* { box-sizing: border-box; }
body { margin: 0; background: var(--bg); color: var(--fg); font: 16px/1.6 var(--font-sans);
       -webkit-font-smoothing: antialiased; }
main { max-width: 68rem; margin: 0 auto; padding: 3rem var(--gutter) 4rem; }
header { display: flex; gap: 1.5rem; align-items: center; flex-wrap: wrap; margin-bottom: 2.5rem; }
.logo { font: 700 11px/1.15 var(--font-mono); white-space: pre; margin: 0; }
.logo .p { color: var(--plus); } .logo .m { color: var(--minus); } .logo .z { color: var(--muted); opacity: .55; }
h1 { font: 700 clamp(1.8rem, 5vw, 2.6rem)/1.1 var(--font-display); margin: 0 0 .4rem; letter-spacing: -.02em; }
h1 a { color: inherit; text-decoration: none; }
.lead { color: var(--fg-soft); margin: 0; max-width: 46ch; }
h2 { font: 600 1.35rem/1.2 var(--font-display); margin: 3rem 0 1rem; }
h3 { font: 600 1rem/1.2 var(--font-mono); margin: 2rem 0 .6rem; color: var(--fg-soft); }
h3 .meta { color: var(--muted); font-weight: 400; margin-left: .6rem; }
a { color: var(--accent); }
code, .mono { font-family: var(--font-mono); font-size: .9em; }
pre.cmd { background: var(--bg-elev); border: 1px solid var(--rule); border-radius: 8px;
          padding: .9rem 1.1rem; overflow-x: auto; font: .9rem/1.5 var(--font-mono); margin: 1rem 0; }
.wrap { overflow-x: auto; border: 1px solid var(--rule); border-radius: 8px; background: var(--bg-elev); }
table { border-collapse: collapse; width: 100%; font-size: .93rem; }
th, td { text-align: left; padding: .55rem .9rem; border-bottom: 1px solid var(--rule); vertical-align: top; }
tr:last-child td { border-bottom: 0; }
th { font-weight: 600; color: var(--muted); font-size: .8rem; text-transform: uppercase; letter-spacing: .05em; }
td.name { font: 600 .95rem var(--font-mono); white-space: nowrap; }
td.num { text-align: right; white-space: nowrap; font-variant-numeric: tabular-nums; color: var(--fg-soft); }
td.dim, .dim { color: var(--muted); }
footer { margin-top: 3.5rem; padding-top: 1.5rem; border-top: 1px solid var(--rule); color: var(--muted); font-size: .9rem; }
.key { word-break: break-all; }
td.name .v { display: none; font: 400 .8rem var(--font-mono); color: var(--muted); }
@media (max-width: 640px) {
  .opt { display: none; }
  td.name .v { display: block; }
  th, td { padding: .5rem .6rem; }
}
"""


def logo(rows=8):
    """Pascal's triangle mod 3 in balanced trits, the boot logo's figure"""
    lines, row = [], [1]
    for n in range(rows):
        cells = []
        for v in row:
            t = v % 3
            cells.append('<span class="p">+</span>' if t == 1 else
                         '<span class="m">-</span>' if t == 2 else '<span class="z">0</span>')
        lines.append(" " * (rows - 1 - n) + " ".join(cells))
        row = [1] + [row[i] + row[i + 1] for i in range(len(row) - 1)] + [1]
    return '<pre class="logo" aria-hidden="true">' + "\n".join(lines) + "</pre>"


def parse(text):
    head, pkgs, cur = {}, [], None
    for line in text.split("\n"):
        k, _, v = line.partition(" ")
        if k == "package":
            cur = {"package": v}
        elif k == "end" and cur is not None:
            pkgs.append(cur)
            cur = None
        elif cur is not None:
            cur[k] = v
        elif k:
            head[k] = v
    return head, pkgs


def size(n):
    n = int(n)
    return f"{n / 1048576:.1f} MiB" if n >= 1048576 else f"{(n + 1023) // 1024} KiB"


def relkey(r):
    return [int(p) if p.isdigit() else 0 for p in r.split(".")]


def write(out, pubkey):
    e = html.escape
    rels = os.path.join(out, "releases")
    releases = sorted(os.listdir(rels), key=relkey, reverse=True) if os.path.isdir(rels) else []
    body = []
    for r in releases:
        body.append(f'<h2 id="r{e(r)}">Release {e(r)}</h2>')
        for m in sorted(os.listdir(os.path.join(rels, r))):
            ipath = os.path.join(rels, r, m, "index")
            if not os.path.exists(ipath):
                continue
            head, pkgs = parse(open(ipath, encoding="utf-8").read())
            base = e(f"releases/{r}/{m}/")
            body.append(f'<h3>{e(m)}<span class="meta">serial {e(head.get("serial", "?"))} · '
                        f'<a href="{base}index">index</a> · <a href="{base}index.sig">signature</a></span></h3>')
            bpath = os.path.join(rels, r, m, "base")
            if os.path.exists(bpath):       # the base set sysupdate installs (mkbase.py)
                b, _ = parse(open(bpath, encoding="utf-8").read())
                h, n = (b.get("file", "") + " 0").split()[:2]
                body.append(f'<p>The base: trinix {e(b.get("version", "?"))} ({e(b.get("codename", "?"))}), '
                            f'<a href="files/{e(h)}.tbase" title="{e(h)}">{size(n)}</a> · serial '
                            f'{e(b.get("serial", "?"))} · <a href="{base}base">index</a> · '
                            f'<a href="{base}base.sig">signature</a> · <code>sysupdate</code></p>')
            rows = []
            for p in pkgs:
                h, n = (p.get("file", "") + " 0").split()[:2]
                deps = p.get("depends", "").strip()
                rows.append(
                    f'<tr><td class="name">{e(p["package"])}<span class="v">{e(p.get("version", ""))}</span></td>'
                    f'<td class="mono opt">{e(p.get("version", ""))}</td>'
                    f'<td>{e(p.get("summary", ""))}'
                    + (f'<br><span class="dim">needs {e(deps)}</span>' if deps else "") +
                    f'</td><td class="opt dim">{e(p.get("license", ""))}</td>'
                    f'<td class="num"><a href="files/{e(h)}.tpk" title="{e(h)}">{size(n)}</a></td>'
                    f'<td class="num opt">{size(p.get("size", "0"))}</td></tr>')
            body.append('<div class="wrap"><table><thead><tr><th>package</th><th class="opt">version</th><th>what</th>'
                        '<th class="opt">license</th><th class="num">file</th><th class="num opt">installed</th>'
                        '</tr></thead><tbody>' + "".join(rows) + "</tbody></table></div>")
    if not releases:
        body.append("<p>No releases yet.</p>")
    page = f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>trinix mirror</title>
<meta name="description" content="Packages for trinix, the balanced-ternary Unix: signed indexes per release and machine.">
<link rel="preconnect" href="https://fonts.googleapis.com">
<link rel="stylesheet" href="https://fonts.googleapis.com/css2?family=Inter+Tight:wght@600;700&family=Inter:wght@400;600&display=swap">
<style>{STYLE}</style>
</head>
<body>
<main>
<header>
{logo()}
<div>
<h1><a href="https://trinixos.com/">trinix</a> mirror</h1>
<p class="lead">Packages for trinix, built against each release of the base, for each machine.
Every index is signed; every file is named by its hash.</p>
</div>
</header>
<pre class="cmd">pkg update
pkg search
pkg install fortune
sysupdate</pre>
{"".join(body)}
<footer>
<p>pkg checks each index against the keys in <code>/usr/share/pkg/keys</code> (Ed25519), each file
against the hash in the index (SHA-256 in base 27), and refuses an index older than the one it has.
How packages are built and published: <code>docs/PKG.md</code>.</p>
<p>Signing key: <span class="mono key">{e(pubkey)}</span></p>
</footer>
</main>
</body>
</html>
"""
    tmp = os.path.join(out, f".index.html.{os.getpid()}")
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(page)
    os.rename(tmp, os.path.join(out, "index.html"))
