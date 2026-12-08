#!/bin/sh
# tests/sysupdate/run.sh [trivm|riscv64] - suite sysupdate (rv64sysupdate
# on riscv64): binary updates of the base from a mirror (docs/PKG.md
# "The base set", sysupdate(8)). A disk at version X.Y.0; the mock
# mirror.trinixos.com offers X.Y.1 (pkg/mkbase.py from a second image):
# pkg update and sysupdate check say so, and so does a login shell;
# sysupdate writes the idle tree and the kernel slot bound to it; the
# reboot runs X.Y.1 (os-release, kernel.bootslot, kernel.basetree), and
# a local /etc edit, a file in /home and an installed package are still
# there; the tree written is the image's tree, file for file; sysupdate
# again says it is up to date; a tampered base index and one with an
# older serial are refused; X.Y.2, whose kernel never starts, is
# written into the other pair and the firmware falls back to X.Y.1
# with its tree.
#
# The mirror (served by the host) has three trees: m1 (the packages and
# X.Y.1, serial 1), tamper (m1's base index changed after it was
# signed), m3 (X.Y.2 with the broken kernel, serial 2), short (m3 with
# its sets cut short: three tries, then sysupdate gives up). The guest names
# them with sysupdate --mirror.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
case $M in
trivm) N=sysupdate; emu=""; fw=out/bios.trx ;;
riscv64) N=rv64sysupdate; emu="-m rv64 --no-host-calls"; fw=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
O=out/test-$N
D=$O.img
R=$(cat os/release)
CODE=$(cat os/codename)
rm -rf $O
mkdir -p $O
fail=0
bad() { echo "FAIL $N: $1"; fail=1; }
ok() { echo "ok   $N: $1"; }
clean() { sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/$1.raw > $O/$1.log; }
check() {   # check LOG LABEL REGEX
    if grep -aq -- "$3" $O/$1.log; then ok "$2"; else bad "$2 (no '$3' in $O/$1.log)"; fi
}
nocheck() {   # nocheck LOG LABEL REGEX: the line must not be there
    if grep -aq -- "$3" $O/$1.log; then bad "$2 ('$3' in $O/$1.log)"; else ok "$2"; fi
}
[ -f out/mirror/releases/$R/$M/index ] && [ -f out/pkg-key.pub ] || { echo "FAIL $N: no out/mirror (make mirror TARGET=$M)"; exit 1; }
[ -f $fw ] || { echo "FAIL $N: no $fw (make buildworld TARGET=$M)"; exit 1; }

# how long each phase takes, printed at the end (to know where time goes)
T0=$(date +%s); TS=
phase() { t=$(date +%s); TS="$TS $1 $((t - T0))s"; T0=$t; }
# the disk: version X.Y.0
TRINIX_NO_TRILM=1 TRINIX_VERSION=$R.0 MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
phase disk

