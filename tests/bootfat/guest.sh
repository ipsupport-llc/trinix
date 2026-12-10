#!/bin/sh
# tests/bootfat/guest.sh - suite rv64bootfat: bootfat(8) as trc builds it,
# in the riscv64 guest, on a FAT32 image file standing for a board's boot
# partition (BOOTFAT_DEV): put -k as sysupdate does it, then the bootfat
# service (/etc/rc.d/bootfat) settling a TRIALn both ways: the new
# kernel's slot booted (it stays, and TRIALn goes only once the system
# is up: kernel.bootok, here a file standing for it) and another slot
# booted (the running kernel comes back as Image and kinstall -r makes
# its slot active).
# The image is read back on the host by tests/bootfat/fat.py.
cd "$(dirname "$0")/../.."
N=rv64bootfat
O=out/test-$N
D=$O.img
rm -rf $O
mkdir -p $O
MACHINE=riscv64 TRINIX_NO_TRILM=1 sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
python3 -I - $O <<'PY' || { echo "FAIL $N: the FAT images"; exit 1; }
import sys
sys.path.insert(0, "tests/bootfat")
import fat
o = sys.argv[1]
old = bytes(range(256)) * 900 + b"old"
new = bytes(range(255, -1, -1)) * 1100 + b"new"
for name in ("fallback", "kept"):
    fat.mkfs(f"{o}/{name}.fat", 36, True, 1)
    fat.add_file(f"{o}/{name}.fat", "Image", old)
fat.mkfs(f"{o}/long.fat", 36, True, 1)
fat.add_file(f"{o}/long.fat", "vf2.dtb", old[:5000], short="VF2~1   DTB")   # as macOS wrote it on a board
open(f"{o}/dtb", "wb").write(old[:5000])
open(f"{o}/old", "wb").write(old)
open(f"{o}/new", "wb").write(new)
PY
for f in fallback.fat kept.fat long.fat new dtb; do out/tfs put $D $O/$f /tmp/$f; done
timeout 900 python3 -I tests/lib/drive.py -t 600 -- out/trivm -m rv64 --no-host-calls -d $D out/riscv64/bios.elf > $O/console.raw 2>&1 <<'EOS'
s=$(cat /proc/sys/kernel/bootslot); other=B; [ "$s" = B ] && other=A; echo "slot $s"
kinstall /boot/kernel.elf > /dev/null; kinstall -l | head -1
printf '%s\n' $other > /tmp/trial; BOOTFAT_DEV=/tmp/fallback.fat bootfat put TRIAL3 /tmp/trial; echo "trial $?"
BOOTFAT_DEV=/tmp/fallback.fat bootfat put -k Image /tmp/new; echo "put $?"
BOOTFAT_DEV=/tmp/fallback.fat bootfat ls
BOOTFAT_DEV=/tmp/fallback.fat sh /etc/rc.d/bootfat onestart; echo "fallback $?"
kinstall -l
printf '%s\n' $s > /tmp/trial; BOOTFAT_DEV=/tmp/kept.fat bootfat put TRIAL4 /tmp/trial; echo "trial2 $?"
BOOTFAT_DEV=/tmp/kept.fat bootfat put -k Image /tmp/new; echo "put2 $?"
echo 0 > /tmp/ok; BOOTFAT_BOOTOK=/tmp/ok BOOTFAT_DEV=/tmp/kept.fat sh /etc/rc.d/bootfat onestart; echo "kept $?"
BOOTFAT_DEV=/tmp/kept.fat bootfat ls | grep -c TRIAL4 | sed 's/^ */waiting /'
echo 1 > /tmp/ok; while BOOTFAT_DEV=/tmp/kept.fat bootfat ls | grep -q TRIAL4; do sleep 1; done; echo "confirmed 0"
BOOTFAT_DEV=/tmp/long.fat bootfat get vf2.dtb /tmp/got.dtb && cmp /tmp/got.dtb /tmp/dtb && echo "long get 0"
BOOTFAT_DEV=/tmp/long.fat bootfat put vf2.dtb /tmp/dtb 2> /dev/null; echo "long put $?"
BOOTFAT_DEV=/tmp/long.fat bootfat rm VF2.DTB; echo "long rm $?"
BOOTFAT_DEV=/tmp/long.fat bootfat ls | grep -c 'VF2' | sed 's/^ */long left /'
bootfat ls > /dev/null 2>&1; echo "no-board $?"
ls -d /var/db/bootfat /tmp/bootfat.* 2>/dev/null | wc -l | sed 's/^ */tmpdirs /'
sync
?^tmpdirs
shutdown 0
EOS
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' $O/console.raw > $O/console.log
for f in fallback.fat kept.fat long.fat; do out/tfs cat $D /tmp/$f > $O/got-$f; done
fail=0
for w in '^slot A$' '^running A, active B' '^put 0$' '^trial 0$' '^fallback 0$' '^running A, active A' '^slot B: bad' '^put2 0$' '^trial2 0$' '^kept 0$' '^waiting 1$' '^confirmed 0$' '^long get 0$' '^long put 1$' '^long rm 0$' '^long left 0$' '^no-board 1$' '^tmpdirs 0$'; do
    grep -q "$w" $O/console.log || { echo "FAIL $N: no '$w' in $O/console.log"; fail=1; }
done
python3 -I - $O <<'PY' || fail=1
import sys
sys.path.insert(0, "tests/bootfat")
import fat
o = sys.argv[1]
old, new = open(f"{o}/old", "rb").read(), open(f"{o}/new", "rb").read()
bad = 0
f = fat.Fat(f"{o}/got-fallback.fat")
f.check()
files = f.files()
if f.read("IMAGE") != old or "TRIAL3" in files:
    print("FAIL rv64bootfat: after a failed trial Image is not the old kernel again, or TRIAL stayed"); bad = 1
f = fat.Fat(f"{o}/got-kept.fat")
f.check()
files = f.files()
if f.read("IMAGE") != new or f.read("IMAGE.OLD") != old or "TRIAL4" in files:
    print("FAIL rv64bootfat: after a good trial Image is not the new kernel, Image.old the old, or TRIAL stayed"); bad = 1
f = fat.Fat(f"{o}/got-long.fat")
f.check()
if f.files() or f.live_long_names():
    print("FAIL rv64bootfat: rm by the long name left the file or its long-name entry"); bad = 1
sys.exit(bad)
PY
[ $fail -eq 0 ] && echo "ok   $N (bootfat built by trc: TRIALn then put -k; the bootfat service keeps a kernel whose slot booted once the system is up, else puts the running one back and kinstall -r reactivates its slot; no temporary left; get and rm by a long name, put refuses one)"
[ $fail -eq 0 ]
