"""tests/bootfat/fat.py - a FAT16/FAT32 formatter and an independent
reader for the bootfat suite (os/sbin/bootfat.c): the reader checks what
bootfat wrote without sharing any of its code."""
import struct

SEC = 512


def mkfs(path, megabytes, fat32, spc):
    """an empty FAT filesystem image, as mkfs.fat would lay it out"""
    total = megabytes * 1024 * 1024 // SEC
    rsvd = 32 if fat32 else 4
    nfats = 2
    rootents = 0 if fat32 else 512
    rootsecs = rootents * 32 // SEC
    # the FAT size: enough entries for every cluster the rest can hold
    fatsz = 1
    while True:
        data = total - rsvd - nfats * fatsz - rootsecs
        clusters = data // spc
        need = ((clusters + 2) * (4 if fat32 else 2) + SEC - 1) // SEC
        if need <= fatsz:
            break
        fatsz = need
    assert (clusters >= 65525) == fat32, (clusters, fat32)
    b = bytearray(SEC)
    b[0:3] = b"\xeb\x58\x90"
    b[3:11] = b"MSWIN4.1"
    struct.pack_into("<HBHBHHBHHHII", b, 11, SEC, spc, rsvd, nfats, rootents,
                     0 if total > 65535 else total, 0xF8, 0 if fat32 else fatsz, 32, 64, 0,
                     total if total > 65535 else 0)
    if fat32:
        struct.pack_into("<IHHIHH", b, 36, fatsz, 0, 0, 2, 1, 6)
        b[64] = 0x80
        b[66] = 0x29
        b[71:82] = b"TRINIX     "
        b[82:90] = b"FAT32   "
    else:
        b[36] = 0x80
        b[38] = 0x29
        b[43:54] = b"TRINIX     "
        b[54:62] = b"FAT16   "
    b[510:512] = b"\x55\xaa"
    img = bytearray(total * SEC)
    img[0:SEC] = b
    if fat32:
        fsi = bytearray(SEC)
        struct.pack_into("<I", fsi, 0, 0x41615252)
        struct.pack_into("<I", fsi, 484, 0x61417272)
        struct.pack_into("<II", fsi, 488, clusters - 1, 3)
        fsi[510:512] = b"\x55\xaa"
        img[SEC:2 * SEC] = fsi
        img[6 * SEC:7 * SEC] = b
    for k in range(nfats):
        off = (rsvd + k * fatsz) * SEC
        if fat32:
            struct.pack_into("<III", img, off, 0x0FFFFFF8, 0x0FFFFFFF, 0x0FFFFFFF)   # cluster 2: the root
        else:
            struct.pack_into("<HH", img, off, 0xFFF8, 0xFFFF)
    open(path, "wb").write(img)


