#!/bin/sh
# tests/x86/scsi/run.sh - suite x86scsi: the self-booting disk on
# Proxmox's default disk controller, "VirtIO SCSI single"
# (virtio-scsi-pci, modern only, q35): SeaBIOS loads our MBR off
# the SCSI disk, the second stage reads kernel slot A over
# virtio-scsi (loader.c), and the kernel mounts the same disk as
# its root (disk_scsi.c). Two boots of one image
# (tests/x86/scsi/profile): a file written in the first must be
# read back in the second.
cd "$(dirname "$0")/../../.."
O=out/test-x86scsi
mkdir -p $O
[ -f out/x86_64/boot/stage2.bin ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL x86scsi: no boot loader or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
cleanup() { rm -f $O/disk.img $O/tfs.img; }
trap cleanup EXIT INT TERM
if ! command -v qemu-system-x86_64 > /dev/null 2>&1; then
    echo "x86scsi: not run (no qemu-system-x86_64)"
    exit 0
fi
rm -f $O/disk.img $O/tfs.img
MACHINE=x86_64 sh os/mkdisk.sh $O/tfs.img > $O/mkdisk.log 2>&1 || { echo "FAIL x86scsi: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $O/tfs.img tests/lib/autologin /etc/autologin
printf 'console   /sbin/login      xterm   on\n' > $O/ttys
out/tfs put $O/tfs.img $O/ttys /etc/ttys   # the autologin profile runs once: no ttyv logins here
out/tfs put $O/tfs.img tests/x86/scsi/profile /root/.profile
python3 os/boot/x86_64/mkboot.py $O/tfs.img $O/disk.img > $O/mkboot.log 2>&1 || { echo "FAIL x86scsi: mkboot"; cat $O/mkboot.log; exit 1; }
for boot in 1 2; do
    timeout 900 qemu-system-x86_64 -machine q35 -m 256 \
        -device virtio-scsi-pci,id=scsi0,disable-legacy=on \
        -drive file=$O/disk.img,if=none,id=d0,format=raw -device scsi-hd,drive=d0,bus=scsi0.0 \
        -device isa-debug-exit,iobase=0x501,iosize=0x04 -serial stdio -display none -no-reboot -monitor none \
        < /dev/null > $O/console$boot.log 2>&1
    tr -d '\r' < $O/console$boot.log | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console$boot.txt
done
fail=0
check() {   # check LOG TEXT LABEL
    if grep -qF -- "$2" $O/console$1.txt; then echo "ok   $3"
    else echo "FAIL $3: missing '$2' (log $O/console$1.txt)"; fail=1; fi
}
check 1 "trinix x86-64 loader" "the MBR and second stage ran off the SCSI disk"
check 1 "slot A: kernel loaded" "the loader read slot A over virtio-scsi"
check 1 "root fs:" "the kernel mounts its root over virtio-scsi"
check 1 "SCSI-WROTE" "the first boot wrote through the controller"
check 2 "SCSI-READ-BACK scsi-persist-42" "the second boot reads it back"
check 2 "SCSI-DONE" "the session completes"
[ $fail -eq 0 ] && echo "x86scsi: passed" || { echo "--- console1 (tail)"; tail -20 $O/console1.txt; echo "--- console2 (tail)"; tail -20 $O/console2.txt; }
exit $fail
