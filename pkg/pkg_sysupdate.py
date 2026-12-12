# pkg_sysupdate.py - pkg (pkg/pkg.ty): sysupdate: the base set of the release line into the idle tree and
# its kernel slot, and on a VisionFive 2 the kernel on the SD card.
import os
import shutil
import subprocess
import sys
import pkg_base as cfg
from pkg_base import PkgError, b27sha, good_name, lock_at, os_release, parse_blocks, path, put_text, read_text, remove_tree
from pkg_fetch import best_index, fetch_file_from


# ---- the base: sysupdate (docs/PKG.md "The base set") ----
# The base of a release line X.Y is one signed set per machine,
# releases/X.Y/MACHINE/base on the mirrors. sysupdate checks it as pkg
# update checks the package index (the same keys; a serial never lower
# than the last one seen, kept in /var/db/sysupdate/base) and writes a
# newer set into the idle base tree, its kernel into the idle slot bound
# to that tree, on trial (kinstall -t): one write of the boot block
# switches both, and the firmware's fallback brings the old pair back.

SU = "/var/db/sysupdate"


BLOCKS: dict[str, int] = {"trivm": 2187, "riscv64": 4096, "x86_64": 4096}     # a disk block in units (trytes, bytes)


def su_board_ready(top: str) -> None:
    """Before a kernel slot changes on a board: the base set has the
    board's Image and the boot partition can be written; else nothing
    is changed (an active slot whose kernel U-Boot does not load would
    block the next update)."""
    manual = "update this board by hand: write the matching VisionFive 2 release archive's files"
    if not os.path.exists(top + "/lib/visionfive2.Image"):
        raise PkgError("this base set has no VisionFive 2 Image (the running base and kernel stay); " + manual)
    r = subprocess.run(["bootfat", "ls"], capture_output=True, text=True)
    if r.returncode != 0:
        raise PkgError("the boot partition (/dev/mmcblk1p1) cannot be read: " + r.stderr.strip()
                       + " (the running base and kernel stay); " + manual)


def su_board_image(top: str, newslot: str, oldslot: str) -> None:
    """A VisionFive 2 boots the Image U-Boot loads from the SD card's boot
    partition (bootfat(8)). First a file TRIALn (n: a generation, 1 to
    9, so that U-Boot's note of its last try never matches a new one)
    naming the new kernel slot, then the new Image (the old one stays as
    Image.old). U-Boot tries the new kernel once; the bootfat service
    settles the trial at boot by the slot that started: a cut or an
    error after the marker is written leaves it to that boot. Without
    the marker the slot change is undone here."""
    image = top + "/lib/visionfive2.Image"
    for g in range(10):                # what an unsettled update left
        subprocess.run(["bootfat", "rm", "TRIAL" + str(g)], capture_output=True, text=True)
    genfile = path(SU + "/trialgen")
    last = read_text(genfile).strip() if os.path.exists(genfile) else "0"
    gen = int(last) % 9 + 1 if last.isdigit() else 1
    put_text(genfile, str(gen) + "\n")
    trial = path(SU + "/trial")
    put_text(trial, newslot + "\n")
    r = subprocess.run(["bootfat", "put", "TRIAL" + str(gen), trial], capture_output=True, text=True)
    os.remove(trial)
    if r.returncode != 0:
        subprocess.run(["bootfat", "rm", "TRIAL" + str(gen)], capture_output=True, text=True)
        u = subprocess.run(["kinstall", "-r"], capture_output=True, text=True)
        if os.path.exists(path(SU + "/pending")):
            os.remove(path(SU + "/pending"))
        if u.returncode != 0:
            raise PkgError("bootfat: " + r.stderr.strip() + "; and kinstall -r: " + u.stderr.strip()
                           + ": run kinstall -r before the next boot")
        raise PkgError("bootfat: " + r.stderr.strip() + "; slot " + oldslot + " is the active one again: nothing changed")
    r = subprocess.run(["bootfat", "put", "-k", "Image", image], capture_output=True, text=True)
    if r.returncode != 0:
        # the marker stays: if the new Image is in place the next boot tries it once, and if
        # the old one boots, the bootfat service makes slot oldslot the active one again
        su_say("bootfat: " + r.stderr.strip() + "; the next boot settles it: if the new kernel does not start, "
               + "slot " + oldslot + " and its kernel come back by themselves")
        return
    su_say("the new Image is on the boot partition (the previous one is Image.old); the next boot tries it once, "
           + "and if it does not start, the board goes back to the previous kernel by itself")


