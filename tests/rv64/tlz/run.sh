#!/bin/sh
# tests/rv64/tlz/run.sh - suite rv64tlz: tlz (pkg/src/tlz/tlz.ty) on
# riscv64. Suite tlz proves CPython's packed bytes are trinix-on-trivm's;
# here the same program runs on riscv64 (the model through <tern.h>,
# the same integer CDFs), so: riscv64's packed bytes must equal
# CPython's (and so trivm's), riscv64 unpacks CPython's files, and
# CPython unpacks riscv64's. The texts are short (a binary hart has
# no TDOT): empty, one character, a short English and a short
# Cyrillic sentence (its header counts characters, not the UTF-8
# bytes a riscv64 str holds: tlz counts them from the UTF-8 form).
# Skipped when the model is not converted (`make trilm`).
cd "$(dirname "$0")/../../.."
TLM=out/trilm/trilm99m.tlm
PY=out/trilm/venv/bin/python
if [ ! -f $TLM ] || [ ! -x $PY ]; then
    echo "ok   rv64tlz (skipped: no model (run make trilm))"
    exit 0
fi
K=out/riscv64/kernel.elf
[ -f $K ] || { echo "FAIL rv64tlz: no $K (make buildkernel buildworld TARGET=riscv64)"; exit 1; }
O=out/test-rv64tlz
D=out/test-rv64tlz.img
rm -rf $O
mkdir -p $O
trap 'rm -f $D $D.new' EXIT INT TERM
fail=0
TLZ="$PY -I tests/ty/pyrun.py pkg/src/tlz/tlz.ty"
: > $O/empty.orig
printf x > $O/one.orig
printf 'A ternary computer counts in trits: -1, 0 and +1.\n' > $O/en.orig
printf 'Привет, мир! Сетунь считали в Москве.\n' > $O/ru.orig
for f in empty one en ru; do
    cp $O/$f.orig $O/$f.txt
    timeout 600 $TLZ $O/$f.txt > $O/$f.hostlog 2>&1 || { echo "FAIL rv64tlz: CPython pack ($f)"; cat $O/$f.hostlog; fail=1; continue; }
    cp $O/$f.txt.tlz $O/$f.host.tlz
    timeout 600 $TLZ -d $O/$f.txt.tlz >> $O/$f.hostlog 2>&1 && cmp -s $O/$f.txt $O/$f.orig ||
        { echo "FAIL rv64tlz: CPython round-trip ($f)"; fail=1; }
done
MACHINE=riscv64 TRINIX_DISK_BLOCKS=$(( $(wc -c < $TLM) / 4096 + 70000 )) sh os/mkdisk.sh $D > $O/mkdisk.log || exit 1
out/tfs ls $D /var/db/nn | grep -q ' trilm99m.tlm$' || { echo "FAIL rv64tlz: the model is not in the image"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs mkdir $D /t
out/tfs put $D pkg/src/tlz/tlz.ty /t/tlz.ty
for f in empty one en ru; do out/tfs put $D $O/$f.orig /t/$f.orig; done
out/tfs put $D $O/en.host.tlz /t/en.host.tlz
out/tfs put $D $O/ru.host.tlz /t/ru.host.tlz
cat > $O/guest.sh <<'EOF'
ty -c /t/tlz.ty -o /t/tlz && echo tlz-built
cd /t
for f in empty one en ru; do
    cp $f.orig $f.txt
    TRILM_THREADS=1 ./tlz $f.txt && cp $f.txt.tlz $f.guest.tlz && TRILM_THREADS=1 ./tlz -d $f.txt.tlz \
        && cmp $f.txt $f.orig && echo "round-$f ok"
done
cp en.host.tlz en.x.tlz && TRILM_THREADS=1 ./tlz -d en.x.tlz && cmp en.x en.orig && echo cross-en-ok
TRILM_THREADS=1 ./tlz -d -c ru.host.tlz > ru.x && cmp ru.x ru.orig && echo cross-ru-ok
echo rv64tlz-tests-done
EOF
out/tfs put $D $O/guest.sh /t/run.sh
timeout -k 10 1800 out/trivm -m rv64 --no-host-calls --ram 512 -d $D $K > $O/console.log 2>&1 <<'EOS'
sh /t/run.sh
shutdown 0
EOS
grep -q '^rv64tlz-tests-done' $O/console.log || { echo "FAIL rv64tlz: the guest script did not finish (see $O/console.log)"; fail=1; }
for m in tlz-built round-empty round-one round-en round-ru cross-en-ok cross-ru-ok; do
    grep -q "^$m" $O/console.log || { echo "FAIL rv64tlz: no $m in the guest log"; fail=1; }
done
for f in en ru; do
    out/tfs getb $D /t/$f.guest.tlz $O/$f.guest.tlz 2> /dev/null
    cmp -s $O/$f.guest.tlz $O/$f.host.tlz || { echo "FAIL rv64tlz: riscv64 and CPython packed bytes differ ($f)"; fail=1; }
done
cp $O/ru.guest.tlz $O/ru.back.tlz
timeout 600 $TLZ -d $O/ru.back.tlz > $O/ru.backlog 2>&1 && cmp -s $O/ru.back $O/ru.orig \
    || { echo "FAIL rv64tlz: CPython cannot unpack the guest's file (ru)"; cat $O/ru.backlog; fail=1; }
[ $fail -eq 0 ] && echo "ok   rv64tlz (tlz on riscv64: empty, one char, English and Cyrillic pack and unpack, packed bytes identical to CPython's (and trivm's), cross-unpack both ways)"
exit $fail
