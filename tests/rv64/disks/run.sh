#!/bin/sh
# tests/rv64/disks/run.sh - suite rv64disks: an NVMe drive on QEMU virt's
# PCIe (nvme.c through pci.c's driver table), its GPT made by fdisk(8),
# a TFS made by newfs(8), mount(8) and umount, /etc/fstab and mount -a,
# devfs's names, df; the host then checks the GPT (CRC32s, both copies)
# and the new TFS (tfs fsck), and a second boot runs the system from the
# drive (root=nvme0n1p2, no RAM disk).
set -u
cd "$(dirname "$0")/../../.."
O=out/test-rv64disks
V=out/riscv64/virt
QEMU=${QEMU_RISCV64:-qemu-system-riscv64}
BIOS=${OPENSBI_RISCV64:-}
if [ -z "$BIOS" ]; then
    for f in /usr/lib/riscv64-linux-gnu/opensbi/generic/fw_dynamic.bin \
        /usr/share/opensbi/generic/fw_dynamic.bin \
        /usr/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin \
        /opt/homebrew/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin; do
        if [ -r "$f" ]; then BIOS=$f; break; fi
    done
fi
command -v "$QEMU" >/dev/null || { echo "skip rv64disks (no qemu-system-riscv64)"; exit 0; }
[ -r "$BIOS" ] || { echo "skip rv64disks (no OpenSBI fw_dynamic.bin)"; exit 0; }
rm -rf $O
mkdir -p $O
trap 'rm -f $O/*.img' EXIT INT TERM
${MAKE:-make} -s TARGET=riscv64 "$V/Image" || { echo "FAIL rv64disks: build"; exit 1; }
MACHINE=riscv64 sh os/mkdisk.sh $O/root.img > $O/mkdisk.log 2>&1 || { echo "FAIL rv64disks: mkdisk"; cat $O/mkdisk.log; exit 1; }
python3 -c "open('$O/nvme.img', 'wb').truncate(1024 * 1024 * 1024)"   # 1 GiB, sparse

run_qemu()
{
    log=$1 append=$2 initrd=$3
    python3 -I tests/lib/drive.py -t 120 -- "$QEMU" -M virt -m 512M -smp 1 \
        -display none -serial stdio -no-reboot -bios "$BIOS" \
        -kernel "$V/Image" $initrd -append "$append" \
        -drive if=none,id=n1,format=raw,file=$O/nvme.img -device nvme,serial=trinixtest,drive=n1 \
        >"$log" 2>&1
}

fail=0
ok() { echo "ok   rv64disks: $1"; }
bad() { echo "FAIL rv64disks: $1"; fail=1; }
has() { if grep -Eq -- "$2" "${3:-$O/make.log}"; then ok "$1"; else bad "$1 (no /$2/ in ${3:-$O/make.log})"; fi; }