def su_say(msg: str) -> None:
    print("sysupdate: " + msg)
    sys.stdout.flush()


def version_key(v: str) -> list[int]:
    """X.Y.Z-rc.N < X.Y.Z < X.Y.Z+1 within the line RELEASE (X.Y);
    a development build X.Y-dev.N comes before them all; [] for a
    version of another line or none"""
    if v.startswith(cfg.RELEASE + "-dev."):
        n = v[len(cfg.RELEASE) + 5:]
        if n.isdigit():
            return [-1, 0, int(n)]
        return []
    if not v.startswith(cfg.RELEASE + "."):
        return []
    rest = v[len(cfg.RELEASE) + 1:]
    rc = -1
    i = rest.find("-rc.")
    if i >= 0:
        if not rest[i + 4:].isdigit():
            return []
        rc = int(rest[i + 4:])
        rest = rest[:i]
    if not rest.isdigit():
        return []
    if rc >= 0:
        return [int(rest), 0, rc]
    return [int(rest), 1, 0]


def su_newer(a: str, b: str) -> bool:
    """is version a newer than version b?"""
    ka = version_key(a)
    kb = version_key(b)
    if len(ka) == 0:
        return False
    if len(kb) == 0:
        return True
    for i in range(3):
        if ka[i] != kb[i]:
            return ka[i] > kb[i]
    return False


def running_version() -> str:
    """the running base's version (a disk from before versions: dev.0)"""
    return os_release().get("TRINIX_VERSION", cfg.RELEASE + "-dev.0")


def named(f: dict[str, str]) -> str:
    return "trinix " + f.get("version", "?") + " (" + f.get("codename", "?") + ")"


def available(f: dict[str, str]) -> str:
    return named(f) + " is available: sysupdate"


def known_base() -> dict[str, str]:
    """the base index last taken (empty: none)"""
    p = path(SU + "/base")
    if not os.path.exists(p):
        return {}
    return parse_blocks(read_text(p), "package")[0]


def su_check(quiet: bool) -> dict[str, str]:
    """fetch and check the base index of this line and machine, keep it
    (never one with a lower serial, nor the same serial with other
    contents), and say at login whether it is newer"""
    best, best_hash, best_serial = best_index("base", "base index", "trinix-base", quiet)
    if best_serial < 0:
        raise PkgError("no mirror gave a good base index for " + cfg.RELEASE + "/" + cfg.MACHINE)
    f = parse_blocks(best, "package")[0]
    w = f.get("file", "").split()
    if len(version_key(f.get("version", ""))) == 0 or len(w) != 2 or not w[1].isdigit() or \
            not good_name(f.get("codename", "-")) or not f.get("size", "").isdigit():
        raise PkgError("a bad base index: version " + f.get("version", "?") + " of line " + cfg.RELEASE)
    p = path(SU + "/base")
    if os.path.exists(p):
        old = read_text(p)
        n = int(parse_blocks(old, "package")[0].get("serial", "0"))
        if n > best_serial:
            raise PkgError("the mirrors' base index (serial " + str(best_serial) + ") is older than the one known ("
                           + str(n) + "): kept the known one")
        if n == best_serial and b27sha(old.encode("utf-8")) != best_hash:
            raise PkgError("the mirrors' base index has the known serial (" + str(best_serial)
                           + ") but other contents: kept the known one")
    put_text(p, best)
    r = subprocess.run(["date", "+%Y-%m-%d %H:%M"], capture_output=True, text=True)
    put_text(path(SU + "/checked"), r.stdout)
    su_notice()
    return f


def su_notice() -> None:
    """/var/db/sysupdate/notice, which the login shell prints after
    /etc/motd: an update written and waiting for a reboot, or a newer
    base on the mirrors; none when the base is up to date"""
    n = path(SU + "/notice")
    pend = path(SU + "/pending")
    f = known_base()
    if os.path.exists(pend):
        put_text(n, read_text(pend).strip() + " is installed: reboot to start it\n")
    elif len(f) > 0 and su_newer(f.get("version", ""), running_version()):
        put_text(n, available(f) + "\n")
    elif os.path.exists(n):
        os.remove(n)


def su_boot() -> None:
    """at boot (pkg boot, no network): a reboot has started what was
    waiting, or the firmware fell back; say what holds now"""
    if os.path.exists(path(SU + "/pending")):
        os.remove(path(SU + "/pending"))
    su_notice()


def proc_word(p: str) -> str:
    if not os.path.exists(p):
        return "-"
    return read_text(p).strip()