# the mirror: m1 has the packages and X.Y.1 (from a second image, whose
# tree the update must reproduce), tamper a base index that no longer
# matches its signature, m3 X.Y.2 whose kernel halts at once
W=$O/www
mkdir -p $W/m1/files $W/m1/releases/$R/$M
cp out/mirror/releases/$R/$M/index out/mirror/releases/$R/$M/index.sig $W/m1/releases/$R/$M/
cp out/mirror/files/*.tpk $W/m1/files/
TRINIX_NO_TRILM=1 TRINIX_VERSION=$R.1 MACHINE=$M sh os/mkdisk.sh $O/next.img > $O/next.log 2>&1 || { echo "FAIL $N: mkdisk of X.Y.1"; cat $O/next.log; exit 1; }
phase next-disk
python3 pkg/mkbase.py --machine $M --image $O/next.img $W/m1 > $O/mkbase1.log 2>&1 || { echo "FAIL $N: mkbase"; cat $O/mkbase1.log; exit 1; }
phase mkbase1
out/tfs export $O/next.img /system/A $O/want > $O/want.list || exit 1
mkdir -p $W/tamper/releases/$R/$M
sed "s/^version $R.1\$/version $R.9/" $W/m1/releases/$R/$M/base > $W/tamper/releases/$R/$M/base
cp $W/m1/releases/$R/$M/base.sig $W/tamper/releases/$R/$M/
cp -R $W/m1 $W/m3
printf 'NAME=trinix\nVERSION_ID=%s\nVERSION="%s.2 (%s)"\nTRINIX_VERSION=%s.2\nTRINIX_MACHINE=%s\n' $R $R $CODE $R $M > $O/osrel
# X.Y.2 never runs (its kernel halts): a tree of only its os-release
# keeps its install from writing all of the base a second time
out/tfs cleartree $O/next.img A > /dev/null && out/tfs mkdir $O/next.img /usr/lib || exit 1
out/tfs put $O/next.img $O/osrel /usr/lib/os-release
if [ $M = trivm ]; then
    out/tas -o $O/halt.o tests/boot/halt.tas && out/tld -r -b 2187 -e _start -o $O/halt $O/halt.o || exit 1
    out/tfs put $O/next.img $O/halt /boot/kernel
else
    out/tas --target=riscv64 -o $O/halt.o tests/rv64/boot/halt.tas &&
        out/tld --target=riscv64 -b 0x80000000 -e _start -o $O/halt $O/halt.o || exit 1
    out/tfs put $O/next.img $O/halt /boot/kernel.elf
fi
python3 pkg/mkbase.py --machine $M --image $O/next.img $W/m3 > $O/mkbase3.log 2>&1 || { echo "FAIL $N: mkbase of X.Y.2"; cat $O/mkbase3.log; exit 1; }
phase mkbase3
rm -f $O/next.img
grep -q "serial 2" $O/mkbase3.log || bad "X.Y.2 did not get serial 2 ($(cat $O/mkbase3.log))"
# short: m3 with its sets cut short, as a download that breaks off
cp -R $W/m3 $W/short
for f in $W/short/files/*.tbase; do head -c 4000 $f > $f.cut && mv $f.cut $f; done

python3 -I tests/lib/httpdir.py $W > $O/port &
srv=$!
trap 'kill $srv 2>/dev/null; wait $srv 2>/dev/null' EXIT
i=0
while [ ! -s $O/port ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
PORT=$(cat $O/port)
U=http://mirror.trinixos.com:$PORT
printf 'mirror %s/m1/\n' $U > $O/pkg.conf
out/tfs put $D $O/pkg.conf /etc/pkg.conf
guest() {   # guest NAME: boot with the network, the script on stdin
    timeout 3000 python3 -I tests/lib/drive.py -t 1400 -- out/trivm $emu -q -n -d $D $fw > $O/$1.raw 2>&1
    rc=$?
    clean $1
    [ $rc -eq 0 ] || bad "$1: the guest exited $rc (log $O/$1.log)"
}

# 1. X.Y.0: local changes, a package, the check, the update
guest 1 <<EOS
cat /usr/lib/os-release; sysctl kernel.bootslot kernel.basetree
echo '# kept-by-sysupdate' >> /etc/hosts; echo mine > /home/user/note; sysupdate status
pkg update; pkg install hello; echo PKG""-DONE
?^PKG-DONE
sysupdate check; echo "check status \$?"
?^check status
su -
exit
sysupdate; echo "update status \$?"
?^update status
sysupdate status; sysupdate; echo "again status \$?"
?^again status
shutdown 0
EOS
phase guest1
check 1 "the disk runs X.Y.0" "^TRINIX_VERSION=$R.0\$"
check 1 "pkg update names the newer base" "^pkg: trinix $R.1 ($CODE) is available: sysupdate\$"
check 1 "status before any check" "^last check: never"
check 1 "sysupdate check says it is available" "^sysupdate: trinix $R.1 ($CODE) is available: sysupdate\$"
check 1 "and its status is 0" "^check status 0\$"
check 1 "a login shell says so" "^trinix $R.1 ($CODE) is available: sysupdate\$"
check 1 "sysupdate fetches the set" "^sysupdate: fetching trinix $R.1 ($CODE)"
check 1 "it writes the idle tree" "^sysupdate: writing it into tree B\$"
check 1 "the kernel goes into the other slot, bound to that tree" "^sysupdate: trinix $R.1 ($CODE) is in tree B, its kernel in slot B, on trial\$"
check 1 "and says how to start it" "^sysupdate: reboot to start it; if it never starts well, the firmware brings back trinix $R.0 (slot A, tree A)\$"
check 1 "the update's status is 0" "^update status 0\$"
check 1 "status: tree B holds it" "^tree B: *trinix $R.1 ($CODE)\$"
check 1 "status: the boot block has slot B active on trial" "^boot block: running A, active B"
check 1 "a second sysupdate before the reboot is refused" "is installed already: reboot to start it"
check 1 "with status 1" "^again status 1\$"

# 2. X.Y.1 runs; what was the user's stays; the tree is the image's
guest 2 <<EOS
cat /usr/lib/os-release; sysctl kernel.bootslot kernel.basetree
dmesg | grep 'good start'
grep kept-by /etc/hosts; cat /home/user/note; hello
test -f /var/db/sysupdate/notice && echo "notice there"; sysupdate; echo "same status \$?"
?^same status
sysupdate --mirror $U/tamper/ check; echo "tamper status \$?"
?^tamper status
sysupdate --mirror $U/m3/ check; echo "m3 status \$?"
?^m3 status
sysupdate --mirror $U/m1/ check; echo "old status \$?"
?^old status
sysupdate --mirror $U/short/; echo "short status \$?"
?^short status
sysupdate --mirror $U/m3/; echo "bad status \$?"
?^bad status
shutdown 0
EOS
phase guest2
check 2 "the reboot runs X.Y.1" "^TRINIX_VERSION=$R.1\$"
check 2 "from kernel slot B" "^kernel.bootslot = B\$"
check 2 "and base tree B" "^kernel.basetree = B\$"
check 2 "init confirmed it" "slot B reached a good start"
check 2 "an /etc edit stays" "kept-by-sysupdate\$"
check 2 "a file in /home stays" "^mine\$"
check 2 "an installed package stays" "^hello, world\$"
nocheck 2 "no notice once the new base runs" "^notice there"
check 2 "sysupdate with nothing newer says so" "^sysupdate: trinix $R.1 is up to date (the mirror has $R.1)\$"
check 2 "a tampered base index is refused" "the base index's signature does not check"
check 2 "and the check fails" "^tamper status 1\$"
check 2 "a newer serial is taken" "^sysupdate: trinix $R.2 ($CODE) is available: sysupdate\$"
check 2 "an older serial is refused" "the mirrors' base index (serial 1) is older than the one known (2)"
check 2 "and the check fails" "^old status 1\$"
check 2 "a download that breaks off is tried again" "^sysupdate: $U/short/: the download ended after 4000 of [0-9]*; trying again (3 of 3)\$"
check 2 "and fails after the third" "^sysupdate: no mirror has the base set "
check 2 "with status 1" "^short status 1\$"
check 2 "X.Y.2 goes into tree A, its kernel into slot A" "^sysupdate: trinix $R.2 ($CODE) is in tree A, its kernel in slot A, on trial\$"

# the tree sysupdate wrote is the one install.sh wrote into the image:
# the same entries, modes, owners and sizes, file for file the same
out/tfs export $D /system/B $O/got > $O/got.list || bad "tfs export of tree B"
if cmp -s $O/want.list $O/got.list && diff -r $O/want $O/got > $O/tree.diff 2>&1; then
    ok "tree B is the image's tree A ($(wc -l < $O/got.list | tr -d ' ') entries)"
else
    bad "tree B differs from the image's tree ($(diff $O/want.list $O/got.list | head -5) $(head -5 $O/tree.diff))"
fi

# 3. X.Y.2's kernel halts at once: three tries, then the firmware goes
#    back to slot B, and with it X.Y.1 and its tree
out/tfs boot $D > $O/3.boot.log
check 3.boot "slot A holds X.Y.2's kernel on trial, bound to tree A" "slot A: .*trial.*tree A"
for n in 1 2 3; do
    timeout -k 10 120 out/trivm $emu -q -d $D $fw < /dev/null > $O/3-$n.raw 2>&1
    rc=$?
    [ $rc -eq 42 ] || bad "try $n: the broken kernel did not run (exit $rc)"
done
guest 4 <<EOS
cat /usr/lib/os-release; sysctl kernel.bootslot kernel.basetree
cat /home/user/note; sysupdate status
shutdown 0
EOS
phase tries+guest4
check 4 "the firmware falls back" "back to slot B"
check 4 "to X.Y.1" "^TRINIX_VERSION=$R.1\$"
check 4 "with its tree" "^kernel.basetree = B\$"
check 4 "the user's file is there" "^mine\$"
check 4 "status names the failed slot" "^boot block: slot A: bad, tree A"
out/tfs fsck $D > $O/fsck 2>&1 && ok "the disk is clean (tfs fsck)" || bad "tfs fsck: $(tail -3 $O/fsck)"
phase fsck
echo "     ($N phases:$TS)"

[ $fail -eq 0 ] && rm -rf $O $D
exit $fail
