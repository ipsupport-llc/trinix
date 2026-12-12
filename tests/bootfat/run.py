"""tests/bootfat/run.py - suite bootfat: bootfat(8), built for the host,
on FAT16 and FAT32 images made by tests/bootfat/fat.py (and by the
host's newfs_msdos or mkfs.fat when it has one), checked by fat.py's own
reader and by the host's fsck when there is one: put -k keeps the old
file as IMAGE.OLD and replaces an earlier one, a long-name entry goes
with its file, get, ls, rm and touch, a file larger than the free space
is refused with nothing changed, and a power loss at every write of a
put leaves a bootable IMAGE (the old or the new one, whole)."""
import os
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fat  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
O = os.path.join(ROOT, "out", "test-bootfat")
TOOL = os.path.join(O, "bootfat")
failed = 0


def check(cond, what):
    global failed
    if not cond:
        print("FAIL bootfat: " + what, flush=True)
        failed += 1


def run(*args, ok=True):
    p = subprocess.run([TOOL] + list(args), capture_output=True, text=True)
    if ok and p.returncode != 0:
        print("FAIL bootfat: %s: %s" % (" ".join(args), p.stderr.strip()), flush=True)
        globals()["failed"] += 1
    return p


def fsck(img):
    """the host's checker, when it has one: (name, ok)"""
    for cmd in (["fsck.fat", "-n", img], ["fsck.vfat", "-n", img], ["fsck_msdos", "-n", img]):
        if shutil.which(cmd[0]):
            p = subprocess.run(cmd, capture_output=True, text=True)
            return cmd[0], p.returncode == 0, p.stdout + p.stderr
    return None, True, ""


