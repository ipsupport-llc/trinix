#!/bin/sh
# tests/x86/clock/run.sh - suite x86clock: the x86-64 RTC across
# reboots in QEMU (drive.py): an RTC in local time (-rtc
# base=localtime, the host's zone fixed at UTC-7) and rc.conf's
# rtc_offset, and the time set with date written back to the RTC.
# QEMU is qemu-system-x86_64 from PATH (no Docker fallback: the guest's
# reboots need the one QEMU process to keep its RTC), else not run.
cd "$(dirname "$0")/../../.."
O=out/test-x86clock
K=out/x86_64/kernel.elf
mkdir -p $O
[ -f $K ] && [ -f out/x86_64/bin/sh.elf ] || { echo "FAIL x86clock: no $K or world (make buildkernel buildworld TARGET=x86_64)"; exit 1; }
command -v qemu-system-x86_64 > /dev/null 2>&1 || { echo "x86clock: not run (no qemu-system-x86_64)"; exit 0; }
PORT=$((20000 + ($$ + 7) % 20000))
QPID=
cleanup() { [ -n "$QPID" ] && kill "$QPID" 2>/dev/null; rm -f $O/disk.img; }
trap cleanup EXIT INT TERM
MACHINE=x86_64 sh os/mkdisk.sh $O/disk.img > $O/mkdisk.log 2>&1 || { echo "FAIL x86clock: mkdisk"; cat $O/mkdisk.log; exit 1; }
# Etc/GMT+7 is UTC-7 all year (POSIX sign): QEMU's localtime RTC
TZ=Etc/GMT+7 qemu-system-x86_64 -machine q35 -m 256 -kernel $K -rtc base=localtime \
    -drive file=$O/disk.img,if=none,id=d0,format=raw -device virtio-blk-pci,drive=d0,disable-legacy=on \
    -serial telnet:127.0.0.1:$PORT,server -display none > $O/qemu.log 2>&1 &
QPID=$!
python3 -I tests/x86/clock/drive.py $PORT $(date +%s)
st=$?
[ $st -eq 0 ] && echo "x86clock: passed"
exit $st
