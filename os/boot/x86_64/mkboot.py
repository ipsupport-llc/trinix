#!/usr/bin/env python3
# mkboot.py TFS.img OUT.img - wrap a bare TFS image (os/mkdisk.sh
# MACHINE=x86_64) into a disk that boots by itself on a PC BIOS
# (SeaBIOS in Proxmox and QEMU; docs/PORT-X86-64.md §1):
#
#   sector 0        our MBR (os/boot/x86_64/mbr.tas) with one
#                   bootable partition, type 0x9F
#   sectors 1..128  the second stage (stage2.tas + loader.c),
#                   zero-padded: the reserved area
#   sector 2048..   the TFS image as partition 1 (its boot block,
#                   kernel slots A and B and file system unchanged;
#                   the kernel's disk driver and the loader both
#                   find it through the partition table)
#
# The binaries default to out/x86_64/boot/{mbr,stage2}.bin (make
# buildkernel TARGET=x86_64); MBR_BIN and STAGE2_BIN override.
import os
import struct
import sys

SECT = 512
PART_LBA = 2048          # the 1 MiB boundary every tool expects
STAGE2_SECTORS = 128     # what the MBR loads (mbr.tas)
TYPE = 0x9F              # the partition type mkboot writes (disk.c, loader.c)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.splitlines()[1])
    tfs = open(sys.argv[1], "rb").read()
    mbr = bytearray(open(os.environ.get("MBR_BIN", "out/x86_64/boot/mbr.bin"), "rb").read())
    stage2 = open(os.environ.get("STAGE2_BIN", "out/x86_64/boot/stage2.bin"), "rb").read()
    if len(mbr) != SECT or mbr[510:512] != b"\x55\xaa":
        sys.exit("mkboot: the MBR is not one boot sector")
    if len(stage2) > STAGE2_SECTORS * SECT:
        sys.exit("mkboot: stage2 is %d bytes, over the %d the MBR loads" % (len(stage2), STAGE2_SECTORS * SECT))
    if len(tfs) % SECT or struct.unpack_from("<q", tfs, 0)[0] != 4782969:
        sys.exit("mkboot: %s is not a TFS image (no boot block)" % sys.argv[1])
    # partition entry 1: bootable, dummy CHS (LBA is what is read), the TFS
    nsect = len(tfs) // SECT
    mbr[446:462] = struct.pack("<B3sB3sII", 0x80, b"\x00\x02\x00", TYPE, b"\xfe\xff\xff", PART_LBA, nsect)
    img = bytearray((PART_LBA + nsect) * SECT)
    img[0:SECT] = mbr
    img[SECT:SECT + len(stage2)] = stage2
    img[PART_LBA * SECT:] = tfs
    out = sys.argv[2] + ".new"
    with open(out, "wb") as f:
        f.write(img)
    os.rename(out, sys.argv[2])
    print("mkboot: %s: MBR + stage2 (%d bytes) + TFS (%d sectors at %d)" % (sys.argv[2], len(stage2), nsect, PART_LBA))


if __name__ == "__main__":
    main()
