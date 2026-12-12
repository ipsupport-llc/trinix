#!/bin/sh
# tests/cc/run.sh - differential compiler tests: every test is built with
# the host cc (reference output) and with trc -> tas -> tld -> trivm.
cd "$(dirname "$0")/../.."
O=out/test-cc
mkdir -p $O
# the trc runtime, wherever it is under os/lib (docs/ARCH.md step C1)
lib() { find os/lib/arch/trivm os/lib -maxdepth 1 -name $1 | head -1; }
out/tas -o $O/crt.o tests/cc/crt.tas || exit 1
out/trc -o $O/rt.tas $(lib rt.c) && out/tas -o $O/rt.o $O/rt.tas || exit 1
out/trc -o $O/rt64.tas $(lib rt64.c) && out/tas -o $O/rt64.o $O/rt64.tas || exit 1
out/trc -I os/include -o $O/fp.tas $(lib fp.c) && out/tas -o $O/fp.o $O/fp.tas || exit 1
fail=0
for src in tests/cc/*.c; do
    n=$(basename "$src" .c)
    ${CC:-cc} -w -o $O/$n.host "$src" && $O/$n.host > $O/$n.want || { echo "FAIL $n (host)"; fail=1; continue; }
    if ! out/trc -I os/include -o $O/$n.tas "$src" 2> $O/$n.err; then echo "FAIL $n (trc)"; cat $O/$n.err; fail=1; continue; fi
    if ! out/tas -o $O/$n.o $O/$n.tas 2> $O/$n.err; then echo "FAIL $n (tas)"; cat $O/$n.err; fail=1; continue; fi
    if ! out/tld -o $O/$n.trx $O/crt.o $O/$n.o $O/rt.o $O/rt64.o $O/fp.o 2> $O/$n.err; then echo "FAIL $n (tld)"; cat $O/$n.err; fail=1; continue; fi
    out/trivm $O/$n.trx > $O/$n.got 2>&1
    rc=$?
    if [ $rc -ne 0 ] || ! cmp -s $O/$n.got $O/$n.want; then
        echo "FAIL $n (rc=$rc)"; diff $O/$n.got $O/$n.want | head -20; fail=1
    else
        echo "ok   $n"
    fi
done
# what trc must refuse: a negative array size (a static assertion that
# fails, char x[cond ? 1 : -1], must stop the build, not pass)
printf 'typedef char must_fail[1 == 2 ? 1 : -1];\nint main(void) { return 0; }\n' > $O/negarr.c
if out/trc -o $O/negarr.tas $O/negarr.c 2> $O/negarr.err; then echo "FAIL negative array size accepted"; fail=1
elif grep -q "array size is negative" $O/negarr.err; then echo "ok   negative array size refused"
else echo "FAIL negative array size: $(cat $O/negarr.err)"; fail=1; fi
exit $fail
