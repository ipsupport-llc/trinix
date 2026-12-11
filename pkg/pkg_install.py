# pkg_install.py - pkg (pkg/pkg.ty): install, remove, autoremove, upgrade and gc.
import os
import sqlite3
import pkg_base as cfg
from pkg_base import PkgError, db, path, remove_tree, say
from pkg_fetch import fetch_package, first_manifest, manifest_of, unpack, untar_stream
from pkg_index import avail, installed, need_index
from pkg_links import check_links, note_release, sync_links


def install_one(con: sqlite3.Connection, name: str, auto: int,
                a: dict[str, tuple[str, str, str, str, str, int, int]]) -> None:
    version, summary, lic, depends, h, size, isize = a[name]
    gz = fetch_package(name, h, size, version)
    cache = gz[:-3]                    # the download's cache files: cache.gz, cache(.tar), .man, .mem
    store = "/pkg/store/" + name + "/" + version + "-" + h[:8]
    tmp = path("/pkg/store/" + name + "/.new-" + h[:8])
    try:
        tar = unpack(name, gz)
        manfile = first_manifest(name, tar, cache)
        want, links = manifest_of(name, version, manfile)
        check_links(con, name, links)
        remove_tree(tmp)
        # A staged tree can contain a setuid file. Keep it private until all
        # files have been verified, and create the store parent without write access.
        os.makedirs(os.path.dirname(tmp), mode=0o755, exist_ok=True)
        os.mkdir(tmp, 0o700)
        untar_stream(name, tar, cache, tmp, want)
    finally:
        for f in [gz, cache, cache + ".tar", cache + ".man", cache + ".mem"]:
            if os.path.exists(f):
                os.remove(f)
    for p in want:
        mode, fh, fsize = want[p]
        dest = tmp + "/" + p
        # A host staging tree is copied to the image with root ownership.
        if mode == 2541 and cfg.ROOT == "" and os.stat(dest).st_uid != 0:
            raise PkgError(name + ": setuid installation requires root")
        os.chmod(dest, mode)
    os.chmod(tmp, 0o755)
    old = installed(con, cfg.RELEASE)
    remove_tree(path(store))           # a leftover no record names (a crash)
    os.rename(tmp, path(store))
    keep_auto = auto
    if name in old and old[name][3] == 0:
        keep_auto = 0                  # asked for once: stays asked for
    with con:                          # the record first, the links after
        con.execute("DELETE FROM links WHERE release = ? AND name = ?", (cfg.RELEASE, name))
        for l in links:
            con.execute("INSERT INTO links VALUES (?, ?, ?)", (cfg.RELEASE, l, name))
        con.execute("INSERT OR REPLACE INTO inst VALUES (?, ?, ?, ?, ?, ?, ?)",
                    (cfg.RELEASE, name, version, h, store, keep_auto, depends))
    sync_links(con)
    if name in old and old[name][2] != store:
        drop_store(con, old[name][2])
    say("installed " + name + " " + version)


def drop_store(con: sqlite3.Connection, store: str) -> None:
    """remove a store directory that no release's package uses any more"""
    used: list[tuple[int]] = con.execute("SELECT count(*) FROM inst WHERE store = ?", (store,)).fetchall()
    if used[0][0] == 0:
        remove_tree(path(store))
        top = os.path.dirname(path(store))       # /pkg/store/NAME, once empty
        if os.path.isdir(top) and len(os.listdir(top)) == 0:
            os.rmdir(top)


def resolve(name: str, a: dict[str, tuple[str, str, str, str, str, int, int]], order: list[str],
            busy: set[str]) -> None:
    if name in order:
        return
    if name in busy:
        raise PkgError("a dependency loop through " + name)
    if name not in a:
        raise PkgError("no package " + name + " in " + cfg.RELEASE + "/" + cfg.MACHINE)
    busy.add(name)
    for d in a[name][3].split():
        resolve(d, a, order, busy)
    order.append(name)


def install_names(names: list[str], asked: list[str]) -> None:
    """names with their dependencies; those in asked are marked as asked for"""
    con = db()
    note_release(con)
    a = avail(con)
    need_index(a)
    inst = installed(con, cfg.RELEASE)
    order: list[str] = []
    for n in names:
        resolve(n, a, order, set())
    for n in order:
        is_asked = n in asked
        if n in inst and inst[n][1] == a[n][4]:
            if is_asked and inst[n][3] == 1:
                with con:
                    con.execute("UPDATE inst SET auto = 0 WHERE release = ? AND name = ?", (cfg.RELEASE, n))
            if is_asked:
                say(n + " " + inst[n][0] + " is installed")
            continue
        install_one(con, n, 0 if is_asked else 1, a)
    con.close()


