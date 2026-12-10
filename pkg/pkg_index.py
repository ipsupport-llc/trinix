# pkg_index.py - pkg (pkg/pkg.ty): the package index as fetched: update, search, info, list.
import sqlite3
import pkg_base as cfg
from pkg_base import PkgError, db, good_name, parse_blocks, say
from pkg_fetch import best_index
from pkg_sysupdate import available, running_version, su_check, su_newer


def cmd_update() -> None:
    best, best_hash, best_serial = best_index("index", "index", "trinix-index", False)
    if best_serial < 0:
        raise PkgError("no mirror gave a good index for " + cfg.RELEASE + "/" + cfg.MACHINE)
    con = db()
    have: list[tuple[int, str]] = con.execute(
        "SELECT serial, hash FROM serials WHERE release = ? AND machine = ?", (cfg.RELEASE, cfg.MACHINE)).fetchall()
    if len(have) > 0 and have[0][0] > best_serial:
        raise PkgError("the mirrors' index (serial " + str(best_serial) + ") is older than the one known ("
                       + str(have[0][0]) + "): kept the known one")
    if len(have) > 0 and have[0][0] == best_serial and have[0][1] != best_hash:
        raise PkgError("the mirrors' index has the known serial (" + str(best_serial)
                       + ") but other contents: kept the known one")
    blocks = parse_blocks(best, "package")
    with con:
        con.execute("DELETE FROM avail WHERE release = ? AND machine = ?", (cfg.RELEASE, cfg.MACHINE))
        for b in blocks[1:]:
            f = b.get("file", "").split()
            if len(f) != 2 or not good_name(b.get("package", "")) or not good_name(b.get("version", "")):
                raise PkgError("a bad index entry: " + b.get("package", "?"))
            con.execute("INSERT INTO avail VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                        (cfg.RELEASE, cfg.MACHINE, b["package"], b.get("version", ""), b.get("summary", ""),
                         b.get("license", ""), b.get("depends", ""), f[0], int(f[1]), int(b.get("size", "0"))))
        con.execute("INSERT OR REPLACE INTO serials VALUES (?, ?, ?, ?)",
                    (cfg.RELEASE, cfg.MACHINE, best_serial, best_hash))
    say(cfg.RELEASE + "/" + cfg.MACHINE + ": " + str(len(blocks) - 1) + " packages (serial " + str(best_serial) + ")")
    con.close()
    if cfg.ROOT == "":                     # and the base (sysupdate check): a line when there is a newer one
        try:
            got = su_check(True)
            if su_newer(got.get("version", ""), running_version()):
                say(available(got))
        except PkgError:
            pass
        except OSError:
            pass


# ---- the index, as fetched ----

def avail(con: sqlite3.Connection) -> dict[str, tuple[str, str, str, str, str, int, int]]:
    rows: list[tuple[str, str, str, str, str, str, int, int]] = con.execute(
        "SELECT name, version, summary, license, depends, hash, size, isize FROM avail "
        "WHERE release = ? AND machine = ? ORDER BY name", (cfg.RELEASE, cfg.MACHINE)).fetchall()
    d: dict[str, tuple[str, str, str, str, str, int, int]] = {}
    for name, version, summary, lic, depends, h, size, isize in rows:
        d[name] = (version, summary, lic, depends, h, size, isize)
    return d


def installed(con: sqlite3.Connection, release: str) -> dict[str, tuple[str, str, str, int, str]]:
    """name: version, file hash, store, auto (1: only a dependency), depends"""
    rows: list[tuple[str, str, str, str, int, str]] = con.execute(
        "SELECT name, version, hash, store, auto, depends FROM inst WHERE release = ? ORDER BY name",
        (release,)).fetchall()
    d: dict[str, tuple[str, str, str, int, str]] = {}
    for name, version, h, store, auto, depends in rows:
        d[name] = (version, h, store, auto, depends)
    return d


def need_index(a: dict[str, tuple[str, str, str, str, str, int, int]]) -> None:
    if len(a) == 0:
        raise PkgError("no index for " + cfg.RELEASE + "/" + cfg.MACHINE + ": run pkg update")


def cmd_search(word: str) -> None:
    con = db()
    a = avail(con)
    need_index(a)
    inst = installed(con, cfg.RELEASE)
    for name in a:
        version, summary, lic, depends, h, size, isize = a[name]
        if word in name or word in summary:
            mark = "*" if name in inst else " "
            print(mark + " " + name + " " + version + "  " + summary)


def cmd_info(name: str) -> None:
    con = db()
    a = avail(con)
    if name not in a:
        raise PkgError("no package " + name + " in " + cfg.RELEASE + "/" + cfg.MACHINE)
    version, summary, lic, depends, h, size, isize = a[name]
    inst = installed(con, cfg.RELEASE)
    print("name:      " + name)
    print("version:   " + version)
    print("summary:   " + summary)
    print("license:   " + lic)
    print("depends:   " + (depends if depends != "" else "-"))
    print("size:      " + str(size) + " (" + str(isize) + " installed)")
    print("installed: " + (inst[name][0] if name in inst else "no"))


def cmd_list() -> None:
    con = db()
    inst = installed(con, cfg.RELEASE)
    for name in inst:
        version, h, store, auto, depends = inst[name]
        print(name + " " + version + (" (dependency)" if auto else ""))
