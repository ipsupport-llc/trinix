#!/bin/sh
# tests/isa/run.sh - bare-metal ISA tests: assemble, link raw at 0, run,
# compare console output with NAME.out and require exit code 0; for
# disk, also the emulator's $TRIVM_FLUSH_LOG (a flush with nothing
# written since the last one asks nothing of the host: "clean").
cd "$(dirname "$0")/../.."
O=out/test-isa
mkdir -p $O
out/tas -o $O/lib.o tests/isa/lib.tas || exit 1
fail=0
for src in tests/isa/*.tas; do
    n=$(basename "$src" .tas)
    [ "$n" = lib ] && continue
    out/tas -o $O/$n.o "$src" && out/tld -r -o $O/$n.trx $O/$n.o $O/lib.o || { echo "FAIL $n (build)"; fail=1; continue; }
    dd if=/dev/zero of=$O/disk.img bs=5832 count=4 2>/dev/null
    rm -f $O/flush.log
    TRIVM_FLUSH_LOG=$PWD/$O/flush.log out/trivm -c 4 -d $O/disk.img $O/$n.trx > $O/$n.got 2>&1
    rc=$?
    if [ $n = disk ] && [ "$(tr '\n' ' ' < $O/flush.log)" != "guest guest clean halt clean " ]; then
        echo "FAIL disk: the flush log: $(tr '\n' ' ' < $O/flush.log)"; fail=1
    fi
    if [ $rc -ne 0 ] || ! cmp -s $O/$n.got tests/isa/$n.out; then
        echo "FAIL $n (rc=$rc)"; diff $O/$n.got tests/isa/$n.out | head -20; fail=1
    else
        echo "ok   $n"
    fi
done
exit $fail
