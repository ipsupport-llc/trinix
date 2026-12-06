#!/bin/sh
# tests/bpf/run.sh [trivm|riscv64] - /dev/bpf in the emulator's user
# network: cloning opens and ioctls, record layout, filters, buffering,
# timeout/immediate/non-blocking reads, poll, injection, loopback
# directions, drops, and root-only access (os/tests/bpftest.c).
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=bpf; D=out/test-bpf.img; emu="-c 2"; boot=out/bios.trx; t=120 ;;
riscv64) N=rv64bpf; D=out/test-rv64bpf.img; emu="-m rv64 --no-host-calls -c 2"; boot=out/riscv64/bios.elf; t=240 ;;
*) exit 2 ;;
esac
fail=0
MACHINE=$M sh os/mkdisk.sh $D >/dev/null || { echo "FAIL $N: mkdisk"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
script='ifconfig eth0 10.0.2.15 netmask 255.255.255.0 up
ifconfig eth0 | grep -q "inet " && echo ip-up
?^ip-up
bpftest; echo "status $?"
?^status
shutdown 0'
got=$(printf '%s\n' "$script" | python3 -I tests/lib/drive.py -t $t -- out/trivm $emu -n -d $D $boot 2>&1)
plain=$(printf '%s\n' "$got" | sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/^[^ ]*[$#] //')
printf '%s\n' "$plain" | grep -qxF 'bpftest: ok' || { echo "FAIL $N: bpftest"; fail=1; }
printf '%s\n' "$plain" | grep -qxF 'status 0' || { echo "FAIL $N: exit status"; fail=1; }
[ $fail -eq 0 ] || printf '%s\n' "$got" | tail -80
rm -f $D $D.new
[ $fail -eq 0 ] && echo "ok   $N (BPF ioctls, records, filters, timeout, immediate, poll, write, drops, loopback, permissions)"
[ $fail -eq 0 ]
