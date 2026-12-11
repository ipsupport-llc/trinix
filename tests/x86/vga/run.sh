#!/bin/sh
# tests/x86/vga/run.sh - suite x86vga: the console Proxmox shows:
# the kernel's log and a login on the VGA text screen (vgacon.c)
# with the PS/2 keyboard (ps2kbd.c), and no serial port at all, as
# a VM made with Proxmox's defaults has none (a missing UART once
# read as endless console input and stopped the boot).
# QEMU runs with -vga std -display none; tests/x86/vga/drive.py
# types through QMP send-key and reads the screen back from
# 0xB8000 (pmemsave). The disk is modern-only virtio-blk on q35,
# so the whole Proxmox-default shape boots here at once.
cd "$(dirname "$0")/../../.."
O=out/test-x86vga
K=out/x86_64/kernel.elf
mkdir -p $O
[ -f $K ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL x86vga: no $K or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
if ! command -v qemu-system-x86_64 > /dev/null 2>&1; then
    echo "x86vga: not run (no qemu-system-x86_64)"
    exit 0
fi
# QMP on a socket in the suite's directory: a TCP port picked from the
# pid was sometimes another parallel suite's (QEMU then quit, and the
# driver waited on that suite's server)
QMP=$PWD/$O/qmp.sock
rm -f $QMP
cleanup() {
    if [ -n "$QPID" ]; then kill "$QPID" 2>/dev/null; fi
    rm -f $O/disk.img $QMP
}
trap cleanup EXIT INT TERM
MACHINE=x86_64 sh os/mkdisk.sh $O/disk.img > $O/mkdisk.log 2>&1 || { echo "FAIL x86vga: mkdisk"; cat $O/mkdisk.log; exit 1; }
qemu-system-x86_64 -machine q35 -m 256 -kernel $K \
    -drive file=$O/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,disable-legacy=on \
    -vga std -display none -serial none \
    -qmp unix:$QMP,server,nowait -no-reboot > $O/qemu.log 2>&1 &
QPID=$!
python3 -I tests/x86/vga/drive.py $QMP "$PWD/$O/screen.bin"
rc=$?
if [ $rc -ne 0 ]; then cat $O/qemu.log; fi
[ $rc -eq 0 ] && echo "x86vga: passed"
exit $rc
