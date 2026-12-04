#!/bin/sh
# mkdisk.sh IMG [BLOCKS] - create a new, empty trinix disk image and
# install the system into it (os/install.sh). MACHINE picks the machine
# (trivm, the default; riscv64: a binary TFS, `tfs mkfs8`, 4096-byte
# blocks). BLOCKS defaults to 59049 blocks of 2187 trytes on trivm and
# 49152 of 4096 bytes (192 MB: room for /usr/src, make world and a
# second base tree that sysupdate writes) on riscv64, or
# $TRINIX_DISK_BLOCKS; `tfs grow` (the launcher's `trinix grow`)
# enlarges one later. Inodes: 19683 on trivm (729 blocks of 27) and
# 16384 on riscv64 (911 blocks of 18): two base trees of about a
# thousand files, packages and a jail's copy of the base fit, and the
# table is about 1% of the disk.
set -e
IMG=$1
if [ "${MACHINE:-trivm}" = trivm ]; then
    out/tfs mkfs $IMG.new ${2:-${TRINIX_DISK_BLOCKS:-59049}} 19683 out/kernel.trx
else
    out/tfs mkfs8 $IMG.new ${2:-${TRINIX_DISK_BLOCKS:-49152}} 16384 out/$MACHINE/kernel.elf
fi
sh os/install.sh $IMG.new
mv $IMG.new $IMG
