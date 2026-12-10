#!/bin/sh
# Compare a portable script with dash, then run it on both machines.
cd "$(dirname "$0")/../.." || exit 1
root=$PWD
O=out/test-sh${SUITE_MACHINES:+-$(echo $SUITE_MACHINES | tr " " -)}
mkdir -p "$O/ref"
suite=$root/tests/sh/cases.sh
# tests/sh/want.txt is dash's output, kept so that the suite runs
# without dash too; with dash it is checked against a fresh run
ref=${SH_REFERENCE:-dash}
if command -v "$ref" >/dev/null; then
    (cd "$O/ref" && "$ref" "$suite" "$ref") > "$O/want" 2> "$O/reference.err" || exit 1
    if ! cmp -s "$O/want" tests/sh/want.txt; then
        echo "FAIL sh: $ref's output differs from tests/sh/want.txt (cases.sh changed? update it):"
        diff -u tests/sh/want.txt "$O/want"
        exit 1
    fi
else
    cp tests/sh/want.txt "$O/want"
fi
r=0
for machine in ${SUITE_MACHINES:-trivm riscv64}; do   # run-all: sh and rv64sh
    case $machine in
    trivm) flags=; bios=out/bios.trx ;;
    riscv64) flags="-m rv64 --no-host-calls"; bios=out/riscv64/bios.elf ;;
    esac
    img=out/test-sh-$machine.img
    trap 'rm -f "$img" "$img.new"' EXIT
    MACHINE=$machine sh os/mkdisk.sh "$img" > "$O/$machine.disk.log" 2>&1 &&
    out/tfs put "$img" tests/lib/autologin /etc/autologin &&
    out/tfs put "$img" "$suite" /tmp/cases.sh &&
    timeout -k 10 120 out/trivm $flags -q -d "$img" "$bios" > "$O/$machine.console" 2>&1 <<'EOS'
mkdir /tmp/sh-test
cd /tmp/sh-test
sh /tmp/cases.sh sh > got 2> err
shutdown $?
EOS
    code=$?
    out/tfs cat "$img" /tmp/sh-test/got > "$O/$machine.got" 2>/dev/null
    out/tfs cat "$img" /tmp/sh-test/err > "$O/$machine.err" 2>/dev/null
    if [ "$code" -eq 0 ] && cmp -s "$O/want" "$O/$machine.got"; then
        echo "ok   sh on $machine"
    else
        echo "FAIL sh on $machine (console $O/$machine.console)"
        diff -u "$O/want" "$O/$machine.got"
        r=1
    fi
    rm -f "$img" "$img.new"
    trap - EXIT
done
exit "$r"
