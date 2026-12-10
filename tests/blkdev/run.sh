#!/bin/sh
# tests/blkdev/run.sh - suite blkdev: os/kernel/blkdev.c's partitions
# (MBR, GPT) built for the host against tests/blkdev/kernel.h
cd "$(dirname "$0")/../.."
O=out/test-blkdev
mkdir -p $O
cp os/kernel/blkdev.c $O/blkdev.c       # its "kernel.h" is then tests/blkdev's, not os/kernel's
${CC:-cc} -w -I tests/blkdev -o $O/parts tests/blkdev/parts.c $O/blkdev.c || { echo "FAIL blkdev: build"; exit 1; }
out=$($O/parts 2>&1)
case "$out" in *"blkdev ok"*) echo "ok   blkdev: MBR, GPT, names, bounds, removal, numbers by slot and generation, busy, overlaps left out" ;; *) echo "FAIL blkdev: $out"; exit 1 ;; esac