def blob(n, seed):
    return bytes((i * 7 + seed * 13 + i // 251) % 256 for i in range(n))


def scenario(img, label):
    old = blob(900 * 1024 + 123, 1)
    new = blob(1100 * 1024 + 7, 2)
    newer = blob(700 * 1024, 3)
    fat.add_file(img, "Image", old)
    fat.add_file(img, "vf2.dtb", blob(50000, 4))
    f = fat.Fat(img)
    check(f.read("IMAGE") == old and f.live_long_names() == 2, label + ": the starting state")
    open(os.path.join(O, "new"), "wb").write(new)
    run("-f", img, "put", "-k", "Image", os.path.join(O, "new"))
    f = fat.Fat(img)
    f.check()
    check(f.read("IMAGE") == new, label + ": put -k: IMAGE is the new file")
    check(f.read("IMAGE.OLD") == old, label + ": put -k: IMAGE.OLD is the old file")
    check(f.live_long_names() == 1, label + ": the renamed file's long name went with it")
    check(f.read("VF2.DTB") == blob(50000, 4), label + ": another file is untouched")
    open(os.path.join(O, "newer"), "wb").write(newer)
    run("-f", img, "put", "-k", "Image", os.path.join(O, "newer"))
    f = fat.Fat(img)
    f.check()
    check(f.read("IMAGE") == newer and f.read("IMAGE.OLD") == new, label + ": a second put -k replaces IMAGE.OLD")
    run("-f", img, "get", "image", os.path.join(O, "got"))
    check(open(os.path.join(O, "got"), "rb").read() == newer, label + ": get (any case)")
    ls = run("-f", img, "ls").stdout
    check("IMAGE.OLD" in ls and "VF2.DTB" in ls and str(len(newer)) in ls, label + ": ls")
    run("-f", img, "touch", "TRIAL")
    f = fat.Fat(img)
    check(f.files().get("TRIAL") == (0, 0), label + ": touch makes an empty file")
    run("-f", img, "rm", "TRIAL")
    run("-f", img, "rm", "IMAGE.OLD")
    f = fat.Fat(img)
    f.check()
    check("TRIAL" not in f.files() and "IMAGE.OLD" not in f.files(), label + ": rm")
    big = os.path.join(O, "big")
    with open(big, "wb") as w:
        w.truncate(f.clusters * f.spc * f.bps)
    before = open(img, "rb").read()
    p = run("-f", img, "put", "-k", "Image", big, ok=False)
    check(p.returncode != 0 and "not enough free space" in p.stderr and open(img, "rb").read() == before,
          label + ": too big a file is refused and nothing changes")
    name, good, out = fsck(img)
    if name:
        check(good, label + ": %s finds the filesystem clean: %s" % (name, out.strip()[-300:]))


def power_loss(img, label, slot_before=False):
    """bootfat's device writes replayed one by one with the bytes each
    one wrote: after every prefix, IMAGE (or, while the switch is half
    done, IMAGE.OLD, which the boot commands load next) is the old or the
    new file, whole"""
    old = blob(300 * 1024, 5)
    new = blob(350 * 1024, 6)
    if slot_before:                     # the only free slot before Image
        fat.add_file(img, "spacer", b"x")
    fat.add_file(img, "Image", old)
    if slot_before:
        subprocess.run([TOOL, "-f", img, "rm", "SPACER"], check=True)
    base = open(img, "rb").read()
    open(os.path.join(O, "new"), "wb").write(new)
    log = os.path.join(O, "writes")
    env = dict(os.environ, BOOTFAT_TRACE=log)
    if os.path.exists(log):
        os.remove(log)
    subprocess.run([TOOL, "-f", img, "put", "-k", "Image", os.path.join(O, "new")], env=env, check=True)
    raw = open(log, "rb").read()
    writes, p = [], 0
    while p < len(raw):
        nl = raw.index(b"\n", p)
        off, n = (int(x) for x in raw[p:nl].split())
        writes.append((off, raw[nl + 1:nl + 1 + n]))
        p = nl + 1 + n
    cut = bytearray(base)
    for k in range(len(writes) + 1):
        if k:
            off, data = writes[k - 1]
            cut[off:off + len(data)] = data
        f = fat.Fat(img=cut)             # in memory: an image of up to 600 MB per write
        files = f.files()
        boots = f.read("IMAGE") if "IMAGE" in files else f.read("IMAGE.OLD") if "IMAGE.OLD" in files else None
        if boots not in (old, new):
            check(False, "%s: after %d of %d writes no whole kernel is found" % (label, k, len(writes)))
            return
    check(fat.Fat(img).read("IMAGE") == new, label + ": every cut of %d writes leaves a whole kernel" % len(writes))



def refusals(label):
    """what the review found: each refused before anything is written"""
    import struct
    img = os.path.join(O, "ref.img")
    # FAT32 with mirroring off (BPB_ExtFlags bit 7)
    fat.mkfs(img, 40, True, 1)
    fat.add_file(img, "Image", blob(5000, 7))
    b = bytearray(open(img, "rb").read())
    struct.pack_into("<H", b, 40, 0x81)
    open(img, "wb").write(b)
    p = run("-f", img, "put", "-k", "Image", os.path.join(O, "new"), ok=False)
    check(p.returncode != 0 and "not mirrored" in p.stderr and open(img, "rb").read() == bytes(b),
          label + ": a FAT32 with mirroring off is refused, nothing written")
    # a directory as the source
    fat.mkfs(img, 64, False, 4)
    fat.add_file(img, "Image", blob(5000, 7))
    before = open(img, "rb").read()
    p = run("-f", img, "put", "-k", "Image", O, ok=False)
    check(p.returncode != 0 and open(img, "rb").read() == before, label + ": a directory as the source is refused")
    # a full root directory (FAT16: 512 entries) fails before data or FAT writes
    f = fat.Fat(img)
    root = f.rootsec0 * f.bps
    for i in range(f.rootents):
        e = bytearray(32)
        e[0:11] = ("F%07d" % i).encode() + b"TXT"
        e[11] = 0x20
        f.img[root + 32 * i:root + 32 * i + 32] = e
    open(img, "wb").write(f.img)
    before = open(img, "rb").read()
    p = run("-f", img, "put", "NEW", os.path.join(O, "new"), ok=False)
    check(p.returncode != 0 and "full" in p.stderr and open(img, "rb").read() == before,
          label + ": a full root directory is refused before any write")
    # a stale entry past the end marker stays hidden after touch
    fat.mkfs(img, 64, False, 4)
    f = fat.Fat(img)
    root = f.rootsec0 * f.bps
    stale = bytearray(32)
    stale[0:11] = b"STALE   TXT"
    stale[11] = 0x20
    f.img[root + 32:root + 64] = stale        # entry 1, after an end marker at entry 0
    open(img, "wb").write(f.img)
    run("-f", img, "touch", "TRIAL1")
    check("STALE.TXT" not in fat.Fat(img).files(), label + ": touch keeps what is past the end marker hidden")

def shadowed(label, mb, fat32, spc):
    """a put -k cut after its new entry (made after the old one) leaves
    two entries IMAGE, the old one first; U-Boot loads the first. The
    rollback's put and the next update's put -k must not leave the cut
    one in front of the newest"""
    img = os.path.join(O, "shadow.img")
    fat.mkfs(img, mb, fat32, spc)
    old, cut, latest = blob(9000, 21), blob(12000, 22), blob(15000, 23)
    fat.add_file(img, "Image", old)
    fat.add_file(img, "Image", cut)     # the second entry, as the cut leaves it
    open(os.path.join(O, "old"), "wb").write(old)
    open(os.path.join(O, "latest"), "wb").write(latest)
    run("-f", img, "put", "Image", os.path.join(O, "old"))          # the rollback
    run("-f", img, "put", "-k", "Image", os.path.join(O, "latest"))  # the next update
    got = os.path.join(O, "got")
    run("-f", img, "get", "Image", got)
    try:
        f = fat.Fat(img)
        f.check()
        ok = f.read("IMAGE") == latest and f.read("IMAGE.OLD") == old
    except AssertionError as e:
        ok = False
        print("  " + str(e))
    check(ok and open(got, "rb").read() == latest,
          label + ": a second IMAGE left by a cut goes, and the newest kernel is the IMAGE U-Boot finds")


def main():
    os.makedirs(O, exist_ok=True)
    cc = os.environ.get("CC", "cc")
    subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-DBOOTFAT_TRACE",
                    "-o", TOOL, os.path.join(ROOT, "os", "sbin", "bootfat.c")], check=True)
    for label, mb, fat32, spc in (("FAT16", 64, False, 4), ("FAT32", 300, True, 1), ("FAT32 4K", 600, True, 8)):
        img = os.path.join(O, label.replace(" ", "") + ".img")
        fat.mkfs(img, mb, fat32, spc)
        scenario(img, label)
        fat.mkfs(img, mb, fat32, spc)
        power_loss(img, label)
        fat.mkfs(img, mb, fat32, spc)
        power_loss(img, label + " (free slot before Image)", slot_before=True)
    refusals("checks")
    shadowed("FAT16", 64, False, 4)
    shadowed("FAT32", 300, True, 1)
    # a filesystem the host's own tool made, when it has one
    host_made = "none"
    for cmd in (["newfs_msdos", "-F", "32", "-c", "1", "-S", "512", "-h", "64", "-u", "32", "-s", "614400", "-o", "0"],
                ["mkfs.fat", "-F", "32", "-s", "1"]):
        if shutil.which(cmd[0]):
            img = os.path.join(O, "host.img")
            with open(img, "wb") as w:
                w.truncate(300 * 1024 * 1024)
            p = subprocess.run(cmd + [img], capture_output=True, text=True)
            check(p.returncode == 0, "%s could not make an image: %s" % (cmd[0], p.stderr.strip()))
            if p.returncode == 0:
                scenario(img, cmd[0])
                host_made = cmd[0]
            break
    if failed == 0:
        print("ok   bootfat (FAT16 and FAT32: put -k keeps IMAGE.OLD, get, ls, rm, touch, a full disk refused; "
              "a power loss at any write leaves a whole IMAGE; checked by an independent reader; host-made: %s; host fsck: %s)"
              % (host_made, fsck(os.path.join(O, "FAT32.img"))[0] or "none"), flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
