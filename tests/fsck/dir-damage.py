"""Remove a unique directory's '..' and the entry naming another subtree."""
import struct
import sys

image, layout, parent, child, orphan = sys.argv[1:]
parent, child, orphan = map(int, (parent, child, orphan))
binary = layout == "riscv64"
bw, ipb, wu, entry = (512, 18, 8, 33) if binary else (729, 27, 3, 87)

with open(image, "r+b") as f:
    def read(block, word):
        f.seek(8 * (block * bw + word))
        v = struct.unpack("<q", f.read(8))[0]
        if binary:
            return v
        digit = (0, 1, -1, 0)
        return sum(digit[v >> (2 * i) & 3] * 3**i for i in range(27))

    def clear(block, word):
        f.seek(8 * (block * bw + word))
        f.write(bytes(8))

    superblock = read(0, 6)
    istart = read(superblock, 3)

    def inode(n, word):
        return read(istart + n // ipb, n % ipb * 27 + word)

    def clear_entry(d, target, start):
        size = inode(d, 2) // wu
        for off in range(start * entry, size, entry):
            assert off // bw < 16, "fixture needs direct blocks"
            b = inode(d, 8 + off // bw)
            if read(b, off % bw) == target:
                clear(b, off % bw)
                return
        raise RuntimeError(f"missing entry for {target} in directory {d}")

    clear_entry(child, parent, 1)
    clear_entry(parent, orphan, 2)
    clear(superblock, 8)