class Fat:
    def __init__(self, path=None, img=None):
        """the image file at path, or the bytes img (read only, not copied)"""
        self.img = img if img is not None else bytearray(open(path, "rb").read())
        b = self.img
        (self.bps, self.spc, self.rsvd, self.nfats, self.rootents, tot16, _, fat16,
         _, _, _, tot32) = struct.unpack_from("<HBHBHHBHHHII", b, 11)
        self.fatsz = fat16 or struct.unpack_from("<I", b, 36)[0]
        total = tot16 or tot32
        rootsecs = self.rootents * 32 // self.bps
        self.first_data = self.rsvd + self.nfats * self.fatsz + rootsecs
        self.clusters = (total - self.first_data) // self.spc
        self.fat32 = self.clusters >= 65525
        self.root_clus = struct.unpack_from("<I", b, 44)[0] if self.fat32 else 0
        self.rootsec0 = self.rsvd + self.nfats * self.fatsz
        self.rootsecs = rootsecs

    def entry(self, c, copy=0):
        off = (self.rsvd + copy * self.fatsz) * self.bps
        if self.fat32:
            return struct.unpack_from("<I", self.img, off + 4 * c)[0] & 0x0FFFFFFF
        return struct.unpack_from("<H", self.img, off + 2 * c)[0]

    def end(self, v):
        return v >= (0x0FFFFFF8 if self.fat32 else 0xFFF8)

    def chain(self, c):
        out = []
        while 2 <= c < self.clusters + 2:
            assert c not in out, "a loop in a chain"
            out.append(c)
            n = self.entry(c)
            if self.end(n):
                break
            c = n
        return out

    def cluster(self, c):
        s = (self.first_data + (c - 2) * self.spc) * self.bps
        return bytes(self.img[s:s + self.spc * self.bps])

    def root(self):
        if not self.fat32:
            s = self.rootsec0 * self.bps
            return bytes(self.img[s:s + self.rootsecs * self.bps])
        return b"".join(self.cluster(c) for c in self.chain(self.root_clus))

    def files(self):
        """{NAME.EXT: (first cluster, size)} of the live short entries"""
        out = {}
        self.dups = set()
        d = self.root()
        for i in range(0, len(d), 32):
            e = d[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5 or e[11] == 0x0F or e[11] & 0x08:
                continue
            base = e[0:8].decode().rstrip()
            ext = e[8:11].decode().rstrip()
            name = base + ("." + ext if ext else "")
            if name in out:             # U-Boot, like any first-match reader, takes the first
                self.dups.add(name)
                continue
            hi = struct.unpack_from("<H", e, 20)[0] if self.fat32 else 0
            out[name] = (struct.unpack_from("<H", e, 26)[0] | hi << 16, struct.unpack_from("<I", e, 28)[0])
        return out

    def live_long_names(self):
        d = self.root()
        n = 0
        for i in range(0, len(d), 32):
            if d[i] == 0:
                break
            if d[i] != 0xE5 and d[i + 11] == 0x0F:
                n += 1
        return n

    def read(self, name):
        c, size = self.files()[name]
        data = b"".join(self.cluster(x) for x in self.chain(c))
        return data[:size]

    def check(self):
        """every FAT copy the same; every chain from an entry, no cluster
        in two chains, no allocated cluster outside the chains"""
        self.files()
        assert not self.dups, "two entries named " + ", ".join(sorted(self.dups))
        for k in range(1, self.nfats):
            for c in range(2, self.clusters + 2):
                assert self.entry(c, k) == self.entry(c), "the FAT copies differ at %d" % c
        used = set(self.chain(self.root_clus)) if self.fat32 else set()
        for name, (c, size) in self.files().items():
            ch = self.chain(c) if c else []
            cb = self.spc * self.bps
            assert len(ch) == (size + cb - 1) // cb, "%s: %d clusters for %d bytes" % (name, len(ch), size)
            assert not used & set(ch), name + " shares clusters"
            used |= set(ch)
        lost = [c for c in range(2, self.clusters + 2) if self.entry(c) and c not in used]
        assert not lost, "%d clusters allocated but in no file" % len(lost)


def add_file(path, long_name, data, short=None):
    """a file as macOS cp leaves it: a long-name entry and its short entry
    (short: the 11 bytes when they are not the long name's, VF2~1   DTB)"""
    f = Fat(path)
    if short is not None:
        short = short.encode()
    elif "." in long_name:
        b, e = long_name.upper().split(".")
        short = b.encode().ljust(8) + e.encode().ljust(3)
    else:
        short = long_name.upper().encode().ljust(11)[:11]
    cb = f.spc * f.bps
    need = (len(data) + cb - 1) // cb
    free = [c for c in range(3, f.clusters + 2) if f.entry(c) == 0][:need]
    for k, c in enumerate(free):
        s = (f.first_data + (c - 2) * f.spc) * f.bps
        chunk = data[k * cb:(k + 1) * cb]
        f.img[s:s + len(chunk)] = chunk
        for copy in range(f.nfats):
            off = (f.rsvd + copy * f.fatsz) * f.bps
            v = free[k + 1] if k + 1 < len(free) else (0x0FFFFFFF if f.fat32 else 0xFFFF)
            struct.pack_into("<I" if f.fat32 else "<H", f.img, off + (4 if f.fat32 else 2) * c, v)
    csum = 0
    for ch in short:
        csum = ((csum >> 1) | ((csum & 1) << 7)) + ch & 0xFF
    lfn = bytearray(32)
    lfn[0] = 0x41
    lfn[11] = 0x0F
    lfn[13] = csum
    name16 = long_name.encode("utf-16-le") + b"\0\0"
    name16 = name16.ljust(26, b"\xff")
    lfn[1:11], lfn[14:26], lfn[28:32] = name16[0:10], name16[10:22], name16[22:26]
    ent = bytearray(32)
    ent[0:11] = short
    ent[11] = 0x20
    struct.pack_into("<H", ent, 20, free[0] >> 16 if f.fat32 and free else 0)
    struct.pack_into("<H", ent, 26, free[0] & 0xFFFF if free else 0)
    struct.pack_into("<I", ent, 28, len(data))
    root = (f.first_data + (f.root_clus - 2) * f.spc) * f.bps if f.fat32 else f.rootsec0 * f.bps
    i = 0
    while f.img[root + i] not in (0, 0xE5):
        i += 32
    f.img[root + i:root + i + 32] = lfn
    f.img[root + i + 32:root + i + 64] = ent
    open(path, "wb").write(f.img)
