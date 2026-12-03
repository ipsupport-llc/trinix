#!/bin/sh
# mkdisk.sh IMG [BLOCKS] - create a new, empty trinix disk image and
# install the system into it (os/install.sh). MACHINE picks the machine
# (trivm, the default; riscv64: a binary TFS, `tfs mkfs8`, 4096-byte
# blocks). BLOCKS defaults to 59049 blocks of 2187 trytes on trivm and
# 49152 of 4096 bytes (192 MB: room for /usr/src, make world and a
# second base tree that sysupdate writes) on riscv64, or
# $TRINIX_DISK_BLOCKS; `tfs grow`
# enlarges one later.
set -e
IMG=$1
if [ "${MACHINE:-trivm}" = trivm ]; then
    out/tfs mkfs $IMG.new ${2:-${TRINIX_DISK_BLOCKS:-59049}} 2187 out/kernel.trx
else
    out/tfs mkfs8 $IMG.new ${2:-${TRINIX_DISK_BLOCKS:-49152}} 4096 out/$MACHINE/kernel.elf
fi
sh os/install.sh $IMG.new
mv $IMG.new $IMG
