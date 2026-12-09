# pkg_links.py - pkg (pkg/pkg.ty): the release's profile: the links in /pkg/bin and /pkg/share.
import os
import sqlite3
import pkg_base as cfg
from pkg_base import PkgError, path, remove_tree, safe


def set_link(target: str, link: str) -> None:
    """link -> target, replaced in one rename (through .pkgtmp, a name
    no package's link can have: their parts never start with a dot)"""
    os.makedirs(os.path.dirname(link), exist_ok=True)
    tmp = os.path.dirname(link) + "/.pkgtmp"
    remove_tree(tmp)
    os.symlink(target, tmp)
    os.rename(tmp, link)


def profile() -> str:
    return "/pkg/profiles/" + cfg.RELEASE


# ---- the profile: links made from the database ----
# The database says which links a release's profile has; sync_links
# makes the profile say the same. Every change records first and links
# after, and pkg boot syncs at every boot, so a crash between the two
# is repaired at the next pkg run or boot.

def walk_links(top: str, rel: str, out: list[str]) -> None:
    for name in sorted(os.listdir(top + rel)):
        p = top + rel + name
        if os.path.islink(p):
            out.append(rel + name)
        elif os.path.isdir(p):
            walk_links(top, rel + name + "/", out)


def wanted_links(con: sqlite3.Connection) -> dict[str, str]:
    """link: its target, for this release's profile"""
    rows: list[tuple[str, str]] = con.execute(
        "SELECT links.link, inst.store FROM links JOIN inst ON links.release = inst.release "
        "AND links.name = inst.name WHERE links.release = ?", (cfg.RELEASE,)).fetchall()
    d: dict[str, str] = {}
    for link, store in rows:
        d[link] = store + "/" + link
    return d


def prune(d: str) -> bool:
    """remove the empty directories under d (and d if it ends up empty)"""
    empty = True
    for name in os.listdir(d):
        p = d + "/" + name
        if os.path.isdir(p) and not os.path.islink(p) and prune(p):
            continue
        empty = False
    if empty:
        os.rmdir(d)
    return empty


def sync_links(con: sqlite3.Connection) -> None:
    for d in ["bin", "share"]:
        os.makedirs(path(profile() + "/" + d), exist_ok=True)
        want = "profiles/" + cfg.RELEASE + "/" + d
        p = path("/pkg/" + d)
        if os.path.islink(p) and os.readlink(p) == want:
            continue
        if os.path.exists(p) and not os.path.islink(p):
            raise PkgError("/pkg/" + d + " is not a link")
        set_link(want, p)
    top = path(profile()) + "/"
    want_l = wanted_links(con)
    have: list[str] = []
    walk_links(top, "", have)
    for l in have:
        if l not in want_l:
            os.remove(top + l)         # a removed package's, or a temporary
    for d in ["bin", "share"]:         # directories that held only those
        for name in os.listdir(top + d):
            p = top + d + "/" + name
            if os.path.isdir(p) and not os.path.islink(p):
                prune(p)
    for l in want_l:
        p = top + l
        if os.path.islink(p) and os.readlink(p) == want_l[l]:
            continue
        if os.path.isdir(p) and not os.path.islink(p):
            raise PkgError(l + " is a directory of other links")
        parts = l.split("/")
        for k in range(1, len(parts)):
            if os.path.islink(top + "/".join(parts[:k])):
                raise PkgError(l + " would go through the link " + "/".join(parts[:k]))
        set_link(want_l[l], p)


def nested(a: str, b: str) -> bool:
    return a == b or a.startswith(b + "/") or b.startswith(a + "/")


def check_links(con: sqlite3.Connection, name: str, links: list[str]) -> None:
    """a link is bin/... or share/..., no part starting with a dot, and
    is not, holds no and sits inside no other link, of this package or
    another"""
    rows: list[tuple[str, str]] = con.execute(
        "SELECT link, name FROM links WHERE release = ? AND name != ?", (cfg.RELEASE, name)).fetchall()
    for i in range(len(links)):
        l = links[i]
        parts = l.split("/")
        ok = safe(l) and len(parts) >= 2 and parts[0] in ["bin", "share"]
        for part in parts:
            if part.startswith("."):
                ok = False
        if not ok:
            raise PkgError(name + ": a bad link " + l)
        for k in range(i + 1, len(links)):
            if nested(l, links[k]):
                raise PkgError(name + ": the links " + l + " and " + links[k] + " overlap")
        for other, owner in rows:
            if nested(l, other):
                raise PkgError(name + ": " + l + " collides with " + other + " of " + owner)


def note_release(con: sqlite3.Connection) -> None:
    """the releases in the order they ran: the last is this one"""
    rows: list[tuple[str, int]] = con.execute(
        "SELECT release, seq FROM boots ORDER BY seq DESC LIMIT 1").fetchall()
    if len(rows) > 0 and rows[0][0] == cfg.RELEASE:
        return
    seq = rows[0][1] + 1 if len(rows) > 0 else 1
    with con:
        con.execute("INSERT OR REPLACE INTO boots VALUES (?, ?)", (cfg.RELEASE, seq))