def slots() -> list[str]:
    """kinstall -l: the boot block's lines ([] when it cannot be read)"""
    r = subprocess.run(["kinstall", "-l"], capture_output=True, text=True)
    if r.returncode != 0:
        return []
    return r.stdout.strip().split("\n")


def tree_units(d: str, block: int) -> int:
    """the room the files below d take, in whole blocks"""
    n = 0
    for name in os.listdir(d):
        p = d + "/" + name
        if os.path.islink(p):
            n += block
        elif os.path.isdir(p):
            n += block + tree_units(p, block)
        else:
            n += (os.lstat(p).st_size + block - 1) // block * block
    return n


SET_TRIES = 3


def fetch_set_from(m: str, rel: str, dest: str, size: int, h: str) -> str:
    return fetch_file_from(m, rel, dest, size, h, "the base set")


def fetch_set(f: dict[str, str]) -> str:
    """the set into /var/cache/sysupdate, its size and hash checked as
    it streams in (it is too big to hold in memory): its path. A
    download that breaks off is tried again from the start (urlopen has
    no Range), SET_TRIES times a mirror"""
    w = f["file"].split()
    h = w[0]
    size = int(w[1])
    rel = "files/" + h + ".tbase"
    os.makedirs(path("/var/cache/sysupdate"), exist_ok=True)
    dest = path("/var/cache/sysupdate/" + h[:16] + ".gz")   # TFS names: 23 characters at most
    for m in cfg.MIRRORS:
        for t in range(1, SET_TRIES + 1):
            e = fetch_set_from(m, rel, dest, size, h)
            if e == "":
                return dest
            if t < SET_TRIES:
                su_say(m + ": " + e + "; trying again (" + str(t + 1) + " of " + str(SET_TRIES) + ")")
            else:
                su_say(m + ": " + e)
    if os.path.exists(dest):
        os.remove(dest)
    raise PkgError("no mirror has the base set " + h)


def manifest_head(p: str) -> dict[str, str]:
    """the head of a set's manifest, the lines before its first dir,
    file or link line: parse_blocks would join a thousand file lines
    into ever longer strings, and the heap that leaves behind is copied
    by every fork after it (64 MB on riscv64, where kinstall then failed
    with ENOMEM)"""
    d: dict[str, str] = {}
    for line in read_text(p).split("\n"):
        i = line.find(" ")
        if i < 0:
            continue
        k = line[:i]
        if k == "dir" or k == "file" or k == "link":
            break
        d[k] = line[i + 1:]
    return d