def cmd_install(names: list[str]) -> None:
    install_names(names, names)


# ---- removing ----

def cmd_remove(names: list[str]) -> None:
    con = db()
    inst = installed(con, cfg.RELEASE)
    for n in names:
        if n not in inst:
            raise PkgError(n + " is not installed")
    for other in inst:                 # what the installed packages were built to need
        if other in names:
            continue
        for d in inst[other][4].split():
            if d in names:
                raise PkgError(other + " needs " + d + ": remove it too, or keep " + d)
    with con:                          # all of them or none
        for n in names:
            con.execute("DELETE FROM links WHERE release = ? AND name = ?", (cfg.RELEASE, n))
            con.execute("DELETE FROM inst WHERE release = ? AND name = ?", (cfg.RELEASE, n))
    sync_links(con)
    for n in names:
        drop_store(con, inst[n][2])
        say("removed " + n + " " + inst[n][0])
    con.close()


def cmd_autoremove() -> None:
    while True:
        con = db()
        inst = installed(con, cfg.RELEASE)
        con.close()
        needed: set[str] = set()
        for n in inst:
            for d in inst[n][4].split():
                needed.add(d)
        gone: list[str] = []
        for n in inst:
            if inst[n][3] == 1 and n not in needed:
                gone.append(n)
        if len(gone) == 0:
            break
        cmd_remove(gone)


# ---- upgrading, and moving to a new release ----

def cmd_upgrade() -> None:
    """newer versions of what is installed; on a release not yet
    migrated, also what was asked for under the release that ran
    before it (boots), until all of that is in"""
    con = db()
    note_release(con)
    a = avail(con)
    need_index(a)
    inst = installed(con, cfg.RELEASE)
    names: list[str] = []
    asked: list[str] = []
    for n in inst:
        if n in a and a[n][4] != inst[n][1]:
            names.append(n)
            if inst[n][3] == 0:
                asked.append(n)
    done: list[tuple[str]] = con.execute("SELECT release FROM migrated WHERE release = ?",
                                         (cfg.RELEASE,)).fetchall()
    prev: list[tuple[str]] = con.execute(
        "SELECT release FROM boots WHERE release != ? ORDER BY seq DESC LIMIT 1", (cfg.RELEASE,)).fetchall()
    moved: list[str] = []
    if len(done) == 0 and len(prev) > 0:
        old = installed(con, prev[0][0])
        for n in old:
            if old[n][3] != 0:
                continue
            if n in inst:
                if inst[n][3] == 1:
                    asked.append(n)    # here as a dependency, there asked for: asked for
                    names.append(n)
            elif n in a:
                moved.append(n)
            else:
                say(n + " is not in " + cfg.RELEASE + ": left out")
        if len(moved) > 0:
            say("from release " + prev[0][0] + ": " + " ".join(moved))
    con.close()
    for n in moved:
        names.append(n)
        asked.append(n)
    if len(names) == 0:
        say("nothing to upgrade")
    else:
        install_names(names, asked)
    if len(done) == 0:
        con = db()
        with con:
            con.execute("INSERT OR IGNORE INTO migrated VALUES (?)", (cfg.RELEASE,))
        con.close()


def cmd_gc() -> None:
    con = db()
    rows: list[tuple[str]] = con.execute("SELECT store FROM inst").fetchall()
    used: set[str] = set()
    for row in rows:
        used.add(row[0])
    top = path("/pkg/store")
    n = 0
    if os.path.isdir(top):
        for name in sorted(os.listdir(top)):
            for v in sorted(os.listdir(os.path.join(top, name))):
                if "/pkg/store/" + name + "/" + v not in used:
                    remove_tree(os.path.join(top, name, v))
                    n += 1
            if len(os.listdir(os.path.join(top, name))) == 0:
                os.rmdir(os.path.join(top, name))
    sync_links(con)
    cache = path("/var/cache/pkg")
    if os.path.isdir(cache):
        for f in sorted(os.listdir(cache)):
            os.remove(os.path.join(cache, f))
    say("removed " + str(n) + " unused store entries and the download cache")
    con.close()