# 1: partition, make, mount (RAM disk root)
run_qemu $O/make.log 'single' "-initrd $O/root.img" <<'EOS'
?Type 'help'
fdisk /dev/nvme0n1
?no partition table
fdisk /dev/nvme0n1 init
?GPT
fdisk /dev/nvme0n1 add 64M fat
?fat \(basic
fdisk /dev/nvme0n1 add 400M tfs
fdisk /dev/nvme0n1 add tfs
?  3  
fdisk /dev/nvme0n1 add 1M; echo "add-full $?"
?^add-full
ls /dev | tr '\n' ' '; echo; echo LSDONE
?^LSDONE
newfs /dev/nvme0n1p3 > /dev/null; echo "newfs $?"
?^newfs
mkdir -p /data; mount /dev/nvme0n1p3 /data; echo "mount $?"
?^mount
echo hello-nvme > /data/hello; mkdir /data/d; cp /bin/sh /data/d/sh; cmp /bin/sh /data/d/sh && echo "copied"
?^copied
mount | grep data; df /data | tail -1
?nvme0n1p3
ln /data/hello /tmp/x; echo "ln-across $?"
?^ln-across
cd /data/d; umount /data; echo "umount-busy $?"; cd /
?^umount-busy
dd if=/dev/zero of=/dev/nvme0n1p3 bs=512 count=1 2>/dev/null; echo "raw-busy $?"
?^raw-busy
umount /data; echo "umount $?"
?^umount
fsck -f /dev/nvme0n1p3; echo "fsck $?"
?^fsck
echo "/dev/nvme0n1p3 /data tfs rw 0 2" > /etc/fstab; mount -a; echo "mount-a $?"; cat /data/hello
?^hello-nvme
umount -a; echo "umount-a $?"
?^umount-a
dd if=/dev/zero of=/dev/nvme0n1p2 bs=4096 count=1 2>/dev/null; echo "raw-free $?"
?^raw-free
shutdown 0
?trinix: shutdown
EOS
[ $? -eq 0 ] || bad "the first boot (see $O/make.log)"
has "the NVMe drive found on virt's PCIe" 'nvme0n1: .*NVMe .*1024 MB'
has "an empty drive has no table" 'no partition table'
has "fdisk add: three partitions" '^  3  .*tfs'
has "fdisk add: no room left" '^add-full 1'
has "devfs: the partitions appear at once" 'nvme0n1 nvme0n1p1 nvme0n1p2 nvme0n1p3'
has "newfs" '^newfs 0'
has "mount" '^mount 0'
has "a file copied onto it" '^copied'
has "mount lists it" '^/dev/nvme0n1p3 on /data type tfs \(rw\)'
has "df names it" '^/dev/nvme0n1p3 '
has "ln across file systems: EXDEV" '^ln-across 1'
has "umount while in use: refused" '^umount-busy 1'
has "raw write to a mounted partition: refused" '^raw-busy 1'
# not at the line's start: the kernel's "/data unmounted" lands in the
# echo of the next command typed ahead, and the status after it
has "umount" 'umount 0'
has "fsck -f of the new file system" '^fsck 0'
has "fstab and mount -a" '^mount-a 0'
has "umount -a" '^umount-a 0'
has "raw write to an unmounted partition" '^raw-free 0'

# the host: the GPT's CRCs and both copies, and the TFS on p3
python3 - $O/nvme.img > $O/gpt.log 2>&1 <<'PY' && ok "GPT: headers and entries, CRC32s, backup" || bad "GPT (see $O/gpt.log)"
import sys, struct, zlib
d = open(sys.argv[1], "rb")
size = d.seek(0, 2) // 512
def sec(n, k=1): d.seek(n * 512); return d.read(512 * k)
mbr = sec(0)
assert mbr[510:512] == b"\x55\xaa" and mbr[446 + 4] == 0xee, "protective MBR"
for h_lba, other in ((1, size - 1), (size - 1, 1)):
    h = sec(h_lba)
    assert h[:8] == b"EFI PART", "signature"
    hs = struct.unpack_from("<I", h, 12)[0]
    crc = struct.unpack_from("<I", h, 16)[0]
    assert zlib.crc32(h[:16] + b"\0\0\0\0" + h[20:hs]) & 0xffffffff == crc, "header CRC"
    my, alt, first, last = struct.unpack_from("<QQQQ", h, 24)
    assert my == h_lba and alt == other, "header positions"
    lba, n, esz, ecrc = struct.unpack_from("<QIII", h, 72)
    ents = sec(lba, n * esz // 512)
    assert zlib.crc32(ents) & 0xffffffff == ecrc, "entries CRC"
    parts = [struct.unpack_from("<QQ", ents, i * esz + 32) for i in range(n) if any(ents[i * esz:i * esz + 16])]
    assert len(parts) == 3, parts
    for a, b in parts: assert first <= a <= b <= last and a % 2048 == 0, (a, b)
print("gpt ok")
PY
python3 - $O/nvme.img $O/p3.img <<'PY'
import sys, struct
d = open(sys.argv[1], "rb"); d.seek(2 * 512); ents = d.read(128 * 128)
a, b = struct.unpack_from("<QQ", ents, 2 * 128 + 32)
d.seek(a * 512); open(sys.argv[2], "wb").write(d.read((b - a + 1) * 512))
PY
out/tfs fsck $O/p3.img > $O/tfsck.log 2>&1 && ok "the host's tfs fsck passes newfs's TFS" || bad "tfs fsck of p3 (see $O/tfsck.log)"
[ "$(out/tfs cat $O/p3.img /hello 2>/dev/null)" = hello-nvme ] && ok "the host reads the file written in trinix" || bad "the host cannot read /hello on p3"

# 2: the whole system from the drive: the root image into p2
python3 - $O/nvme.img $O/root.img <<'PY'
import sys, struct
d = open(sys.argv[1], "r+b"); d.seek(2 * 512); ents = d.read(128 * 128)
a, b = struct.unpack_from("<QQ", ents, 1 * 128 + 32)
root = open(sys.argv[2], "rb").read()
assert len(root) <= (b - a + 1) * 512
d.seek(a * 512); d.write(root)
PY
run_qemu $O/root.log 'single root=nvme0n1p2' '' <<'EOS'
?Type 'help'
mount | head -1; df / | tail -1
?nvme0n1p2
cat /proc/partitions | grep nvme0n1p2
?nvme0n1p2
echo written-on-nvme-root > /root/f; sync; cat /root/f
?^written-on-nvme-root
shutdown 0
?trinix: shutdown
EOS
[ $? -eq 0 ] || bad "the boot from the drive (see $O/root.log)"
has "root=nvme0n1p2: the root disk" 'root disk: nvme0n1p2' $O/root.log
has "the root grows to its partition" 'root fs: grew from' $O/root.log
has "mount shows the root on nvme0n1p2" '^/dev/nvme0n1p2 on / type tfs' $O/root.log
has "a file written on the NVMe root" '^written-on-nvme-root' $O/root.log

# 3: a USB stick beside the NVMe drive (usb-storage behind qemu-xhci, as
# the usb suite's sticks): an MBR, a FAT32 and a TFS partition, lsblk's
# tree, a noauto fstab entry mounted by name, bootfat on the FAT part,
# and the stick pulled while its TFS is mounted (mon:stdio: device_del
# on the monitor half), which must not panic the kernel: the mount
# turns read-only, reads give zeros, umount -f detaches.
python3 -c "open('$O/stick.img', 'wb').truncate(96 * 1024 * 1024)"
python3 -I tests/lib/drive.py -t 120 -- "$QEMU" -M virt -m 512M -smp 1 \
    -display none -serial mon:stdio -no-reboot -bios "$BIOS" \
    -kernel "$V/Image" -initrd $O/root.img -append 'single' \
    -drive if=none,id=n1,format=raw,file=$O/nvme.img -device nvme,serial=trinixtest,drive=n1 \
    -device qemu-xhci -drive if=none,id=usbd,format=raw,file=$O/stick.img \
    -device usb-storage,drive=usbd,id=stick >"$O/usb.log" 2>&1 <<'EOS'
?usbmsc: .*/dev/sda
?Type 'help'
fdisk /dev/sda init mbr
?MBR
fdisk /dev/sda add 40M fat
?FAT32
fdisk /dev/sda add tfs
?tfs \(type 83\)
newfs_msdos -L STICK /dev/sda1; echo "mkfat $?"
?^mkfat
newfs /dev/sda2 > /dev/null; echo "mktfs $?"
?^mktfs
lsblk -f; echo LSB""LK
?^LSBLK
lsblk -n | head -1 | grep -q NAME || echo NO""HDR
?^NOHDR
mkdir -p /stick; echo "/dev/sda2 /stick tfs rw,noauto 0 0" >> /etc/fstab
mount /stick; echo "mount-fstab $?"
?^mount-fstab
echo on-the-stick > /stick/f; umount /stick; mount /dev/sda2 /stick; echo "mount2 $?"
?^mount2
bootfat -f /dev/sda1 put WARMUP.TXT /etc/motd; echo "bfput $?"
?^bfput
bootfat -f /dev/sda1 ls | tr -s ' '
?WARMUP.TXT
bootfat -f /dev/sda1 get warmup.txt /tmp/wg; cmp /etc/motd /tmp/wg && echo "BFBACK"
?^BFBACK
^A
cdevice_del stick
^Ac
?the disk under /stick went away
test "$(cat /stick/f 2>/dev/null | od -An -tx1 | tr -d ' \n0')" = "" && echo "READS""-DEAD"
?^READS-DEAD
echo x > /stick/g; echo "write-ro $?"
?^write-ro
umount -f /stick; echo "umount-f $?"
?^umount-f
test "$(mount | grep -c sda)" = 0 && echo MNT""GONE
?^MNTGONE
test -z "$(ls /dev | grep sda)" && echo DEV""GONE
?^DEVGONE
shutdown 0
?trinix: shutdown
EOS
[ $? -eq 0 ] || bad "the USB boot (see $O/usb.log)"
has "the stick found as sda" 'usbmsc: .*/dev/sda' $O/usb.log
has "fdisk init mbr" '/dev/sda: .*sectors of 512 bytes.*MBR' $O/usb.log
has "an MBR FAT32 partition" '0c FAT32' $O/usb.log
has "an MBR tfs partition" 'tfs \(type 83\)' $O/usb.log
has "newfs_msdos on sda1" '^mkfat 0' $O/usb.log
has "newfs on sda2" '^mktfs 0' $O/usb.log
has "lsblk -f: the stick's tree" 'sda1.*part vfat.*STICK' $O/usb.log
has "lsblk -f: the TFS partition" 'sda2.*part tfs' $O/usb.log
has "lsblk -f: the NVMe drive's tree" '^nvme0n1 .*disk' $O/usb.log
has "lsblk -n: no header" 'NOHDR' $O/usb.log
has "mount by its fstab entry, by name" '^mount-fstab 0' $O/usb.log
has "mounted again by the device" '^mount2 0' $O/usb.log
has "bootfat put on the FAT partition" '^bfput 0' $O/usb.log
has "bootfat get reads it back" '^BFBACK' $O/usb.log
has "the pull is reported" 'the disk under /stick went away' $O/usb.log
has "a read of the mounted file fails or gives zeros" '^READS-DEAD' $O/usb.log
has "a write to the read-only file system fails" '^write-ro 1' $O/usb.log
has "umount -f detaches the dead mount" '^umount-f 0' $O/usb.log
has "mount shows it gone" 'MNTGONE' $O/usb.log
has "/dev shows it gone" 'DEVGONE' $O/usb.log
exit $fail
