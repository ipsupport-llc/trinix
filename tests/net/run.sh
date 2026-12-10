#!/bin/sh
# tests/net/run.sh - the NIC and the gateway behind it (docs/NET.md),
# bare metal on both machines: tests/net/guest.c is built with trc,
# linked with the compiler tests' crt (tests/cc/crt.tas, and
# tests/rv64/cc/crt.tas for riscv64) and run as
#   trivm [-m rv64] -n -N 0:7777 -B "UDP TCP CLOSED"
# against echo servers that tests/net/hosts.py runs on 127.0.0.1, so
# nothing leaves the host. The guest's report must match guest.out, and
# the host's client of the port forward must get its echo.
cd "$(dirname "$0")/../.."
O=out/test-net
mkdir -p $O
lib() { find os/lib/arch/trivm os/lib -maxdepth 1 -name $1 | head -1; }    # the trc runtime's sources
out/tas -o $O/crt.o tests/cc/crt.tas || exit 1
out/trc -o $O/rt.tas $(lib rt.c) && out/tas -o $O/rt.o $O/rt.tas || exit 1
out/trc -o $O/rt64.tas $(lib rt64.c) && out/tas -o $O/rt64.o $O/rt64.tas || exit 1
out/trc -o $O/guest.tas tests/net/guest.c && out/tas -o $O/guest.o $O/guest.tas &&
    out/tas -o $O/wfi.o tests/net/wfi.tas &&
    out/tld -o $O/guest.trx $O/crt.o $O/guest.o $O/wfi.o $O/rt.o $O/rt64.o || { echo "FAIL net (build)"; exit 1; }

out/tas --target=riscv64 -o $O/rvcrt.o tests/rv64/cc/crt.tas &&
    out/trc --target=riscv64 -I os/include -o $O/rvguest.tas tests/net/guest.c &&
    out/tas --target=riscv64 -o $O/rvguest.o $O/rvguest.tas &&
    out/tas --target=riscv64 -o $O/rvwfi.o tests/net/wfi-rv64.tas &&
    out/tld --target=riscv64 -o $O/guest.elf $O/rvcrt.o $O/rvguest.o $O/rvwfi.o || { echo "FAIL net (riscv64 build)"; exit 1; }

fail=0
# run MACHINE PROGRAM EMULATOR-FLAGS...: the guest against fresh echo
# servers (tests/net/hosts.py), and the host's client of the forward
run() {
    m=$1 prog=$2; shift 2
    rm -f $O/ports $O/fwd.result $O/fwd
    python3 -I tests/net/hosts.py $O > $O/ports &
    hosts=$!
    i=0
    while [ ! -s $O/ports ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
    read udp tcp closed < $O/ports
    # -N 0:7777: the emulator picks the host port and writes it to $O/fwd
    TRIVM_FORWARDS=$O/fwd TRIVM_DNS=127.0.0.1:$udp timeout -k 10 60 out/trivm "$@" -q -n -N 0:7777 -B "$udp $tcp $closed" \
        $prog < /dev/null > $O/$m.got 2>&1
    rc=$?
    i=0
    while [ ! -s $O/fwd.result ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
    kill $hosts 2>/dev/null
    wait $hosts 2>/dev/null
    fwdres=$(cat $O/fwd.result 2>/dev/null)
    if [ $rc -ne 0 ] || ! cmp -s $O/$m.got tests/net/guest.out; then
        echo "FAIL net on $m (rc=$rc)"; diff $O/$m.got tests/net/guest.out | head -30; fail=1
    else
        echo "ok   net guest on $m"
    fi
    if [ "$fwdres" != ok ]; then echo "FAIL net forward on $m (host side: ${fwdres:-no result})"; fail=1
    else echo "ok   net forward on $m (host side)"; fi
}
run trivm $O/guest.trx
run riscv64 $O/guest.elf -m rv64
exit $fail
