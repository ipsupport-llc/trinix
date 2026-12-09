#!/bin/sh
# tests/x86/smp/run.sh - suite x86smp: trinix on x86-64 boots in
# QEMU on 4 CPUs (the MADT count; APs by INIT-SIPI-SIPI through the
# trampoline in entry.tas) from a fresh disk image: nproc says 4
# and every CPU runs user code, as tests/smp checks on the other
# machines (docs/PORT-X86-64.md §3). The guest
# runs tests/x86/smp/profile on autologin and powers off; this
# script checks the console log.
cd "$(dirname "$0")/../../.."
O=out/test-x86smp
K=out/x86_64/kernel.elf
mkdir -p $O
[ -f $K ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL x86smp: no $K or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
cleanup() { rm -f $O/disk.img; }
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
    echo "x86smp: not run (no qemu-system-x86_64 or docker)"
    exit 0
fi
rm -rf $O/disk.img
MACHINE=x86_64 sh os/mkdisk.sh $O/disk.img > $O/mkdisk.log 2>&1 || { echo "FAIL x86smp: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $O/disk.img tests/lib/autologin /etc/autologin
printf 'console   /sbin/login      xterm   on\n' > $O/ttys
out/tfs put $O/disk.img $O/ttys /etc/ttys   # the autologin profile runs once: no ttyv logins here
out/tfs put $O/disk.img tests/x86/smp/profile /root/.profile
ARGS="-machine pc -smp 4 -m 256 -device virtio-blk-pci,drive=d0,disable-modern=true -device isa-debug-exit,iobase=0x501,iosize=0x04 -serial stdio -display none -no-reboot -monitor none"
if [ "$QEMU" = docker ]; then
    timeout 900 docker run --rm --platform linux/amd64 \
        -v "$PWD/out/x86_64:/k:ro" -v "$PWD/$O/disk.img:/disk.img" \
        x86qemu:test qemu-system-x86_64 $ARGS -drive file=/disk.img,if=none,id=d0,format=raw -kernel /k/kernel.elf \
        < /dev/null > $O/console.log 2>&1
else
    timeout 900 qemu-system-x86_64 $ARGS -drive file=$O/disk.img,if=none,id=d0,format=raw -kernel $K \
        < /dev/null > $O/console.log 2>&1
fi
tr -d '\r' < $O/console.log | sed 's/\x1b\[[0-9;]*[a-zA-Z]//g' > $O/console.txt
fail=0
check() {
    if grep -qF -- "$2" $O/console.txt; then echo "ok   $1"
    else echo "FAIL $1: missing '$2' (log $O/console.txt)"; fail=1; fi
}
check "the banner" "a Unix-like OS (x86_64)"
check "four CPUs are counted" "4 hart(s)"
check "the other CPUs start" "4 harts"
check "the root file system mounts" "root fs:"
check "three started CPUs came online" "online=3"
check "nproc says 4" "nproc=4"
# every CPU ran user code: its /proc/stat line has user+system ticks
for h in 0 1 2 3; do
    u=$(awk -v c="cpu$h" '$1 == c { print $2 + $4 }' $O/console.txt)
    if [ -n "$u" ] && [ "$u" -gt 0 ]; then echo "ok   cpu$h ran user code"
    else echo "FAIL cpu$h ran no user or system ticks ($u)"; fail=1; fi
done
n=$(grep -oE '[A-F] 2$' $O/console.txt | sort -u | wc -l | tr -d ' ')
if [ "$n" -eq 6 ]; then echo "ok   six spinners finished"
else echo "FAIL $n of 6 spinners finished"; fail=1; fi
check "the session completes" "SMP-DONE"
[ $fail -eq 0 ] && echo "x86smp: passed" || { echo "--- console (tail)"; tail -30 $O/console.txt; }
exit $fail
