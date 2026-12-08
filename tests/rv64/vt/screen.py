#!/usr/bin/env python3
"""tests/rv64/vt/screen.py SCROLL.ppm CYR.ppm FONT.hex - suite rv64vt's
pictures (QEMU's screendump of bochs-display, 1024x768) against the
font: every pixel of the cells checked is the glyph's (white on black,
the palette's 7 and 0).

SCROLL.ppm: after 100 lines on ttyv3, rows 45 and 46 read "line 98" and
"line 99" - the scan-out offset moved with the text, so the picture
shows what /proc/vt says. CYR.ppm: row 0 reads "Привет, мир" in the
loaded font."""
import sys

FG, BG = (0xaa, 0xaa, 0xaa), (0, 0, 0)


def ppm(path):
    data = open(path, "rb").read()
    parts, pos = [], 0
    while len(parts) < 4:                      # magic, width, height, maxval
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            pos = data.index(b"\n", pos) + 1
            continue
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        parts.append(data[pos:end])
        pos = end
    if parts[0] != b"P6":
        sys.exit("%s: not a P6 picture" % path)
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[pos + 1:]


def font(path):
    glyphs = {}
    for line in open(path):
        code, bits = line.strip().split(":")
        glyphs[int(code, 16)] = bytes.fromhex(bits)
    return glyphs


def check(path, glyphs, row, text):
    w, h, px = ppm(path)
    bad = []
    for col, ch in enumerate(text):
        g = glyphs[ord(ch)]
        for r in range(16):
            for b in range(8):
                x, y = col * 8 + b, row * 16 + r
                i = (y * w + x) * 3
                want = FG if g[r] & (0x80 >> b) else BG
                if tuple(px[i:i + 3]) != want:
                    bad.append((col, r, b))
    if bad:
        print("FAIL rv64vt: %s row %d is not %r (%d pixels differ, first at cell %d)" %
              (path, row, text, len(bad), bad[0][0]))
        return False
    print("ok   rv64vt: %s row %d shows %r pixel for pixel" % (path.split("/")[-1], row, text))
    return True


def main():
    glyphs = font(sys.argv[3])
    ok = check(sys.argv[1], glyphs, 45, "line 98")
    ok = check(sys.argv[1], glyphs, 46, "line 99") and ok
    ok = check(sys.argv[2], glyphs, 0, "Привет, мир") and ok
    sys.exit(0 if ok else 1)


main()
