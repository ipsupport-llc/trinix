"""corrupt8.py IMG KIND... - damage a binary TFS image (tfs mkfs8,
docs/OS.md "the binary TFS") on purpose for the fsck tests. The image has
the files /home/f1../home/f9 (two blocks or more each) and the directory
/home/sub; each kind damages its own one, so they can be combined:

  unlinked  /home/f1's directory entry is cleared (the file is lost)
  free      /home/f2's first block is marked free in the bitmap
  dup       /home/f3's first block pointer names /home/f4's first block
  entry     /home/f5's entry names inode 999999 (invalid)
  nlink     the root's link count +3, /home/f6's set to 5
  inode     /home/f7's inode gets type 9 (bad)
  pointer   /home/f8's second block pointer is outside the disk
  dotdot    /home/sub's ".." names the root
  size      /home/f9's size is -5
  lost      three free data blocks are marked in use
  unclean   the superblock's clean flag is cleared
"""
import struct, sys

BS, BW = 4096, 512
img, kinds = sys.argv[1], sys.argv[2:]
f = open(img, "r+b")

def rd(b, w):
    f.seek(b * BS + w * 8)
    return struct.unpack("<q", f.read(8))[0]

def wr(b, w, v):
    f.seek(b * BS + w * 8)
    f.write(struct.pack("<q", v))

sup = rd(0, 6)
nblocks, ninodes, istart, bmap, datastart = (rd(sup, k) for k in (1, 2, 3, 5, 7))

def iw(n, k):                       # (block, word) of inode n's word k
    return istart + n // 18, (n % 18) * 27 + k

def ino(n, k): return rd(*iw(n, k))
def setino(n, k, v): wr(*iw(n, k), v)

ENT = 264                           # a directory entry: the inode number, 256 of name

def dirbytes(d, off, n):            # n bytes of directory d from off, over its blocks
    out = b""
    while n > 0:
        b, o = ino(d, 8 + off // BS), off % BS
        k = min(n, BS - o)
        f.seek(b * BS + o)
        out += f.read(k)
        off, n = off + k, n - k
    return out

def entries(d):                     # (block, byte offset, inum, name) of directory d
    size, out = ino(d, 2), []
    for off in range(0, size, ENT):
        b = ino(d, 8 + off // BS)   # the inode number (8 bytes) never runs over a block
        e = dirbytes(d, off, ENT)
        n = struct.unpack("<q", e[:8])[0]
        out.append((b, off % BS, n, e[8:].split(b"\0")[0].decode()))
    return out

def lookup(d, name):
    for b, o, n, nm in entries(d):
        if n and nm == name:
            return b, o, n
    raise SystemExit("corrupt8: no " + name)

def bm_get(b):
    f.seek((bmap + b // BS) * BS + b % BS)
    return f.read(1)[0]

def bm_set(b, v):
    f.seek((bmap + b // BS) * BS + b % BS)
    f.write(bytes([v]))

home = lookup(1, "home")[2]
def file(name): return lookup(home, name)[2]

for kind in kinds:
    if kind == "unlinked":
        b, o, n = lookup(home, "f1")
        wr(b, o // 8, 0)
    elif kind == "free":
        bm_set(ino(file("f2"), 8), 0)
    elif kind == "dup":
        setino(file("f3"), 8, ino(file("f4"), 8))
    elif kind == "entry":
        b, o, n = lookup(home, "f5")
        wr(b, o // 8, 999999)
    elif kind == "nlink":
        setino(1, 1, ino(1, 1) + 3)
        setino(file("f6"), 1, 5)
    elif kind == "inode":
        setino(file("f7"), 0, 9)
    elif kind == "pointer":
        setino(file("f8"), 9, nblocks + 100)
    elif kind == "dotdot":
        b, o, n = lookup(file("sub"), "..")
        wr(b, o // 8, 1)
    elif kind == "size":
        setino(file("f9"), 2, -5)
    elif kind == "lost":
        k = 0
        for b in range(nblocks - 1, datastart, -1):
            if not bm_get(b):
                bm_set(b, 1)
                k += 1
                if k == 3:
                    break
    elif kind == "unclean":
        wr(sup, 8, 0)
    else:
        raise SystemExit("corrupt8: unknown kind " + kind)
f.close()
