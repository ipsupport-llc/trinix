#!/bin/sh
# tests/x86/sysupdate/run.sh - suite x86sysupdate: a binary update of
# the base on x86-64 (docs/PKG.md "The base set", sysupdate(8)), on
# the self-booting disk (our MBR and second stage, slots A/B). A disk
# at X.Y.0; the host's mirror offers X.Y.1 (pkg/mkbase.py from a
# second image). The first boot runs sysupdate: the idle tree and the
# kernel slot bound to it, on trial. The second boot (a new QEMU on
# the same disk) must run X.Y.1 from slot B and tree B, confirmed good,
# with an /etc edit and a file in /root still there, and sysupdate
# then says it is up to date. The checks ride on the console log
# (tests/x86/sysupdate/profile), no typing.
cd "$(dirname "$0")/../../.."
N=x86sysupdate
O=out/test-$N
M=x86_64
R=$(cat os/release)
mkdir -p $O
[ -f out/x86_64/boot/stage2.bin ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL $N: no boot loader or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
[ -f out/mirror/releases/$R/$M/index ] && [ -f out/pkg-key.pub ] || { echo "FAIL $N: no x86_64 index in out/mirror (make pkgmirror TARGET=x86_64)"; exit 1; }
if ! command -v qemu-system-x86_64 > /dev/null 2>&1; then
    echo "$N: not run (no qemu-system-x86_64)"
    exit 0
fi
cleanup() { rm -f $O/disk.img $O/tfs.img $O/next.img; if [ -n "$HTTPD" ]; then kill "$HTTPD" 2>/dev/null; fi; }
trap cleanup EXIT INT TERM
rm -rf $O/www $O/disk.img $O/tfs.img $O/next.img
# the mirror: the packages, and X.Y.1's base set from a second image
W=$O/www
mkdir -p $W/files $W/releases/$R/$M
cp out/mirror/releases/$R/$M/index out/mirror/releases/$R/$M/index.sig $W/releases/$R/$M/
cp out/mirror/files/*.tpk $W/files/
TRINIX_NO_TRILM=1 TRINIX_VERSION=$R.1 MACHINE=$M sh os/mkdisk.sh $O/next.img > $O/next.log 2>&1 || { echo "FAIL $N: mkdisk of X.Y.1"; cat $O/next.log; exit 1; }
python3 pkg/mkbase.py --machine $M --image $O/next.img $W > $O/mkbase.log 2>&1 || { echo "FAIL $N: mkbase"; cat $O/mkbase.log; exit 1; }
rm -f $O/port   # a port from the last run would end the wait at once
python3 -I tests/lib/httpdir.py $W > $O/port 2> $O/httpd.err &
HTTPD=$!
i=0; while [ ! -s $O/port ] && [ $i -lt 30 ]; do sleep 1; i=$((i + 1)); done   # up to 30 s: a loaded host starts python slowly (whole seconds: not every sleep takes 0.1)
PORT=$(head -1 $O/port)
[ -n "$PORT" ] || { echo "FAIL $N: the mirror server did not start"; cat $O/httpd.err; exit 1; }
# the disk: X.Y.0, self-booting
TRINIX_NO_TRILM=1 TRINIX_VERSION=$R.0 MACHINE=$M sh os/mkdisk.sh $O/tfs.img > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $O/tfs.img tests/lib/autologin /etc/autologin
printf 'console   /sbin/login      xterm   on\n' > $O/ttys
out/tfs put $O/tfs.img $O/ttys /etc/ttys
out/tfs put $O/tfs.img tests/x86/sysupdate/profile /root/.profile
printf 'mirror http://10.0.2.2:%s/\n' $PORT > $O/pkg.conf
out/tfs put $O/tfs.img $O/pkg.conf /etc/pkg.conf
python3 os/boot/x86_64/mkboot.py $O/tfs.img $O/disk.img > $O/mkboot.log 2>&1 || { echo "FAIL $N: mkboot"; cat $O/mkboot.log; exit 1; }
for boot in 1 2; do
    timeout 900 qemu-system-x86_64 -machine q35 -smp 2 -m 512 \
        -drive file=$O/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,disable-legacy=on \
        -netdev user,id=n0 -device virtio-net-pci,netdev=n0,disable-legacy=on \
        -device isa-debug-exit,iobase=0x501,iosize=0x04 -serial stdio -display none -no-reboot -monitor none \
        < /dev/null > $O/console$boot.log 2>&1
    tr -d '\r' < $O/console$boot.log | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console$boot.txt
done
fail=0
check() {   # check BOOT LABEL REGEX
    if grep -aq -- "$3" $O/console$1.txt; then echo "ok   $N: $2"
    else echo "FAIL $N: $2 (no '$3' in $O/console$1.txt)"; fail=1; fi
}
check 1 "the disk runs X.Y.0" "^TRINIX_VERSION=$R.0\$"
check 1 "from slot A and tree A" "^kernel.bootslot = A\$"
check 1 "sysupdate check sees X.Y.1" "^sysupdate: trinix $R.1 (.*) is available: sysupdate\$"
check 1 "it writes the idle tree" "^sysupdate: writing it into tree B\$"
check 1 "the kernel goes into slot B, on trial" "is in tree B, its kernel in slot B, on trial\$"
check 1 "the update's status is 0" "^update status 0\$"
check 1 "the first boot finishes" "^SU-REBOOT\$"
check 2 "the loader tries slot B" "slot B: new kernel, try 1 of 3"
check 2 "the second boot runs X.Y.1" "^TRINIX_VERSION=$R.1\$"
check 2 "from kernel slot B" "^kernel.bootslot = B\$"
check 2 "and base tree B" "^kernel.basetree = B\$"
check 2 "init confirmed it" "slot B reached a good start"
check 2 "a file in /root stays" "^mine\$"
check 2 "an /etc edit stays" "^1\$"
check 2 "sysupdate with nothing newer says so" "^sysupdate: trinix $R.1 is up to date"
check 2 "the session completes" "^SU-DONE\$"
[ $fail -eq 0 ] && echo "$N: passed" || { echo "--- console1 (tail)"; tail -15 $O/console1.txt; echo "--- console2 (tail)"; tail -15 $O/console2.txt; }
exit $fail
