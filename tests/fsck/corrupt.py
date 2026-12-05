"""corrupt.py IMG INUM - damage a trinix image on purpose for the fsck test:
drop the directory entry of inode INUM (in /etc), give inode 1 a wrong link
count, and mark one of INUM's blocks free in the bitmap.
corrupt.py IMG dup A B - inode B's first block pointer names inode A's
first block (a block used twice). Host image format: one word per 8 bytes,
a little-endian u64 of 27 BCT trits."""
import struct, sys

BW = 729
img = sys.argv[1]
f = open(img, "r+b")

def rd(b, w):
    f.seek((b * BW + w) * 8)
    v = struct.unpack("<Q", f.read(8))[0]
    x, p = 0, 1
    for i in range(27):
        t = (v >> (2 * i)) & 3
        x += p if t == 1 else -p if t == 2 else 0
        p *= 3
    return x

def wr(b, w, x):
    v, i = 0, 0
    while x:
        r = x % 3
        if r == 2: r = -1
        v |= (1 if r == 1 else 2 if r == -1 else 0) << (2 * i)
        x = (x - r) // 3
        i += 1
    f.seek((b * BW + w) * 8)
    f.write(struct.pack("<Q", v))

sup = rd(0, 6)
istart, bmap = rd(sup, 3), rd(sup, 5)
def iword(n, k): return istart + n // 27, (n % 27) * 27 + k

if sys.argv[2] == "dup":
    a, b = int(sys.argv[3]), int(sys.argv[4])
    wr(*iword(b, 8), rd(*iword(a, 8)))
    f.close()
    sys.exit(0)
inum = int(sys.argv[2])

# 1. the entry of INUM in /etc: find /etc (an entry of the root). A
# directory entry is ENT words (an inode number, the name); entries run
# on over the directory's direct blocks
ENT = 87

def entries(d):
    """(block, word) of each entry's inode number in directory d"""
    for e in range(rd(*iword(d, 2)) // (ENT * 3)):
        p = e * ENT
        yield rd(*iword(d, 8 + p // BW)), p % BW

etc = None
for b, w in entries(1):
    n = rd(b, w)
    if n and n != 1:
        for b2, w2 in entries(n):
            if rd(b2, w2) == inum:
                wr(b2, w2, 0)
                etc = n
                break
    if etc: break
assert etc, "entry not found"
# 2. a wrong link count on the root
b, w = iword(1, 1)
wr(b, w, rd(b, w) + 3)
# 3. INUM's first block marked free (one tryte of the bitmap)
blk = rd(*iword(inum, 8))
bb, k = bmap + blk // 2187, blk % 2187
word = rd(bb, k // 3)
tr = [0, 0, 0]
x = word
for i in range(3):
    r = x % 19683
    if r > 9841: r -= 19683
    tr[i] = r
    x = (x - r) // 19683
tr[k % 3] = 0
wr(bb, k // 3, tr[0] + tr[1] * 19683 + tr[2] * 19683 * 19683)
f.close()
print("corrupted: entry of", inum, "in dir", etc, "root nlink, block", blk)