def su_install() -> None:
    r = subprocess.run(["id"], capture_output=True, text=True)      # uid=0(root) ... [euid=N(name)]
    if not ((r.stdout.startswith("uid=0(") and " euid=" not in r.stdout) or " euid=0(" in r.stdout):
        raise PkgError("only root updates the base")
    lock_at(path(SU + "/lock"), "another sysupdate is running (" + SU + "/lock; if none is, remove it)")
    f = su_check(False)
    now = running_version()
    if not su_newer(f["version"], now):
        su_say("trinix " + now + " is up to date (the mirror has " + f["version"] + ")")
        return
    if os.path.exists(path(SU + "/pending")):
        raise PkgError(read_text(path(SU + "/pending")).strip() + " is installed already: reboot to start it")
    run = proc_word("/proc/sys/kernel/bootslot")
    tree = proc_word("/proc/sys/kernel/basetree")
    head = slots()
    if len(head) == 0 or not os.path.isdir("/system/A") or (run != "A" and run != "B") or (tree != "A" and tree != "B"):
        raise PkgError("this disk has no base trees and kernel slots A and B (docs/OS.md); make a new one")
    if not head[0].startswith("running " + run + ", active " + run + ","):
        raise PkgError("slot " + run + " runs, but the boot block names another one (" + head[0]
                       + "): an update waits for a reboot, or this boot was picked in the menu; reboot first")
    idle = "A" if tree == "B" else "B"
    top = "/system/" + idle
    board = os.path.exists("/usr/lib/visionfive2.map")
    cache = path("/var/cache/sysupdate")
    if os.path.isdir(cache):           # what an interrupted update left: not counted against the room
        for name in os.listdir(cache):
            remove_tree(cache + "/" + name)
    block = BLOCKS.get(cfg.MACHINE, 4096)
    size = int(f["file"].split()[1])
    free = shutil.disk_usage("/")[2]
    held = tree_units(top, block)
    need = int(f["size"]) + size + 16 * block
    if free < size + 16 * block or free + held < need:
        raise PkgError(named(f) + " needs " + str(need // block) + " free blocks with tree " + idle + "'s "
                       + str(held // block) + "; there are " + str(free // block) + ": make room first")
    su_say("fetching " + named(f) + " (" + str(size) + " bytes)")
    gz = fetch_set(f)
    su_say("writing it into tree " + idle)
    for name in sorted(os.listdir(top)):
        remove_tree(top + "/" + name)
    r = subprocess.run(["tar", "-x", "-z", "-f", gz, "-C", top], capture_output=True, text=True)
    if r.returncode != 0:
        hint = ""
        if "No space left" in r.stderr:            # blocks or inodes: an older disk has few inodes
            hint = "; the disk is full: on the host, `trinix grow` (more inodes; --blocks N for more room), then sysupdate again"
        raise PkgError("tar: " + r.stderr.strip() + " (tree " + idle + " is left half written; the running base is not touched)" + hint)
    os.remove(gz)
    man = manifest_head(top + "/+base/MANIFEST")
    if man.get("trinix-base", "") != "1" or man.get("release", "") != cfg.RELEASE or man.get("machine", "") != cfg.MACHINE \
            or man.get("version", "") != f["version"]:
        raise PkgError("the set's manifest is not for " + named(f) + " on " + cfg.MACHINE)
    if board:
        if not os.path.exists(top + "/+base/visionfive2.map"):
            raise PkgError("the base set has no VisionFive 2 kernel map")
        os.rename(top + "/+base/visionfive2.map", top + "/lib/visionfive2.map")
        if os.path.exists(top + "/+base/visionfive2.Image"):
            os.rename(top + "/+base/visionfive2.Image", top + "/lib/visionfive2.Image")
        su_board_ready(top)
    r = subprocess.run(["kinstall", "-t", idle, top + "/+base/kernel", top + "/+base/kernel.map"],
                       capture_output=True, text=True)
    if r.returncode != 0:
        raise PkgError("kinstall: " + r.stderr.strip() + " (the running base and kernel stay)")
    k = "/boot/kernel" if cfg.MACHINE == "trivm" else "/boot/kernel.elf"
    os.rename(top + "/+base/kernel", k)              # the newest kernel and its symbols, as install.sh has them
    os.rename(top + "/+base/kernel.map", "/boot/kernel.map")
    remove_tree(top + "/+base")
    put_text(path(SU + "/pending"), named(f) + "\n")
    su_notice()
    old = os_release()
    su_say(named(f) + " is in tree " + idle + ", its kernel in slot " + ("A" if run == "B" else "B") + ", on trial")
    if board:
        su_board_image(top, "A" if run == "B" else "B", run)
    else:
        su_say("reboot to start it; if it never starts well, the firmware brings back trinix "
               + old.get("TRINIX_VERSION", now) + " (slot " + run + ", tree " + tree + ")")


def tree_version(t: str) -> str:
    p = "/system/" + t + "/lib/os-release"
    if not os.path.exists(p):
        return "nothing"
    for line in read_text(p).split("\n"):
        if line.startswith("VERSION="):
            return "trinix " + line[8:].replace('"', "")
    return "a base without a version"


def su_status() -> None:
    rel = os_release()
    run = proc_word("/proc/sys/kernel/bootslot")
    tree = proc_word("/proc/sys/kernel/basetree")
    print("running:    trinix " + rel.get("VERSION", running_version()) + " on " + cfg.MACHINE
          + ", kernel slot " + run + ", tree " + tree)
    if tree == "A" or tree == "B":
        idle = "A" if tree == "B" else "B"
        print("tree " + idle + ":     " + tree_version(idle))
    for line in slots():
        print("boot block: " + line)
    if os.path.exists(path(SU + "/pending")):
        print("waiting:    " + read_text(path(SU + "/pending")).strip() + ": reboot to start it")
    f = known_base()
    if len(f) == 0:
        print("last check: never (sysupdate check)")
        return
    when = read_text(path(SU + "/checked")).strip() if os.path.exists(path(SU + "/checked")) else "?"
    what = available(f) if su_newer(f.get("version", ""), running_version()) else "up to date"
    print("last check: " + when + ": " + what + " (the mirror has " + f.get("version", "?")
          + ", serial " + f.get("serial", "?") + ")")


def su_main(cmd: str) -> None:
    if cmd == "check":
        f = su_check(False)
        if su_newer(f["version"], running_version()):
            su_say(available(f))
        else:
            su_say("trinix " + running_version() + " is up to date")
    elif cmd == "status":
        su_status()
    else:
        su_install()
