#!/bin/sh
# tests/tlz/run.sh - tlz (pkg/src/tlz/tlz.ty), lossless text
# compression with TriLM 99M and an arithmetic coder. On the host the
# same program runs under CPython (tests/ty/pyrun.py, nn/trilm/tlm.py);
# in trinix it is compiled with ty and run on 4 harts. Five small
# texts (empty, one character, an English paragraph, Cyrillic, the
# cat(1) page, which crosses a segment boundary) are packed and
# unpacked on both sides and compared with the originals; a file
# packed in trinix must be byte-identical to the one CPython packs
# (the integer CDF of os/lib/tlm.c against nn/trilm/tlm.py's) and must
# unpack under CPython, and the other way round. The sizes against
# gzip -9 and bzip2 -9 in trinix are printed. Skipped when the model
# is not converted (`make trilm`), like the trilm suite.
cd "$(dirname "$0")/../.."
TLM=out/trilm/trilm99m.tlm
PY=out/trilm/venv/bin/python
if [ ! -f $TLM ] || [ ! -x $PY ]; then
    echo "ok   tlz (skipped: no model (run make trilm))"
    exit 0
fi
O=out/test-tlz
D=out/test-tlz.img
rm -rf $O
mkdir -p $O
trap 'rm -f $D $D.new' EXIT INT TERM
fail=0
TLZ="$PY -I tests/ty/pyrun.py pkg/src/tlz/tlz.ty"
: > $O/empty.orig
printf x > $O/one.orig
cat > $O/en.orig <<'EOF'
A ternary computer is a computer whose smallest digit has three
values, -1, 0 and +1, instead of the two of a binary machine. The
first such machine, Setun, was built in Moscow in 1958, and it
worked well: balanced ternary makes the sign free, rounds by
truncation, and needs fewer digits for the same range of numbers.
EOF
printf 'Привет, мир! Троичный компьютер считает цифрами -1, 0 и +1. Сетунь построили в Москве в 1958 году.\n' > $O/ru.orig
cp man/man1/cat.md $O/man.orig
# the host side, under CPython: pack, test, unpack, compare
for f in empty one en ru man; do
    cp $O/$f.orig $O/$f.txt
    timeout 600 $TLZ $O/$f.txt > $O/$f.hostlog 2>&1 || { echo "FAIL tlz: CPython pack ($f)"; cat $O/$f.hostlog; fail=1; continue; }
    cp $O/$f.txt.tlz $O/$f.host.tlz
    timeout 600 $TLZ -t $O/$f.txt.tlz >> $O/$f.hostlog 2>&1 || { echo "FAIL tlz: CPython -t ($f)"; fail=1; }
    timeout 600 $TLZ -d $O/$f.txt.tlz >> $O/$f.hostlog 2>&1 || { echo "FAIL tlz: CPython unpack ($f)"; fail=1; continue; }
    cmp -s $O/$f.txt $O/$f.orig || { echo "FAIL tlz: CPython round-trip differs ($f)"; fail=1; }
done
# a truncated packed file, for the guest's corrupt check
head -c 60 $O/en.host.tlz > $O/bad.tlz
# an image with room for the model (install.sh puts it in)
TRINIX_DISK_BLOCKS=$(( $(wc -c < $TLM) / 5832 + 24000 )) sh os/mkdisk.sh $D > $O/mkdisk.log || exit 1
out/tfs ls $D /var/db/nn | grep -q ' trilm99m.tlm$' || { echo "FAIL tlz: the model is not in the image"; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
out/tfs mkdir $D /t
out/tfs put $D pkg/src/tlz/tlz.ty /t/tlz.ty
for f in empty one en ru man; do out/tfs put $D $O/$f.orig /t/$f.orig; done
out/tfs putb $D $O/en.host.tlz /t/en.host.tlz
out/tfs putb $D $O/ru.host.tlz /t/ru.host.tlz
out/tfs putb $D $O/bad.tlz /t/bad.tlz
cat > $O/guest.sh <<'EOF'
ty -c /t/tlz.ty -o /t/tlz && echo tlz-built
cd /t
for f in empty one en ru man; do
    cp $f.orig $f.txt
    ./tlz -v $f.txt 2> $f.vlog && cp $f.txt.tlz $f.guest.tlz && ./tlz -d $f.txt.tlz \
        && cmp $f.txt $f.orig && echo "round-$f ok"
done
./tlz -t en.guest.tlz && echo test-en-ok
cp one.orig one2.txt && ./tlz -c one2.txt > one2.tlz && cmp one2.tlz one.guest.tlz && echo cat-pack-ok
cp en.host.tlz en.x.tlz && ./tlz -d en.x.tlz && cmp en.x en.orig && echo cross-en-ok
./tlz -d -c ru.host.tlz > ru.x && cmp ru.x ru.orig && echo cross-ru-ok
./tlz -t bad.tlz 2> bad.log; echo "bad-rc $?"
for f in en ru man; do
    echo "$f orig $(wc -c < $f.orig) tlz $(wc -c < $f.guest.tlz) gz9 $(gzip -9 -c $f.orig | wc -c) bz9 $(bzip2 -9 -c $f.orig | wc -c)" >> sizes.txt
done
echo tlz-tests-done
EOF
out/tfs put $D $O/guest.sh /t/run.sh
timeout -k 10 1800 out/trivm -q -c 4 -d $D out/bios.trx > $O/console.log 2>&1 <<'EOS'
sh /t/run.sh
shutdown 0
EOS
grep -q '^tlz-tests-done' $O/console.log || { echo "FAIL tlz: the guest script did not finish (see $O/console.log)"; fail=1; }
for m in tlz-built round-empty round-one round-en round-ru round-man test-en-ok cat-pack-ok cross-en-ok cross-ru-ok; do
    grep -q "^$m" $O/console.log || { echo "FAIL tlz: no $m in the guest log"; fail=1; }
done
grep -q '^bad-rc 1$' $O/console.log || { echo "FAIL tlz: a truncated file was not refused"; fail=1; }
# the guest's packed bytes must equal CPython's, and CPython must
# unpack the guest's (byte-identical covers it, but do it once)
for f in en ru man; do
    out/tfs getb $D /t/$f.guest.tlz $O/$f.guest.tlz 2> /dev/null
    cmp -s $O/$f.guest.tlz $O/$f.host.tlz || { echo "FAIL tlz: trinix and CPython packed bytes differ ($f)"; fail=1; }
done
cp $O/en.guest.tlz $O/en.back.tlz
timeout 600 $TLZ -d $O/en.back.tlz > $O/en.backlog 2>&1 && cmp -s $O/en.back $O/en.orig \
    || { echo "FAIL tlz: CPython cannot unpack the guest's file (en)"; cat $O/en.backlog; fail=1; }
out/tfs cat $D /t/sizes.txt > $O/sizes.txt 2> /dev/null
out/tfs cat $D /t/en.vlog > $O/en.vlog 2> /dev/null
out/tfs cat $D /t/bad.log > $O/bad.log 2> /dev/null
grep -q corrupt $O/bad.log || { echo "FAIL tlz: the truncated file was not called corrupt"; fail=1; }
while read -r f x orig y tlz z gz w bz; do echo "     tlz sizes ($f, in trinix): text $orig, tlz $tlz, gzip -9 $gz, bzip2 -9 $bz"; done < $O/sizes.txt
[ $fail -eq 0 ] && echo "ok   tlz (empty, one char, English, Cyrillic and cat(1) pack and unpack in trinix and under CPython, packed bytes identical, cross-unpack both ways; guest: $(cat $O/en.vlog))"
exit $fail
