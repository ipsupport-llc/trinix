#!/bin/sh
# tests/x86/disk/run.sh - suite x86disk: an x86-64 disk that boots
# by itself (docs/PORT-X86-64.md §1 stage 2): SeaBIOS loads our
# MBR, the second stage reads kernel slot A/B from the TFS
# partition over virtio-blk (modern-only, q35: Proxmox's shape),
# the kernel mounts the partition.
# No -kernel. Two boots of one image (tests/x86/disk/profile):
# the first kinstalls the kernel into slot B, the second must
# boot from B and find the trial confirmed good.
cd "$(dirname "$0")/../../.."
O=out/test-x86disk
mkdir -p $O
[ -f out/x86_64/boot/stage2.bin ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL x86disk: no boot loader or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
cleanup() { rm -f $O/disk.img $O/tfs.img; }
trap cleanup EXIT INT TERM
QEMU=
if command -v qemu-system-x86_64 > /dev/null 2>&1; then
    QEMU=native
elif command -v docker > /dev/null 2>&1; then
    if ! docker image inspect x86qemu:test > /dev/null 2>&1; then
        mkdir -p $O/qemuimg
        printf 'FROM alpine:latest\nRUN apk add --no-cache qemu-system-x86_64\n' > $O/qemuimg/Dockerfile
        docker build -q --platform linux/amd64 -t x86qemu:test $O/qemuimg > /dev/null 2>&1
    fi
    docker image inspect x86qemu:test > /dev/null 2>&1 && QEMU=docker
fi
if [ -z "$QEMU" ]; then
    echo "x86disk: not run (no qemu-system-x86_64 or docker)"
    exit 0
fi
rm -f $O/disk.img $O/tfs.img
MACHINE=x86_64 sh os/mkdisk.sh $O/tfs.img > $O/mkdisk.log 2>&1 || { echo "FAIL x86disk: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $O/tfs.img tests/lib/autologin /etc/autologin
printf 'console   /sbin/login      xterm   on\n' > $O/ttys
out/tfs put $O/tfs.img $O/ttys /etc/ttys   # the autologin profile runs once: no ttyv logins here
out/tfs put $O/tfs.img tests/x86/disk/profile /root/.profile
python3 os/boot/x86_64/mkboot.py $O/tfs.img $O/disk.img > $O/mkboot.log 2>&1 || { echo "FAIL x86disk: mkboot"; cat $O/mkboot.log; exit 1; }
ARGS="-machine q35 -smp 4 -m 256 -device virtio-blk-pci,drive=d0,disable-legacy=on -device isa-debug-exit,iobase=0x501,iosize=0x04 -serial stdio -display none -no-reboot -monitor none"
for boot in 1 2; do
    if [ "$QEMU" = docker ]; then
        timeout 900 docker run --rm --platform linux/amd64 \
            -v "$PWD/$O/disk.img:/disk.img" \
            x86qemu:test qemu-system-x86_64 $ARGS -drive file=/disk.img,if=none,id=d0,format=raw \
            < /dev/null > $O/console$boot.log 2>&1
    else
        timeout 900 qemu-system-x86_64 $ARGS -drive file=$O/disk.img,if=none,id=d0,format=raw \
            < /dev/null > $O/console$boot.log 2>&1
    fi
    tr -d '\r' < $O/console$boot.log | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console$boot.txt
done
fail=0
check() {   # check LOG TEXT LABEL
    if grep -qF -- "$2" $O/console$1.txt; then echo "ok   $3"
    else echo "FAIL $3: missing '$2' (log $O/console$1.txt)"; fail=1; fi
}
check 1 "trinix x86-64 loader" "the MBR and second stage ran"
check 1 "slot A: kernel loaded" "the loader read slot A"
check 1 "boot: slot A, generation 1" "the kernel knows its slot"
check 1 "root fs:" "the root file system mounts from the partition"
check 1 "DISK-START bootslot=A" "bootslot says A"
check 1 "KINSTALL-OK" "kinstall wrote slot B"
check 1 "DISK-REBOOT" "the first boot finished"
check 2 "slot B: new kernel, try 1 of 3" "the loader booted the trial"
check 2 "boot: slot B, generation 2" "the second boot runs slot B"
check 2 "DISK-START bootslot=B" "bootslot says B"
check 2 "slot B: good" "the trial is confirmed good"
check 2 "DISK-WRAP passes=3" "three whole-disk reads: the used index wraps past 65535"
check 2 "DISK-DONE" "the session completes"
[ $fail -eq 0 ] && echo "x86disk: passed" || { echo "--- console1 (tail)"; tail -20 $O/console1.txt; echo "--- console2 (tail)"; tail -20 $O/console2.txt; }
exit $fail
