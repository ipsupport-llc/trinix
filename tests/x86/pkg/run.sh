#!/bin/sh
# tests/x86/pkg/run.sh - suite x86pkg: packages on x86-64. The disk
# comes with the default packages (pkg/stage.sh from out/mirror's
# x86_64 index); in QEMU the guest updates its index from the host's
# copy of that mirror over the virtio-net card, installs hello and
# iperf3 and runs them, and sysupdate finds the x86_64 base set. The
# checks ride on the console log (tests/x86/pkg/profile), no typing.
cd "$(dirname "$0")/../../.."
O=out/test-x86pkg
K=out/x86_64/kernel.elf
R=$(sed -n 's/^release *//p' out/mirror/releases/*/x86_64/index 2>/dev/null | head -1)
mkdir -p $O
[ -f $K ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL x86pkg: no $K or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
[ -n "$R" ] || { echo "FAIL x86pkg: no x86_64 index in out/mirror (make pkgmirror TARGET=x86_64)"; exit 1; }
if ! command -v qemu-system-x86_64 > /dev/null 2>&1; then
    echo "x86pkg: not run (no qemu-system-x86_64)"
    exit 0
fi
cleanup() { rm -f $O/disk.img; if [ -n "$HTTPD" ]; then kill "$HTTPD" 2>/dev/null; fi; }
trap cleanup EXIT INT TERM
rm -rf $O/disk.img $O/mirror
cp -R out/mirror $O/mirror
# the base set for sysupdate check, when the tree has none yet
[ -f $O/mirror/releases/$R/x86_64/base ] || python3 pkg/mkbase.py --machine x86_64 $O/mirror > $O/mkbase.log 2>&1 || { echo "FAIL x86pkg: mkbase"; cat $O/mkbase.log; exit 1; }
rm -f $O/port   # a port from the last run would end the wait at once
python3 -I tests/lib/httpdir.py $O/mirror > $O/port 2> $O/httpd.err &
HTTPD=$!
i=0; while [ ! -s $O/port ] && [ $i -lt 30 ]; do sleep 1; i=$((i + 1)); done   # up to 30 s: a loaded host starts python slowly (whole seconds: not every sleep takes 0.1)
PORT=$(head -1 $O/port)
[ -n "$PORT" ] || { echo "FAIL x86pkg: the mirror server did not start"; cat $O/httpd.err; exit 1; }
MACHINE=x86_64 sh os/mkdisk.sh $O/disk.img > $O/mkdisk.log 2>&1 || { echo "FAIL x86pkg: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $O/disk.img tests/lib/autologin /etc/autologin
printf 'console   /sbin/login      xterm   on\n' > $O/ttys
out/tfs put $O/disk.img $O/ttys /etc/ttys   # the autologin profile runs once: no ttyv logins here
out/tfs put $O/disk.img tests/x86/pkg/profile /root/.profile
printf 'mirror http://10.0.2.2:%s/\n' $PORT > $O/pkg.conf
out/tfs put $O/disk.img $O/pkg.conf /etc/pkg.conf
timeout 900 qemu-system-x86_64 -machine q35 -m 512 -smp 2 -kernel $K \
    -drive file=$O/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,disable-legacy=on \
    -netdev user,id=n0 -device virtio-net-pci,netdev=n0,disable-legacy=on \
    -device isa-debug-exit,iobase=0x501,iosize=0x04 -serial stdio -display none -no-reboot -monitor none \
    < /dev/null > $O/console.log 2>&1
tr -d '\r' < $O/console.log | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console.txt
fail=0
check() {   # check LABEL TEXT
    if grep -qF -- "$2" $O/console.txt; then echo "ok   $1"
    else echo "FAIL $1: missing '$2' (log $O/console.txt)"; fail=1; fi
}
check "the disk has the default packages" "DEFAULT-KILO"
check "pkg update takes the x86_64 index" "x86_64: "
check "pkg update succeeds" "PKG-UPDATED"
check "pkg installs hello and iperf3" "PKG-INSTALLED"
check "the installed hello runs" "hello, world"
check "the installed iperf3 runs" "iperf 3."
check "sysupdate finds the x86_64 base set" "sysupdate: trinix "
check "the session completes" "PKG-DONE"
[ $fail -eq 0 ] && echo "x86pkg: passed" || { echo "--- console (tail)"; tail -25 $O/console.txt; }
exit $fail
